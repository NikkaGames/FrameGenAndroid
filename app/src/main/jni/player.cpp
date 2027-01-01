#include "cadence.h"
#include "gpu.h"
#include "hud.h"
#include "timing.h"
#include <EGL/egl.h>
#include <android/asset_manager_jni.h>
#include <android/choreographer.h>
#include <android/looper.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <android/surface_texture_jni.h>
#include <dlfcn.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <time.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
class Egl {
public:
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;

    void open(ANativeWindow* window) {
        display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
            throw std::runtime_error("Cannot initialize EGL");
        const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE,
            EGL_OPENGL_ES2_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
        EGLConfig config;
        EGLint count = 0;
        if (!eglChooseConfig(display, attrs, &config, 1, &count) || !count)
            throw std::runtime_error("No RGB EGL window configuration");
        const EGLint ctx[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx);
        surface = eglCreateWindowSurface(display, config, window, nullptr);
        if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE ||
                !eglMakeCurrent(display, surface, surface, context))
            throw std::runtime_error("Cannot bind the output surface");
        eglSwapInterval(display, 1);
    }

    ~Egl() {
        if (display != EGL_NO_DISPLAY) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
            if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
            eglTerminate(display);
        }
        eglReleaseThread();
    }
};

void vote_rate(ANativeWindow* window, float hz) {
    // These functions are public since API 30, but the AIDE NDK ships API 28 headers.
    void* lib = dlopen("libnativewindow.so", RTLD_NOW);
    if (!lib) return;
    using SetRate = int32_t (*)(ANativeWindow*, float, int8_t);
    using SetMode = int32_t (*)(ANativeWindow*, float, int8_t, int8_t);
    auto set_mode = reinterpret_cast<SetMode>(dlsym(lib, "ANativeWindow_setFrameRateWithChangeStrategy"));
    // FIXED_SOURCE lets SurfaceFlinger select an integer multiple of the chosen output rate.
    const int8_t fixed = 1, always = 1;
    if (!set_mode || set_mode(window, hz, fixed, always) != 0) {
        auto set_rate = reinterpret_cast<SetRate>(dlsym(lib, "ANativeWindow_setFrameRate"));
        if (set_rate) set_rate(window, hz, fixed);
    }
    dlclose(lib);
}

class Player {
public:
    const jobject asset_ref;
    Player(jobject ref, AAssetManager* assets, ASurfaceTexture* source, ANativeWindow* window,
           int w, int h, int fps, float hz, bool npu) : asset_ref(ref), assets(assets), source(source), window(window),
           width(w), height(h), automatic(fps == 0), game_fps(fps ? fps : 60), use_npu(npu), mode_hz(hz),
           timing(new Timing(game_fps, hz > 0.0f ? hz : game_fps)) {}
    ~Player() {
        live = false;
        {
            std::lock_guard<std::mutex> guard(lock);
            if (loop) ALooper_wake(loop);
        }
        if (worker.joinable()) worker.join();
        if (meter_fd >= 0) close(meter_fd);
        ASurfaceTexture_release(source);
        ANativeWindow_release(window);
    }

    void start() { worker = std::thread(&Player::run, this); }

    int meter_peer() {
        int pair[2];
        if (meter_fd >= 0 || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) != 0) return -1;
        meter_fd = pair[0];
        return pair[1];
    }

    void set_rate(float value) { mode_hz.store(value, std::memory_order_relaxed); }
    void set_panel(float value) { panel_hz.store(value, std::memory_order_relaxed); }
    void set_hud(int pct) { scale.store(pct, std::memory_order_relaxed); }
    void set_npu(bool on) { use_npu.store(on, std::memory_order_relaxed); }
    void arrived() {
        queued.fetch_add(1, std::memory_order_relaxed);
        if (sample_in.load(std::memory_order_relaxed)) {
            std::lock_guard<std::mutex> guard(lock);
            if (loop) ALooper_wake(loop);
        }
    }
    bool visible() const { return posted.load(std::memory_order_relaxed); }

    std::string issue() {
        std::lock_guard<std::mutex> guard(lock);
        return error;
    }

    void stats(char* buf, size_t size) const {
        float rate = Timing::limit(mode_hz.load(std::memory_order_relaxed));
        if (rate == 0.0f) {
            std::snprintf(buf, size, "Waiting for the display refresh rate");
            return;
        }
        char input[36] = "Detecting input rate";
        const int fps = detected.load();
        if (fps) std::snprintf(input, sizeof(input), "%d FPS input", fps);
        std::snprintf(buf, size, "%s / %d FPS output / %.0f Hz target\n%d captured, %d generated per second",
                      input, out_rate.load(), rate, real_rate.load(), gen_rate.load());
    }

private:
    AAssetManager* assets;
    ASurfaceTexture* source;
    ANativeWindow* window;
    const int width, height;
    const bool automatic;
    int game_fps;
    Cadence cadence;
    std::atomic<uint32_t> queued{0};
    std::atomic<bool> sample_in{false};
    std::atomic<int> detected{0};
    int observed = 0;
    std::atomic<bool> use_npu;
    std::atomic<float> mode_hz, panel_hz{0.0f};
    std::atomic<int> scale{0};
    std::atomic<int> meter_fd{-1};
    std::unique_ptr<Hud> hud;
    float applied = 0.0f, physical = 0.0f;
    std::unique_ptr<Timing> timing;
    std::thread worker;
    std::mutex lock;
    std::string error;
    std::atomic<bool> live{true};
    std::atomic<bool> posted{false};
    ALooper* loop = nullptr;
    AChoreographer* clock = nullptr;
    Egl* egl = nullptr;
    std::unique_ptr<Gpu> gpu;
    int64_t count_at = 0, last_hud = 0;
    int early = 0, pairs = 0, holds = 0, jumps = 0;
    int last_pct = 0;
    Sample shown{-1, -1, 1.0f}, field{-1, -1, 0.0f};
    int real = 0, made = 0, sent = 0, calls = 0, planned = 0, out_w = 0, out_h = 0;
    std::atomic<int> real_rate{0}, gen_rate{0}, out_rate{0}, hz{0};

    void fail(const char* reason) {
        std::lock_guard<std::mutex> guard(lock);
        error = reason;
        live = false;
    }

    static void tick(long now, void* data) {
        Player* p = static_cast<Player*>(data);
        if (!p->live) return;
        // Request the next vsync before this frame can block in the graphics driver.
        AChoreographer_postFrameCallback(p->clock, tick, p);
        try {
            p->present(now);
        } catch (const std::exception& e) {
            p->fail(e.what());
        }
    }

    bool set_input(int fps, float mode, float panel) {
        const float target = mode > 0.0f ? mode : fps;
        Timing next(fps, target);
        next.set_rate(target, panel);
        const bool resume = field.newer >= 0 && timing->retune(next);
        if (!resume) {
            if (Timing::long_gap(fps) != Timing::long_gap(game_fps)) {
                // Detach the external texture before attaching the other shader pipeline.
                gpu.reset();
                gpu.reset(new Gpu(assets, source, width, height, fps, use_npu.load()));
            } else {
                gpu->reset();
            }
            timing.reset(new Timing(next));
            shown = field = {-1, -1, 0.0f};
        }
        game_fps = fps;
        __android_log_print(ANDROID_LOG_INFO, "InterpPace", "Detected %d FPS input", fps);
        return !resume;
    }

    int64_t latch() {
        const int64_t stamp = gpu->latch();
        if (automatic) observed = cadence.observe(stamp, queued.load(std::memory_order_relaxed));
        return stamp;
    }

    void present(int64_t now) {
        gpu->set_npu(assets, use_npu.load(std::memory_order_relaxed));
        float mode = mode_hz.load(std::memory_order_relaxed);
        float panel = panel_hz.load(std::memory_order_relaxed);
        if (mode > 0.0f && (mode != applied || panel != physical)) {
            const float rate = Timing::limit(mode);
            timing->set_rate(mode, panel);
            if (mode != applied) vote_rate(window, rate);
            applied = mode;
            physical = panel;
            __android_log_print(ANDROID_LOG_DEBUG, "InterpPace", "Output target %.2f Hz, panel %.2f Hz", rate, panel);
        }
        ++calls;
        bool due = timing->due(now);
        int64_t jump, pause;
        int extra;
        int64_t held = gpu->poll(&jump, &pause, &extra);
        if (held >= 0 && timing->hold(held)) ++holds;
        if (pause >= 0 && timing->repeat(pause)) ++holds;
        if (jump >= 0 && timing->stretch(jump, extra)) ++jumps;
        int64_t stamp = latch();
        if (automatic) {
            const int fps = observed;
            detected.store(fps, std::memory_order_relaxed);
            if (fps && fps != game_fps && set_input(fps, mode, panel)) {
                stamp = gpu->latch();
                due = timing->due(now);
            }
            // A SurfaceTexture can replace a waiting buffer without a second notification.
            // Drain it between swaps when output callbacks could hide a faster producer.
            const int scans = hz.load(std::memory_order_relaxed);
            sample_in.store((mode > 0.0f && mode <= game_fps * 1.1f) ||
                            (scans > 0 && scans <= game_fps * 1.1f), std::memory_order_relaxed);
        }
        // A fresh automatic session has no measured input interval yet.
        const bool blend = (!automatic || observed > 0) && timing->can_mix();
        if ((blend || due) && timing->accept(stamp)) {
            timespec arrival;
            clock_gettime(CLOCK_MONOTONIC, &arrival);
            gpu->copy_to(timing->push(now, arrival.tv_sec * 1000000000LL + arrival.tv_nsec), blend);
            if (blend) {
                const int64_t id = timing->probe_id();
                gpu->probe(id, timing->near_hold(id), timing->on_grid(), timing->wide_probe(), timing->stride_on());
            }
            ++real;
        }
        if (!due) return;
        ++planned;
        Sample frame = timing->at(now, blend);
        EGLint w = 0, h = 0;
        if (!eglQuerySurface(egl->display, egl->surface, EGL_WIDTH, &w) ||
                !eglQuerySurface(egl->display, egl->surface, EGL_HEIGHT, &h))
            throw std::runtime_error("Output surface was lost");
        int pct = scale.load(std::memory_order_relaxed);
        bool changed = !(frame == shown) || w != out_w || h != out_h;
        bool repaint = pct != last_pct || (pct && now - last_hud >= 250000000);
        if (frame.newer >= 0 && (changed || repaint)) {
            int a = int(frame.older % Timing::slots), b = int(frame.newer % Timing::slots);
            bool generated = frame.older != frame.newer;
            if (generated && !field.same_pair(frame)) {
                if (gpu->finish(frame)) ++early;
                ++pairs;
                field = frame;
            }
            const float rate = Timing::limit(panel > 0.0f ? std::min(mode, panel) : mode);
            gpu->draw(a, b, frame.phase, w, h, std::lround(rate) >= 3 * game_fps);
            if (pct) {
                if (!hud) hud.reset(new Hud(assets, meter_fd.load()));
                hud->draw(w, h, pct, out_rate.load(), detected.load(), gpu->npu_use(), now);
            } else if (hud) {
                hud.reset();
            }
            if (!eglSwapBuffers(egl->display, egl->surface))
                throw std::runtime_error("Could not present a game frame");
            last_hud = now;
            last_pct = pct;
            // BufferQueue can accept two swaps back to back. Their display scans are still distinct.
            if (hud && changed) hud->stamp(now);
            posted.store(true, std::memory_order_relaxed);
            out_w = w;
            out_h = h;
            shown = frame;
            if (changed) {
                ++sent;
                if (generated) ++made;
            }
        }
        Sample next{frame.newer, timing->next(frame.newer), 0.0f};
        if (blend && next.newer >= 0) gpu->prepare(next, timing->split());
        if (!count_at) count_at = now;
        if (now - count_at >= 1000000000LL) {
            double sec = (now - count_at) / 1e9;
            real_rate = std::lround(real / sec);
            gen_rate = std::lround(made / sec);
            out_rate = std::lround(sent / sec);
            hz = std::lround(calls / sec);
            __android_log_print(ANDROID_LOG_DEBUG, "InterpPace",
                "%dx%d: %d callbacks, %ld scheduled, %d captured, %d generated, %d submitted per second, "
                "%d/%d motion pairs prepared early, %d holds bridged, %d large steps retimed",
                out_w, out_h, hz.load(), std::lround(planned / sec), real_rate.load(),
                gen_rate.load(), out_rate.load(), early, pairs, holds, jumps);
            count_at = now;
            early = pairs = holds = jumps = 0;
            real = made = sent = calls = planned = 0;
        }
    }

    void run() {
        Egl ctx;
        try {
            {
                std::lock_guard<std::mutex> guard(lock);
                loop = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);
            }
            if (!loop) throw std::runtime_error("Cannot create render looper");
            ctx.open(window);
            egl = &ctx;
            gpu.reset(new Gpu(assets, source, width, height, game_fps, use_npu.load()));
            if (!automatic) detected = game_fps;
            clock = AChoreographer_getInstance();
            if (!clock) throw std::runtime_error("Display vsync is unavailable");
            AChoreographer_postFrameCallback(clock, tick, this);
            while (live) {
                const int event = ALooper_pollOnce(-1, nullptr, nullptr, nullptr);
                if (event == ALOOPER_POLL_ERROR) {
                    fail("Render looper failed");
                } else if (event == ALOOPER_POLL_WAKE && live && sample_in.load(std::memory_order_relaxed)) {
                    latch();
                }
            }
        } catch (const std::exception& e) {
            fail(e.what());
        }
        hud.reset();
        gpu.reset();
        std::lock_guard<std::mutex> guard(lock);
        loop = nullptr;
    }
};
}

extern "C" JNIEXPORT jlong JNICALL
Java_ge_nikka_interp_Player_start(JNIEnv* env, jclass, jobject res, jobject input, jobject output,
                                  jint w, jint h, jint fps, jfloat target, jboolean npu) {
    auto assets = res ? AAssetManager_fromJava(env, res) : nullptr;
    std::unique_ptr<ASurfaceTexture, decltype(&ASurfaceTexture_release)> source(
            input ? ASurfaceTexture_fromSurfaceTexture(env, input) : nullptr, ASurfaceTexture_release);
    std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> window(
            output ? ANativeWindow_fromSurface(env, output) : nullptr, ANativeWindow_release);
    if (!assets || !source || !window || w <= 0 || h <= 0 || (fps != 0 && (fps < 20 || fps > 185)) ||
            !(target >= 0.0f && std::isfinite(target))) {
        if (!env->ExceptionCheck())
            env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid render surface or rate");
        return 0;
    }
    // AAssetManager_fromJava borrows the manager. The render thread also opens assets on later HUD toggles.
    jobject ref = env->NewGlobalRef(res);
    if (!ref) {
        if (!env->ExceptionCheck())
            env->ThrowNew(env->FindClass("java/lang/OutOfMemoryError"), "Could not retain render assets");
        return 0;
    }
    try {
        std::unique_ptr<Player> player(new Player(ref, assets, source.get(), window.get(), w, h, fps, target, npu));
        source.release();
        window.release();
        player->start();
        return reinterpret_cast<jlong>(player.release());
    } catch (const std::exception& e) {
        env->DeleteGlobalRef(ref);
        env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), e.what());
        return 0;
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_ge_nikka_interp_Player_meterPeer(JNIEnv*, jclass, jlong handle) {
    return reinterpret_cast<Player*>(handle)->meter_peer();
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_serveHud(JNIEnv*, jclass, jint fd) {
    Meter::serve(fd);
}

extern "C" JNIEXPORT jobject JNICALL
Java_ge_nikka_interp_Player_hudRect(JNIEnv* env, jclass, jint w, jint h, jint pct) {
    Hud::Box box = Hud::bounds(w, h, pct);
    jclass rect = env->FindClass("android/graphics/Rect");
    if (!rect) return nullptr;
    jmethodID init = env->GetMethodID(rect, "<init>", "(IIII)V");
    if (!init) return nullptr;
    return env->NewObject(rect, init, box.pad, box.pad, box.pad + box.w, box.pad + box.h);
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_arrived(JNIEnv*, jclass, jlong handle) {
    reinterpret_cast<Player*>(handle)->arrived();
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_rate(JNIEnv* env, jclass, jlong handle, jfloat hz) {
    if (!(hz > 0.0f && std::isfinite(hz))) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid output refresh rate");
        return;
    }
    reinterpret_cast<Player*>(handle)->set_rate(hz);
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_panel(JNIEnv* env, jclass, jlong handle, jfloat hz) {
    if (!(hz > 0.0f && std::isfinite(hz))) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid panel refresh rate");
        return;
    }
    reinterpret_cast<Player*>(handle)->set_panel(hz);
}

extern "C" JNIEXPORT jstring JNICALL
Java_ge_nikka_interp_Player_issue(JNIEnv* env, jclass, jlong handle) {
    std::string error = reinterpret_cast<Player*>(handle)->issue();
    return error.empty() ? nullptr : env->NewStringUTF(error.c_str());
}

extern "C" JNIEXPORT jboolean JNICALL
Java_ge_nikka_interp_Player_shown(JNIEnv*, jclass, jlong handle) {
    return reinterpret_cast<Player*>(handle)->visible();
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_npu(JNIEnv*, jclass, jlong handle, jboolean on) {
    reinterpret_cast<Player*>(handle)->set_npu(on);
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_overlay(JNIEnv* env, jclass, jlong handle, jint pct) {
    if (pct < 0 || pct > 200) {
        env->ThrowNew(env->FindClass("java/lang/IllegalArgumentException"), "Invalid performance overlay");
        return;
    }
    reinterpret_cast<Player*>(handle)->set_hud(pct);
}

extern "C" JNIEXPORT jstring JNICALL
Java_ge_nikka_interp_Player_stats(JNIEnv* env, jclass, jlong handle) {
    char buf[128];
    reinterpret_cast<Player*>(handle)->stats(buf, sizeof(buf));
    return env->NewStringUTF(buf);
}

extern "C" JNIEXPORT void JNICALL
Java_ge_nikka_interp_Player_close(JNIEnv* env, jclass, jlong handle) {
    if (!handle) return;
    Player* player = reinterpret_cast<Player*>(handle);
    jobject ref = player->asset_ref;
    delete player;
    env->DeleteGlobalRef(ref);
}
