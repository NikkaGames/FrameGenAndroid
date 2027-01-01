#include "match.h"
#include <android/NeuralNetworks.h>
#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <vector>

namespace {
using namespace match;
constexpr int pad_w = width + 2 * reach, pad_h = height + 2 * reach;
using Input = std::array<float, width * height>;
using Padded = std::array<float, pad_w * pad_h>;
using Costs = std::array<float, cols * rows * steps>;

template<class T> T symbol(void* lib, const char* name) {
    auto addr = dlsym(lib, name);
    if (!addr) throw std::runtime_error(name);
    return reinterpret_cast<T>(addr);
}

void check(int status) {
    if (status) throw std::runtime_error("Inference status " + std::to_string(status));
}

struct Engine {
    std::string name, version;
    virtual ~Engine() = default;
    virtual void run(const Input& a, const Padded& b, Costs& out) = 0;
};

struct Device;
struct Android : Engine {
    ANeuralNetworksModel* graph = nullptr;
    ANeuralNetworksCompilation* plan = nullptr;
    // The model refers to these weights until compilation finishes.
    std::vector<float> taps, bias;

    ~Android() {
        ANeuralNetworksCompilation_free(plan);
        ANeuralNetworksModel_free(graph);
    }

    void open() {
        // Device enumeration and explicit compilation were added in API 29.
        auto count = symbol<int (*)(uint32_t*)>(RTLD_DEFAULT, "ANeuralNetworks_getDeviceCount");
        auto device = symbol<int (*)(uint32_t, Device**)>(RTLD_DEFAULT, "ANeuralNetworks_getDevice");
        auto type = symbol<int (*)(const Device*, int32_t*)>(RTLD_DEFAULT, "ANeuralNetworksDevice_getType");
        auto compile = symbol<int (*)(ANeuralNetworksModel*, const Device* const*, uint32_t,
                                      ANeuralNetworksCompilation**)>(RTLD_DEFAULT, "ANeuralNetworksCompilation_createForDevices");
        uint32_t n = 0;
        check(count(&n));
        std::vector<const Device*> chips;
        for (uint32_t i = 0; i < n; ++i) {
            Device* chip = nullptr;
            int32_t kind = 0;
            if (!device(i, &chip) && !type(chip, &kind) && kind == 4) chips.push_back(chip);
        }
        if (chips.empty()) throw std::runtime_error("No NNAPI accelerator");
        check(ANeuralNetworksModel_create(&graph));
        // Each output channel copies one tap, which shifts the padded image.
        taps.assign(steps * steps, 0.0f);
        for (int i = 0; i < steps; ++i) taps[i * steps + i] = 1.0f;
        bias.assign(steps, 0.0f);
        uint32_t gray[] = {1, height, width, 1}, padded[] = {1, pad_h, pad_w, 1}, kernel[] = {steps, side, side, 1};
        uint32_t lanes[] = {steps}, wide[] = {1, height, width, steps}, grid[] = {1, rows, cols, steps};
        enum { older, newer, kernels, offsets, moved, diff, dist, costs, none, valid, one, cell };
        auto add = [&](uint32_t rank, const uint32_t* dims) {
            ANeuralNetworksOperandType shape{ANEURALNETWORKS_TENSOR_FLOAT32, rank, dims, 0.0f, 0};
            check(ANeuralNetworksModel_addOperand(graph, &shape));
        };
        add(4, gray);
        add(4, padded);
        add(4, kernel);
        add(1, lanes);
        for (int i = moved; i <= dist; ++i) add(4, wide);
        add(4, grid);
        check(ANeuralNetworksModel_setOperandValue(graph, kernels, taps.data(), taps.size() * sizeof(float)));
        check(ANeuralNetworksModel_setOperandValue(graph, offsets, bias.data(), bias.size() * sizeof(float)));
        ANeuralNetworksOperandType scalar{ANEURALNETWORKS_INT32, 0, nullptr, 0.0f, 0};
        int idx = none;
        for (int v : {int(ANEURALNETWORKS_FUSED_NONE), int(ANEURALNETWORKS_PADDING_VALID), 1, block}) {
            check(ANeuralNetworksModel_addOperand(graph, &scalar));
            check(ANeuralNetworksModel_setOperandValue(graph, idx++, &v, sizeof(v)));
        }
        uint32_t conv[] = {newer, kernels, offsets, valid, one, one, none}, sub[] = {moved, older, none};
        uint32_t pool[] = {dist, valid, cell, cell, cell, cell, none}, ends[] = {older, newer};
        uint32_t out[] = {moved, diff, dist, costs};
        check(ANeuralNetworksModel_addOperation(graph, ANEURALNETWORKS_CONV_2D, 7, conv, 1, &out[0]));
        check(ANeuralNetworksModel_addOperation(graph, ANEURALNETWORKS_SUB, 3, sub, 1, &out[1]));
        // ANEURALNETWORKS_ABS is operation 38 in the API 29 NNAPI specification.
        check(ANeuralNetworksModel_addOperation(graph, 38, 1, &out[1], 1, &out[2]));
        check(ANeuralNetworksModel_addOperation(graph, ANEURALNETWORKS_AVERAGE_POOL_2D, 7, pool, 1, &out[3]));
        check(ANeuralNetworksModel_identifyInputsAndOutputs(graph, 2, ends, 1, &out[3]));
        check(ANeuralNetworksModel_relaxComputationFloat32toFloat16(graph, true));
        check(ANeuralNetworksModel_finish(graph));
        for (const auto* chip : chips) {
            if (!compile(graph, &chip, 1, &plan)) {
                ANeuralNetworksCompilation_setPreference(plan, ANEURALNETWORKS_PREFER_FAST_SINGLE_ANSWER);
                if (!ANeuralNetworksCompilation_finish(plan)) {
                    using Info = int (*)(const Device*, const char**);
                    auto get_name = reinterpret_cast<Info>(dlsym(RTLD_DEFAULT, "ANeuralNetworksDevice_getName"));
                    auto get_ver = reinterpret_cast<Info>(dlsym(RTLD_DEFAULT, "ANeuralNetworksDevice_getVersion"));
                    const char* text = nullptr;
                    name = get_name && !get_name(chip, &text) && text ? text : "NNAPI accelerator";
                    if (get_ver && !get_ver(chip, &text) && text) version = std::string("Driver ") + text;
                    return;
                }
                ANeuralNetworksCompilation_free(plan);
                plan = nullptr;
            }
        }
        throw std::runtime_error("Accelerator declined block matching");
    }

    void run(const Input& a, const Padded& b, Costs& out) override {
        ANeuralNetworksExecution* job = nullptr;
        check(ANeuralNetworksExecution_create(plan, &job));
        std::unique_ptr<ANeuralNetworksExecution, decltype(&ANeuralNetworksExecution_free)> hold(job, ANeuralNetworksExecution_free);
        check(ANeuralNetworksExecution_setInput(job, 0, nullptr, a.data(), sizeof(a)));
        check(ANeuralNetworksExecution_setInput(job, 1, nullptr, b.data(), sizeof(b)));
        check(ANeuralNetworksExecution_setOutput(job, 0, nullptr, out.data(), sizeof(out)));
        ANeuralNetworksEvent* done = nullptr;
        check(ANeuralNetworksExecution_startCompute(job, &done));
        int status = ANeuralNetworksEvent_wait(done);
        ANeuralNetworksEvent_free(done);
        check(status);
    }
};

using Handle = void*;
// The first two members of LiteRT's public TfLiteContext and TfLiteDelegate C interfaces.
// Observe the execution plan around the HTP delegate's own Prepare call.
struct Plan { int size; };
struct Context {
    size_t tensors;
    int (*plan)(Context*, Plan**);
};

struct Delegate {
    void* data;
    int (*prepare)(Context*, Delegate*);
};
int (*htp_prep)(Context*, Delegate*) = nullptr;
bool delegated = false;

int prepare(Context* ctx, Delegate* drv) {
    Plan* plan = nullptr;
    int status = ctx->plan(ctx, &plan);
    if (status || !plan || plan->size != 4) return 1;
    status = htp_prep(ctx, drv);
    if (status) return status;
    status = ctx->plan(ctx, &plan);
    // The shifts, subtraction, absolute difference and pooling must form one hardware partition.
    delegated = !status && plan && plan->size == 1;
    return delegated ? 0 : 1;
}

struct Qnn : Engine {
    Handle rt = nullptr, plugin = nullptr, delegate = nullptr, model = nullptr, opts = nullptr, ctx = nullptr;
    Handle (*input)(Handle, int) = nullptr;
    Handle (*output)(Handle, int) = nullptr;
    int (*write)(Handle, const void*, size_t) = nullptr;
    int (*read)(Handle, void*, size_t) = nullptr;
    int (*invoke)(Handle) = nullptr;
    void (*del_ctx)(Handle) = nullptr, (*del_opts)(Handle) = nullptr, (*del_net)(Handle) = nullptr, (*del_drv)(Handle) = nullptr;

    ~Qnn() {
        if (ctx) del_ctx(ctx);
        if (opts) del_opts(opts);
        if (model) del_net(model);
        if (delegate) del_drv(delegate);
        if (plugin) dlclose(plugin);
        if (rt) dlclose(rt);
    }

    void open(const std::vector<char>& bytes) {
        const char* dirs[] = {"/odm/lib64/aiframe/", "/vendor/lib64/", "/odm/lib64/"};
        for (const char* path : {"/vendor/lib64/libtensorflowlite_c_qcom.so", "/vendor/lib64/libtensorflowlite_c.so",
                                 "/odm/lib64/libtensorflowlite_c.so"})
            if ((rt = dlopen(path, RTLD_NOW | RTLD_LOCAL))) break;
        if (!rt) throw std::runtime_error("No Qualcomm LiteRT runtime");
        std::string backend, skels;
        for (auto dir : dirs) {
            backend = std::string(dir) + "libQnnHtp.so";
            if (access(backend.c_str(), R_OK)) continue;
            for (const char* name : {"libaiboost_qnn_external_delegate.so", "libQnnTFLiteDelegate.so",
                                     "libaiboost_qnn_external_delegate_te.so"}) {
                plugin = dlopen((std::string(dir) + name).c_str(), RTLD_NOW | RTLD_LOCAL);
                if (plugin) break;
            }
            if (plugin) {
                skels = std::string(dir) + "cdsp/unsigned";
                break;
            }
        }
        if (!plugin) throw std::runtime_error("No Qualcomm HTP delegate");
        del_drv = symbol<void (*)(Handle)>(plugin, "tflite_plugin_destroy_delegate");
        del_ctx = symbol<void (*)(Handle)>(rt, "TfLiteInterpreterDelete");
        del_net = symbol<void (*)(Handle)>(rt, "TfLiteModelDelete");
        del_opts = symbol<void (*)(Handle)>(rt, "TfLiteInterpreterOptionsDelete");
        auto create = symbol<Handle (*)(const char**, const char**, size_t, void (*)(const char*))>(
                plugin, "tflite_plugin_create_delegate");
        // Mode 4 votes for power saving during inference and releases the vote afterwards.
        const char* keys[] = {"backend_type", "library_path", "htp_precision", "htp_performance_mode", "skel_library_dir"};
        const char* vals[] = {"htp", backend.c_str(), "1", "4", skels.c_str()};
        delegate = create(keys, vals, access(skels.c_str(), R_OK) ? 4 : 5, [](const char* msg) {
            __android_log_print(ANDROID_LOG_DEBUG, "InterpNpu", "%s", msg);
        });
        if (!delegate) throw std::runtime_error("Cannot open HTP");
        model = symbol<Handle (*)(const void*, size_t)>(rt, "TfLiteModelCreate")(bytes.data(), bytes.size());
        opts = symbol<Handle (*)()>(rt, "TfLiteInterpreterOptionsCreate")();
        if (!model || !opts) throw std::runtime_error("Cannot create motion model");
        auto drv = static_cast<Delegate*>(delegate);
        htp_prep = drv->prepare;
        if (!htp_prep) throw std::runtime_error("HTP delegate has no Prepare callback");
        drv->prepare = prepare;
        symbol<void (*)(Handle, Handle)>(rt, "TfLiteInterpreterOptionsAddDelegate")(opts, delegate);
        ctx = symbol<Handle (*)(Handle, Handle)>(rt, "TfLiteInterpreterCreate")(model, opts);
        drv->prepare = htp_prep;
        if (!ctx || !delegated) throw std::runtime_error("HTP declined full motion graph");
        check(symbol<int (*)(Handle)>(rt, "TfLiteInterpreterAllocateTensors")(ctx));
        input = symbol<decltype(input)>(rt, "TfLiteInterpreterGetInputTensor");
        output = symbol<decltype(output)>(rt, "TfLiteInterpreterGetOutputTensor");
        write = symbol<decltype(write)>(rt, "TfLiteTensorCopyFromBuffer");
        read = symbol<decltype(read)>(rt, "TfLiteTensorCopyToBuffer");
        invoke = symbol<decltype(invoke)>(rt, "TfLiteInterpreterInvoke");
        name = "Qualcomm Hexagon";
        dl_iterate_phdr([](dl_phdr_info* info, size_t, void* label) {
            if (!info->dlpi_name) return 0;
            const char* base = std::strrchr(info->dlpi_name, '/');
            const char* file = base ? base + 1 : info->dlpi_name;
            unsigned arch = 0;
            int end = 0;
            if (std::sscanf(file, "libQnnHtpV%uStub.so%n", &arch, &end) != 1 || !end || file[end]) return 0;
            *static_cast<std::string*>(label) += " V" + std::to_string(arch);
            return 1;
        }, &name);
        struct Version { uint32_t major, minor, patch; };
        auto get_ver = reinterpret_cast<Version (*)()>(dlsym(plugin, "TfLiteQnnDelegateGetApiVersion"));
        if (get_ver) {
            const auto v = get_ver();
            version = "QNN delegate " + std::to_string(v.major) + "." +
                      std::to_string(v.minor) + "." + std::to_string(v.patch);
        }
    }

    void run(const Input& a, const Padded& b, Costs& out) override {
        check(write(input(ctx, 0), a.data(), sizeof(a)));
        check(write(input(ctx, 1), b.data(), sizeof(b)));
        check(invoke(ctx));
        check(read(output(ctx, 0), out.data(), sizeof(out)));
    }
};

struct Spot { int x, y; };

// Scores every displacement within reach of the center, in image pixels.
void score(Engine& engine, const Pair& pair, Spot center, Costs& costs) {
    Input ref;
    Padded around;
    for (int i = 0; i < width * height; ++i) ref[i] = pair.older[i] / 256.0f;
    for (int y = 0; y < pad_h; ++y) {
        const int v = std::max(0, std::min(height - 1, y - reach + center.y));
        for (int x = 0; x < pad_w; ++x) {
            const int u = std::max(0, std::min(width - 1, x - reach + center.x));
            around[y * pad_w + x] = pair.newer[v * width + u] / 256.0f;
        }
    }
    engine.run(ref, around, costs);
}

// The accelerator window is small. Center it with a wide search over a quarter of the pixels.
Spot locate(const Pair& pair) {
    constexpr int w = width / 2, h = height / 2, far_x = 12, far_y = 8;
    std::array<uint8_t, w * h> a, b;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int at = 2 * (y * width + x);
            auto mean = [&](const Image& src) { return uint8_t((src[at] + src[at + 1] + src[at + width] + src[at + width + 1] + 2) / 4); };
            a[y * w + x] = mean(pair.older);
            b[y * w + x] = mean(pair.newer);
        }
    }
    Spot best{0, 0};
    float low = 256.0f * (far_x + far_y);
    for (int dy = -far_y; dy <= far_y; ++dy) {
        for (int dx = -far_x; dx <= far_x; ++dx) {
            const int left = std::max(0, -dx), right = std::min(w, w - dx), top = std::max(0, -dy), end = std::min(h, h - dy);
            uint32_t sum = 0;
            for (int y = top; y < end; ++y) {
                const uint8_t* p = a.data() + y * w;
                const uint8_t* q = b.data() + (y + dy) * w + dx;
                for (int x = left; x < right; ++x) sum += uint32_t(std::abs(int(p[x]) - int(q[x])));
            }
            // Repeating patterns favor the shorter of two equal matches.
            const float cost = float(sum) / ((right - left) * (end - top)) + 0.04f * (std::abs(dx) + std::abs(dy));
            if (cost < low) {
                low = cost;
                best = {2 * dx, 2 * dy};
            }
        }
    }
    return best;
}

bool inner(int step) {
    const int x = step % side, y = step / side;
    return x > 0 && y > 0 && x < side - 1 && y < side - 1;
}

// Fits a parabola through the neighbors on each axis to recover a fraction of a pixel.
Shift refine(const float* costs, int step, Spot center) {
    auto bend = [&](int stride) {
        const float a = costs[step - stride], b = costs[step], c = costs[step + stride], curve = a - 2.0f * b + c;
        return curve > 0.00001f ? std::max(-0.5f, std::min(0.5f, 0.5f * (a - c) / curve)) : 0.0f;
    };
    const float x = center.x + step % side - reach + (inner(step) ? bend(1) : 0.0f);
    const float y = center.y + step / side - reach + (inner(step) ? bend(side) : 0.0f);
    return {int16_t(std::lround(8.0f * x)), int16_t(std::lround(8.0f * y))};
}

// Lists displacements that beat all their neighbors, cheapest first.
std::vector<int> minima(const float* costs) {
    std::vector<int> found;
    for (int step = 0; step < steps; ++step) {
        bool low = true;
        for (int dy = -1; dy <= 1 && low; ++dy) {
            for (int dx = -1; dx <= 1 && low; ++dx) {
                const int x = step % side + dx, y = step / side + dy, next = y * side + x;
                if (next == step || x < 0 || y < 0 || x >= side || y >= side) continue;
                low = costs[step] < costs[next] || (costs[step] == costs[next] && step < next);
            }
        }
        if (low) found.push_back(step);
    }
    std::sort(found.begin(), found.end(), [&](int a, int b) { return costs[a] < costs[b]; });
    return found;
}

void estimate(Engine& engine, const Pair& pair, Motion& motion) {
    motion.fill({0, 0});
    if (pair.older == pair.newer) return;
    Costs costs;
    std::array<float, steps> total;
    Spot center = locate(pair);
    std::vector<int> found;
    for (int turn = 0;; ++turn) {
        score(engine, pair, center, costs);
        // Match the interior that the camera search samples, with the same limit on independent motion.
        total.fill(0.0f);
        for (int y = 1; y < rows - 1; ++y)
            for (int x = 1; x < cols - 1; ++x)
                for (int i = 0; i < steps; ++i) total[i] += std::min(costs[(y * cols + x) * steps + i], 0.22f);
        found = minima(total.data());
        if (found.empty()) throw std::runtime_error("Motion scores are not finite");
        // A minimum on the border can continue outside. Follow it once.
        if (inner(found[0]) || turn == 1) break;
        center = {center.x + found[0] % side - reach, center.y + found[0] / side - reach};
    }
    for (int i = 0; i < picks; ++i) motion[i] = refine(total.data(), found[i < int(found.size()) ? i : 0], center);
}

void verify(Engine& engine) {
    Pair sample;
    Costs costs;
    uint32_t random = 17;
    for (auto& pixel : sample.older) {
        random = 1664525u * random + 1013904223u;
        pixel = uint8_t(random >> 24);
    }
    for (Spot shift : {Spot{-3, 2}, Spot{4, -1}, Spot{1, -4}}) {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const int u = std::max(0, std::min(width - 1, x - shift.x)), v = std::max(0, std::min(height - 1, y - shift.y));
                sample.newer[y * width + x] = sample.older[v * width + u];
            }
        }
        score(engine, sample, {0, 0}, costs);
        const int want = (shift.y + reach) * side + shift.x + reach;
        for (int y = 1; y < rows - 1; ++y) {
            for (int x = 1; x < cols - 1; ++x) {
                const float* start = costs.data() + (y * cols + x) * steps;
                if (std::min_element(start, start + steps) - start != want) throw std::runtime_error("Motion calibration failed");
            }
        }
    }
}
}

int main(int argc, char** argv) {
    bool probe = argc == 2 && !std::strcmp(argv[1], "--probe");
    constexpr int fd = 3;
    std::vector<char> model;
    FILE* report = nullptr;
    if (probe) {
        report = fdopen(dup(STDOUT_FILENO), "w");
        if (!report || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) return 1;
        model.resize(65536);
        size_t size = std::fread(model.data(), 1, model.size(), stdin);
        if (!size || !std::feof(stdin)) return 1;
        model.resize(size);
    } else {
        uint32_t size = 0;
        if (!match::read_all(fd, &size, sizeof(size)) || !size || size > 65536) return 1;
        model.resize(size);
        if (!match::read_all(fd, model.data(), size)) return 1;
    }
    try {
        std::unique_ptr<Engine> chip;
        const char* backend = "NNAPI";
        try {
            auto android = std::unique_ptr<Android>(new Android);
            android->open();
            verify(*android);
            chip = std::move(android);
        } catch (const std::runtime_error&) {
            auto qnn = std::unique_ptr<Qnn>(new Qnn);
            qnn->open(model);
            verify(*qnn);
            chip = std::move(qnn);
            backend = "Qualcomm HTP (4 operations delegated)";
        }
        if (probe) {
            for (auto* field : {&chip->name, &chip->version})
                for (char& c : *field) if (static_cast<unsigned char>(c) < 32) c = ' ';
            std::fprintf(report, "FG_NPU\t%s\t%s\n", chip->name.c_str(), chip->version.c_str());
            std::fclose(report);
            return 0;
        }
        __android_log_print(ANDROID_LOG_INFO, "InterpNpu", "Motion search on %s", backend);
        const char ready = 1;
        if (!match::send_all(fd, &ready, 1)) return 0;
        Pair pair;
        Motion motion;
        while (match::read_all(fd, &pair, sizeof(pair))) {
            estimate(*chip, pair, motion);
            if (!match::send_all(fd, &motion, sizeof(motion))) break;
        }
    } catch (const std::runtime_error& e) {
        __android_log_print(ANDROID_LOG_DEBUG, "InterpNpu", "%s", e.what());
        if (probe) {
            std::fputs("FG_NPU_UNAVAILABLE\n", report);
            std::fclose(report);
        }
        return 1;
    }
    return 0;
}
