#include "hints.h"
#include "match.h"
#include "timing.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <atomic>
#include <condition_variable>
#include <csignal>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <sys/resource.h>
#include <sys/prctl.h>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
std::string worker() {
    Dl_info info{};
    if (!dladdr(reinterpret_cast<void*>(&worker), &info) || !info.dli_fname) return {};
    std::string file(info.dli_fname);
    auto slash = file.rfind('/');
    if (slash == std::string::npos) return {};
    return file.substr(0, slash + 1) + "libmotion.so";
}
}

struct Hints::State {
    struct Slot {
        AHardwareBuffer* buffer = nullptr;
        EGLImageKHR image = EGL_NO_IMAGE_KHR;
        EGLSyncKHR fence = EGL_NO_SYNC_KHR;
        GLuint tex = 0, target = 0;
        uint32_t stride = 0;
        uint64_t queued = 0;
        bool busy = false;
    } slots[Timing::slots];
    struct Result { uint64_t a = 0, b = 0; match::Grid data{}; };
    Result results[Timing::slots];
    uint64_t current[Timing::slots]{}, serial = 0;
    std::atomic<bool> online{false}, starting{false};
    bool stop = false, failed = false;
    int fd = -1, used = 0;
    pid_t pid = -1;
    std::thread thread;
    std::mutex lock;
    std::condition_variable wake;
    EGLDisplay display = eglGetCurrentDisplay();
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client = nullptr;
    PFNEGLCREATEIMAGEKHRPROC create = nullptr;
    PFNEGLDESTROYIMAGEKHRPROC destroy = nullptr;
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC attach = nullptr;
    PFNEGLCREATESYNCKHRPROC fence = nullptr;
    PFNEGLCLIENTWAITSYNCKHRPROC wait = nullptr;
    PFNEGLDESTROYSYNCKHRPROC release = nullptr;

    template<class T> bool entry(T& fn, const char* name) {
        fn = reinterpret_cast<T>(eglGetProcAddress(name));
        return fn != nullptr;
    }

    void open(AAssetManager* assets) {
        const char* ext = eglQueryString(display, EGL_EXTENSIONS);
        if (!ext || !std::strstr(ext, "EGL_ANDROID_get_native_client_buffer") ||
                !std::strstr(ext, "EGL_ANDROID_image_native_buffer") || !std::strstr(ext, "EGL_KHR_fence_sync") ||
                !entry(client, "eglGetNativeClientBufferANDROID") || !entry(create, "eglCreateImageKHR") ||
                !entry(destroy, "eglDestroyImageKHR") || !entry(attach, "glEGLImageTargetTexture2DOES") ||
                !entry(fence, "eglCreateSyncKHR") || !entry(wait, "eglClientWaitSyncKHR") ||
                !entry(release, "eglDestroySyncKHR")) return;
        std::string file = worker();
        if (file.empty() || access(file.c_str(), X_OK)) return;
        std::unique_ptr<AAsset, decltype(&AAsset_close)> model(
                AAssetManager_open(assets, "motion.tflite", AASSET_MODE_BUFFER), AAsset_close);
        if (!model || !AAsset_getBuffer(model.get())) return;
        const auto ptr = static_cast<const char*>(AAsset_getBuffer(model.get()));
        std::vector<char> bytes(ptr, ptr + AAsset_getLength(model.get()));
        int ends[2];
        if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends)) return;
        fd = ends[0];
        char* path = const_cast<char*>(file.c_str());
        char* args[] = {path, nullptr};
        // Only the isolated driver process searches installed vendor libraries.
        char paths[] = "LD_LIBRARY_PATH=/system/lib64:/odm/lib64/aiframe:/odm/lib64:/vendor/lib64";
        char root[] = "ANDROID_ROOT=/system", data[] = "ANDROID_DATA=/data";
        char* env[] = {paths, root, data, nullptr};
        rlimit files{};
        if (getrlimit(RLIMIT_NOFILE, &files)) { close(ends[1]); return; }
        pid_t child = fork();
        if (!child) {
            prctl(PR_SET_PDEATHSIG, SIGKILL);
            if (dup2(ends[1], 3) < 0 || fcntl(3, F_SETFD, 0) < 0) _exit(126);
            int null_fd = ::open("/dev/null", O_RDWR);
            if (null_fd < 0 || dup2(null_fd, 0) < 0 || dup2(null_fd, 1) < 0 || dup2(null_fd, 2) < 0) _exit(126);
            // The renderer can own display and input descriptors outside the app sandbox.
            for (rlim_t i = 4; i < files.rlim_cur; ++i) close(int(i));
            execve(path, args, env);
            _exit(127);
        }
        close(ends[1]);
        if (child < 0) return;
        pid = child;
        starting = true;
        thread = std::thread([this, bytes = std::move(bytes)]() mutable {
            run(std::move(bytes));
            starting = false;
            reap();
        });
    }

    void reap() {
        if (pid <= 0) return;
        pid_t done;
        do { done = waitpid(pid, nullptr, WNOHANG); } while (done < 0 && errno == EINTR);
        if (!done) {
            kill(pid, SIGKILL);
            while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
        }
        pid = -1;
    }

    void run(std::vector<char> model) {
        timeval timeout{10, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        uint32_t size = uint32_t(model.size());
        uint8_t ready = 0;
        if (!match::send_all(fd, &size, sizeof(size)) || !match::send_all(fd, model.data(), size) ||
                !match::read_all(fd, &ready, 1) || ready != 1) return;
        timeout = {1, 0};
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        online = true;
        starting = false;
        match::Pair pair;
        uint64_t previous = 0;
        for (;;) {
            Slot* slot = nullptr;
            uint64_t id;
            {
                std::unique_lock<std::mutex> guard(lock);
                wake.wait(guard, [&] {
                    for (auto& s : slots) if (s.queued && (!slot || s.queued < slot->queued)) slot = &s;
                    return stop || slot;
                });
                if (stop) break;
                id = slot->queued;
                slot->queued = 0;
            }
            bool ready = read(*slot, pair.newer);
            {
                std::lock_guard<std::mutex> guard(lock);
                slot->busy = false;
            }
            if (!online) break;
            if (!ready) { previous = 0; continue; }
            if (previous && previous + 1 == id) {
                Result result{previous, id, {}};
                if (!match::send_all(fd, &pair, sizeof(pair)) ||
                        !match::read_all(fd, result.data.data(), result.data.size())) break;
                std::lock_guard<std::mutex> guard(lock);
                results[id % Timing::slots] = result;
            }
            previous = id;
            pair.older.swap(pair.newer);
        }
        online = false;
    }

    bool read(Slot& slot, match::Image& pixels) {
        // The worker owns the fence. A late capture never blocks a display callback.
        EGLint ready = wait(display, slot.fence, 0, 25000000);
        release(display, slot.fence);
        slot.fence = EGL_NO_SYNC_KHR;
        if (ready == EGL_TIMEOUT_EXPIRED_KHR) return false;
        if (ready != EGL_CONDITION_SATISFIED_KHR) { online = false; return false; }
        void* addr = nullptr;
        if (AHardwareBuffer_lock(slot.buffer, AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN, -1, nullptr, &addr)) {
            online = false;
            return false;
        }
        auto src = static_cast<const uint8_t*>(addr);
        for (int y = 0; y < match::height; ++y) for (int x = 0; x < match::width; ++x)
            pixels[y * match::width + x] = src[4 * (y * slot.stride + x)];
        if (AHardwareBuffer_unlock(slot.buffer, nullptr)) { online = false; return false; }
        return true;
    }

    void halt() {
        {
            std::lock_guard<std::mutex> guard(lock);
            stop = true;
        }
        wake.notify_one();
        if (fd >= 0) shutdown(fd, SHUT_RDWR);
    }

    ~State() {
        halt();
        if (thread.joinable()) thread.join();
        if (fd >= 0) close(fd);
        reap();
        for (auto& slot : slots) {
            if (slot.fence != EGL_NO_SYNC_KHR) release(display, slot.fence);
            glDeleteFramebuffers(1, &slot.target);
            glDeleteTextures(1, &slot.tex);
            if (slot.image != EGL_NO_IMAGE_KHR) destroy(display, slot.image);
            if (slot.buffer) AHardwareBuffer_release(slot.buffer);
        }
        if (used) __android_log_print(ANDROID_LOG_INFO, "InterpNpu", "Used motion hints for %d pairs", used);
    }

    bool storage(Slot& slot) {
        AHardwareBuffer_Desc desc{};
        desc.width = match::width;
        desc.height = match::height;
        desc.layers = 1;
        desc.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
        desc.usage = AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT |
                     AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;
        if (AHardwareBuffer_allocate(&desc, &slot.buffer)) return false;
        AHardwareBuffer_describe(slot.buffer, &desc);
        slot.stride = desc.stride;
        slot.image = create(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client(slot.buffer), nullptr);
        if (slot.image == EGL_NO_IMAGE_KHR) return false;
        glGenTextures(1, &slot.tex);
        glBindTexture(GL_TEXTURE_2D, slot.tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        attach(GL_TEXTURE_2D, slot.image);
        glGenFramebuffers(1, &slot.target);
        glBindFramebuffer(GL_FRAMEBUFFER, slot.target);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot.tex, 0);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        return glGetError() == GL_NO_ERROR && slot.target && status == GL_FRAMEBUFFER_COMPLETE;
    }
};

Hints::Hints(AAssetManager* assets) : state(new State) { state->open(assets); }
Hints::~Hints() = default;

NpuUse Hints::usage() const {
    if (state->online && !state->failed) return {NpuState::active, unsigned(state->used)};
    return {state->starting ? NpuState::starting : NpuState::missing, 0};
}

void Hints::reset() {
    ++state->serial;
    std::fill_n(state->current, Timing::slots, uint64_t(0));
}

void Hints::copy(int i, GLuint texture, GLuint blit, bool blend) {
    auto& s = *state;
    uint64_t id = s.current[i] = ++s.serial;
    if (!blend || !s.online || s.failed) return;
    auto& slot = s.slots[i];
    {
        std::lock_guard<std::mutex> guard(s.lock);
        if (slot.busy) return;
        slot.busy = true;
    }
    if (!slot.target && !s.storage(slot)) { s.failed = true; s.halt(); return; }
    glBindFramebuffer(GL_FRAMEBUFFER, slot.target);
    glViewport(0, 0, match::width, match::height);
    glUseProgram(blit);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    slot.fence = s.fence(s.display, EGL_SYNC_FENCE_KHR, nullptr);
    if (slot.fence == EGL_NO_SYNC_KHR) { s.failed = true; s.halt(); return; }
    {
        std::lock_guard<std::mutex> guard(s.lock);
        slot.queued = id;
    }
    s.wake.notify_one();
}

bool Hints::use(int a, int b, GLuint pass, GLint table) {
    auto& s = *state;
    if (!s.online || s.failed) return false;
    uint64_t older = s.current[a], newer = s.current[b];
    match::Grid data;
    {
        std::lock_guard<std::mutex> guard(s.lock);
        const auto& result = s.results[newer % Timing::slots];
        if (!older || !newer || result.a != older || result.b != newer) return false;
        data = result.data;
    }
    GLfloat values[match::cols * match::rows];
    for (size_t i = 0; i < data.size(); ++i) values[i] = int(data[i]) - 128;
    glUseProgram(pass);
    glUniform4fv(table, match::cols * match::rows / 4, values);
    if (++s.used == 1) __android_log_print(ANDROID_LOG_INFO, "InterpNpu", "First NPU motion result applied");
    return true;
}
