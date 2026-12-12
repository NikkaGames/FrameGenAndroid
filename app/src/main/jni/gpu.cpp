#include "gpu.h"
#include "hints.h"
#include <EGL/egl.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
const GLfloat quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
// One search row per four-pixel vertical offset from -72 through +72.
constexpr int row_count = 37;

int map_side(int side, int edge, int fps) {
    // Keep direct shading at the two capped capture sizes. Large captures share a 960 px analysis grid.
    const int limit = Timing::long_gap(fps) && edge <= 1280 ? 1280 : 960;
    // Motion vectors use analysis pixels. Preserve their screen-space range on native-resolution captures.
    if (edge <= limit) return side;
    return std::max(1, int(std::lround(side * (float(limit) / edge))));
}

std::string read_src(AAssetManager* assets, const char* name) {
    std::unique_ptr<AAsset, decltype(&AAsset_close)> file(
        AAssetManager_open(assets, name, AASSET_MODE_BUFFER), AAsset_close);
    if (!file) throw std::runtime_error(std::string("Missing shader ") + name);
    auto bytes = static_cast<const char*>(AAsset_getBuffer(file.get()));
    if (!bytes) throw std::runtime_error(std::string("Cannot read shader ") + name);
    return std::string(bytes, AAsset_getLength(file.get()));
}

GLuint shader(GLenum type, const std::string& code) {
    GLuint id = glCreateShader(type);
    const char* text = code.c_str();
    glShaderSource(id, 1, &text, nullptr);
    glCompileShader(id);
    GLint ok = 0;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char msg[1024] = {};
        glGetShaderInfoLog(id, sizeof(msg), nullptr, msg);
        glDeleteShader(id);
        throw std::runtime_error(std::string("Shader compile failed: ") + msg);
    }
    return id;
}

GLuint link_prog(GLuint prog) {
    glLinkProgram(prog);
    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char msg[1024] = {};
        glGetProgramInfoLog(prog, sizeof(msg), nullptr, msg);
        glDeleteProgram(prog);
        throw std::runtime_error(std::string("Shader link failed: ") + msg);
    }
    return prog;
}

GLuint program(GLuint vert, const std::string& frag) {
    GLuint fs = shader(GL_FRAGMENT_SHADER, frag);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vert);
    glAttachShader(prog, fs);
    glBindAttribLocation(prog, 0, "point");
    glBindAttribLocation(prog, 1, "pos_uv");
    glBindAttribLocation(prog, 2, "tint");
    glDeleteShader(fs);
    return link_prog(prog);
}

void bind_tex(GLenum target, GLuint id, GLint filter = GL_LINEAR) {
    glBindTexture(target, id);
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

GLuint shader_pair(const std::string& vertex, const std::string& frag) {
    GLuint vert = shader(GL_VERTEX_SHADER, vertex);
    try {
        GLuint prog = program(vert, frag);
        glDeleteShader(vert);
        return prog;
    } catch (...) {
        glDeleteShader(vert);
        throw;
    }
}
}

GLuint load_gl(AAssetManager* assets, const char* vertex, const char* frag) {
    return shader_pair(read_src(assets, vertex), read_src(assets, frag));
}

struct Gpu::Search {
    enum Kind { regional, object, fine };
    GLuint pass = 0, picks = 0, centers = 0;
    int width, height, groups_x;

    Search(int w, int h) : width(w), height(h), groups_x(w) {}

    ~Search() {
        if (centers) glDeleteTextures(1, &centers);
        if (picks) glDeleteTextures(1, &picks);
        if (pass) glDeleteProgram(pass);
    }

    void storage(GLuint& id, GLenum format) const {
        glGenTextures(1, &id);
        bind_tex(GL_TEXTURE_2D, id, GL_NEAREST);
        glTexStorage2D(GL_TEXTURE_2D, 1, format, width, height);
        if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot allocate search texture");
    }

    void open(AAssetManager* assets, const std::string& code, Kind kind, float dx, float dy) {
        GLuint cs = shader(GL_COMPUTE_SHADER, "#version 310 es\n#define texture2D texture\n" + code);
        GLuint prog = glCreateProgram();
        glAttachShader(prog, cs);
        glDeleteShader(cs);
        pass = link_prog(prog);
        glUseProgram(pass);
        glUniform1i(glGetUniformLocation(pass, "centers"), 8);
        glUniform2f(glGetUniformLocation(pass, "pixel"), dx, dy);
        if (kind != regional) {
            glUniform1i(glGetUniformLocation(pass, "older"), 0);
            glUniform1i(glGetUniformLocation(pass, "newer"), 1);
            if (kind == fine) {
                groups_x = (width + 3) / 4;
                glUniform1i(glGetUniformLocation(pass, "field"), 2);
                glUniform1i(glGetUniformLocation(pass, "pan"), 5);
            } else {
                glUniform1i(glGetUniformLocation(pass, "paths"), 3);
                glUniform1i(glGetUniformLocation(pass, "camera"), 4);
                glUniform1i(glGetUniformLocation(pass, "pose"), 5);
            }
            storage(picks, GL_RGBA8);
        } else {
            glUniform1i(glGetUniformLocation(pass, "rows"), 0);
            glUniform1i(glGetUniformLocation(pass, "colorA"), 2);
            glUniform1i(glGetUniformLocation(pass, "colorB"), 3);
            glUniform1f(glGetUniformLocation(pass, "lane"), 1.f / (row_count * width));
        }
        // Preserve the rasterizer's sample centers. Recomputing them can break a close match.
        storage(centers, GL_RGBA32F);
        GLuint draw = shader_pair("#version 300 es\n#define attribute in\n#define varying out\n" +
                                  read_src(assets, "quad.vert"), read_src(assets, "center.frag"));
        GLuint target = 0;
        glGenFramebuffers(1, &target);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, centers, 0);
        bool ready = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        if (ready) {
            glUseProgram(draw);
            glViewport(0, 0, width, height);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            ready = glGetError() == GL_NO_ERROR;
        }
        glDeleteFramebuffers(1, &target);
        glDeleteProgram(draw);
        if (!ready) throw std::runtime_error("Cannot render search coordinates");
    }

    void run(GLuint dest) const {
        glUseProgram(pass);
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, centers);
        // A preceding draw can still be reading the map that this dispatch overwrites.
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
        glBindImageTexture(0, dest, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8);
        glDispatchCompute(groups_x, height, 1);
        glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT | GL_FRAMEBUFFER_BARRIER_BIT);
    }
};

struct Gpu::Pins {
    GLuint build = 0, grid = 0, target = 0, pass = 0, pan = 0;
    GLint phase = -1, pan_at = -1;
    uint64_t first = 0, last = 0;

    ~Pins() {
        for (GLuint id : {build, pass, pan}) if (id) glDeleteProgram(id);
        glDeleteFramebuffers(1, &target);
        glDeleteTextures(1, &grid);
    }

    void open(AAssetManager* assets, GLuint vert, GLuint guide_vs, const std::string& display,
              bool pair_map, int w, int h) {
        build = program(vert, read_src(assets, "pins.frag"));
        glUseProgram(build);
        glUniform1i(glGetUniformLocation(build, "newer"), 1);
        glUniform2f(glGetUniformLocation(build, "texel"), 1.f / w, 1.f / h);
        glGenTextures(1, &grid);
        bind_tex(GL_TEXTURE_2D, grid, GL_NEAREST);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, w / 2, h / 2);
        glGenFramebuffers(1, &target);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, grid, 0);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (glGetError() != GL_NO_ERROR || !target || status != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Cannot allocate edge mask");
        pass = program(guide_vs, "#define EDGE_MASK\n" + display);
        phase = glGetUniformLocation(pass, "phase");
        if (pair_map) {
            pan = program(guide_vs, "#define PAN_OUT\n#define EDGE_MASK\n" + display);
            pan_at = glGetUniformLocation(pan, "phase");
        }
    }
};

struct Gpu::ZeroFlow {
    GLuint classify = 0, shade = 0, mask = 0, target = 0;

    ~ZeroFlow() {
        if (classify) glDeleteProgram(classify);
        if (shade) glDeleteProgram(shade);
        glDeleteFramebuffers(1, &target);
        glDeleteTextures(1, &mask);
    }

    void open(AAssetManager* assets, GLuint vert, const std::string& code, int w, int h) {
        classify = shader_pair("#version 300 es\n#define attribute in\n#define varying out\n" +
                               read_src(assets, "quad.vert"), read_src(assets, "zero.frag"));
        glUseProgram(classify);
        glUniform1i(glGetUniformLocation(classify, "flow"), 2);
        shade = program(vert, "#define ZERO_FLOW\n" + code);
        glGenTextures(1, &mask);
        glActiveTexture(GL_TEXTURE3);
        bind_tex(GL_TEXTURE_2D, mask, GL_NEAREST);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8, w, h);
        glGenFramebuffers(1, &target);
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, mask, 0);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (glGetError() != GL_NO_ERROR || !target || status != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Cannot allocate zero-motion mask");
    }

    void draw(const Gpu& gpu) const {
        glBindFramebuffer(GL_FRAMEBUFFER, target);
        glViewport(0, 0, gpu.patch_w, gpu.patch_h);
        glUseProgram(classify);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, mask);
        glBindFramebuffer(GL_FRAMEBUFFER, gpu.fbo[guide]);
        glViewport(0, 0, gpu.guide_w, gpu.guide_h);
        glUseProgram(shade);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
};

struct Gpu::Scene {
    GLuint check = 0, query = 0;
    uint64_t next = 0;
    bool quiet = false, pending = false;

    ~Scene() {
        if (check) glDeleteProgram(check);
        glDeleteQueries(1, &query);
    }

    void open(AAssetManager* assets, GLuint vert) {
        check = program(vert, read_src(assets, "quiet.frag"));
        glUseProgram(check);
        glUniform1i(glGetUniformLocation(check, "newer"), 1);
        glGenQueries(1, &query);
        if (glGetError() != GL_NO_ERROR || !query) throw std::runtime_error("Cannot query scene motion");
    }

    void observe(Gpu& gpu, int a, int b, int stride) {
        if (pending) {
            GLuint ready = 0;
            glGetQueryObjectuiv(query, GL_QUERY_RESULT_AVAILABLE, &ready);
            if (!ready) return;
            GLuint result = 0;
            glGetQueryObjectuiv(query, GL_QUERY_RESULT, &result);
            quiet = result != 0;
            pending = false;
        }
        if (gpu.serial[b] < next) return;
        next = gpu.serial[b] + stride;
        gpu.bind_pair(small0 + a, small0 + b);
        glBindFramebuffer(GL_FRAMEBUFFER, gpu.fbo[rough]);
        glViewport(0, 0, 1, 1);
        glUseProgram(check);
        glBeginQuery(GL_ANY_SAMPLES_PASSED, query);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glEndQuery(GL_ANY_SAMPLES_PASSED);
        pending = true;
    }
};

struct Gpu::Strokes {
    struct Pass {
        GLuint save = 0, load = 0;
        GLint save_at = -1, load_at = -1;

        ~Pass() {
            if (save) glDeleteProgram(save);
            if (load) glDeleteProgram(load);
        }

        void open(AAssetManager* assets, const std::string& display) {
            const std::string vert = "#version 310 es\n#define attribute in\n#define varying out\n" + read_src(assets, "quad.vert");
            const std::string head = "#version 310 es\n#define varying in\n#define texture2D texture\nprecision highp int;\n"
                                     "layout(location=0) out mediump vec4 out_rgb;\n#define gl_FragColor out_rgb\n";
            save = shader_pair(vert, head + "#define SAVE_PIN\n" + display);
            load = shader_pair(vert, head + "#define LOAD_PIN\n" + display);
            save_at = glGetUniformLocation(save, "phase");
            load_at = glGetUniformLocation(load, "phase");
        }
    } moving;
    std::unique_ptr<Pass> still;
    GLuint grid = 0;
    int first = -1, last = -1;

    ~Strokes() { glDeleteTextures(1, &grid); }

    bool storage(int w, int h) {
        if (grid) return true;
        glGenTextures(1, &grid);
        glActiveTexture(GL_TEXTURE5);
        bind_tex(GL_TEXTURE_2D, grid, GL_NEAREST);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, w, h);
        return glGetError() == GL_NO_ERROR && grid;
    }

    void select(int a, int b, float phase, bool quiet) {
        const Pass& pass = quiet && still ? *still : moving;
        if (first == a && last == b) {
            glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
            glActiveTexture(GL_TEXTURE5);
            glBindTexture(GL_TEXTURE_2D, grid);
            glUseProgram(pass.load);
            glUniform1f(pass.load_at, phase);
        } else {
            // The preceding pair can still be sampling this texture when the next pair starts.
            glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT);
            glBindImageTexture(0, grid, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
            glUseProgram(pass.save);
            glUniform1f(pass.save_at, phase);
            first = a;
            last = b;
        }
    }
};

struct Gpu::Flat {
    GLuint sampler = 0, shade = 0, pass = 0, cached = 0;
    bool active = false;

    ~Flat() {
        for (GLuint id : {shade, pass, cached}) if (id) glDeleteProgram(id);
        glDeleteSamplers(1, &sampler);
    }

    void select(Gpu& gpu, bool use) {
        if (active == use) return;
        active = use;
        std::swap(shade, gpu.show);
        std::swap(pass, gpu.resolve);
        gpu.blend_at = glGetUniformLocation(gpu.show, "phase");
        gpu.guide_on = glGetUniformLocation(gpu.show, "guide_out");
        gpu.use_mask = glGetUniformLocation(gpu.show, "has_mask");
        gpu.view_at = glGetUniformLocation(gpu.show, "map_pass");
        gpu.fine_at = glGetUniformLocation(gpu.resolve, "phase");
        if (gpu.pins) {
            std::swap(cached, gpu.pins->pass);
            gpu.pins->phase = glGetUniformLocation(gpu.pins->pass, "phase");
        }
    }
};

struct Gpu::Query {
    PFNGLGENQUERIESEXTPROC gen = nullptr;
    PFNGLDELETEQUERIESEXTPROC del = nullptr;
    PFNGLBEGINQUERYEXTPROC begin = nullptr;
    PFNGLENDQUERYEXTPROC end = nullptr;
    PFNGLGETQUERYOBJECTUIVEXTPROC get = nullptr;
    static constexpr int count = 4 * Timing::slots;
    GLuint prog = 0, thumb[2] = {}, stride = 0, bands = 0, pause = 0, ids[count] = {};
    GLuint travel = 0, vote = 0, tracks[2] = {};
    GLint gate = -1, strong = -1;
    bool tracking = false, grid = false;
    int64_t serial[count], first = -1, last = -1;
    uint8_t extras[count] = {};
    int pending = 0;

    Query(AAssetManager* assets, GLuint vert, bool slow, int w, int h) {
        std::fill_n(serial, count, -1);
        const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        const bool core = ver && std::strstr(ver, "OpenGL ES 3.");
        const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (!core && (!ext || !std::strstr(ext, "GL_EXT_occlusion_query_boolean"))) return;
        gen = reinterpret_cast<decltype(gen)>(eglGetProcAddress(core ? "glGenQueries" : "glGenQueriesEXT"));
        del = reinterpret_cast<decltype(del)>(eglGetProcAddress(core ? "glDeleteQueries" : "glDeleteQueriesEXT"));
        begin = reinterpret_cast<decltype(begin)>(eglGetProcAddress(core ? "glBeginQuery" : "glBeginQueryEXT"));
        end = reinterpret_cast<decltype(end)>(eglGetProcAddress(core ? "glEndQuery" : "glEndQueryEXT"));
        get = reinterpret_cast<decltype(get)>(eglGetProcAddress(core ? "glGetQueryObjectuiv" : "glGetQueryObjectuivEXT"));
        if (!gen || !del || !begin || !end || !get) return;
        prog = program(vert, read_src(assets, "hold.frag"));
        bands = program(vert, read_src(assets, "bands.frag"));
        if (slow) {
            const std::string src = read_src(assets, "track.frag");
            tracks[0] = program(vert, "#define TRACK_ROW\n" + src);
            tracks[1] = program(vert, src);
            for (GLuint pass : tracks) {
                glUseProgram(pass);
                glUniform1i(glGetUniformLocation(pass, "older"), 0);
                glUniform1i(glGetUniformLocation(pass, "newer"), 1);
                glUniform1i(glGetUniformLocation(pass, "rows"), 2);
                glUniform2f(glGetUniformLocation(pass, "pixel"), 1.f / 160, float(w) / (160 * h));
            }
        }
        travel = program(vert, read_src(assets, "travel.frag"));
        for (GLuint pass : {prog, bands}) {
            glUseProgram(pass);
            glUniform1i(glGetUniformLocation(pass, "start"), 0);
            glUniform1i(glGetUniformLocation(pass, "prior"), 1);
            glUniform1i(glGetUniformLocation(pass, "older"), 2);
            glUniform1i(glGetUniformLocation(pass, "newer"), 3);
        }
        glUseProgram(prog);
        gate = glGetUniformLocation(prog, "gate");
        glUniform2f(gate, 0.25f, 0.70f);
        const std::string shader = read_src(assets, "thumb.frag");
        thumb[0] = program(vert, "#define FINE_TIME\n" + shader);
        thumb[1] = program(vert, shader);
        for (GLuint pass : thumb) {
            glUseProgram(pass);
            glUniform1i(glGetUniformLocation(pass, "source"), 0);
            glUniform1i(glGetUniformLocation(pass, "prior"), 1);
        }
        glUseProgram(travel);
        glUniform1i(glGetUniformLocation(travel, "history"), 0);
        glUniform1i(glGetUniformLocation(travel, "prior"), 1);
        glUniform1i(glGetUniformLocation(travel, "first"), 2);
        glUniform1i(glGetUniformLocation(travel, "middle"), 3);
        glUniform1i(glGetUniformLocation(travel, "last"), 4);
        stride = program(vert, read_src(assets, "stride.frag"));
        glUseProgram(stride);
        glUniform1i(glGetUniformLocation(stride, "history"), 0);
        pause = program(vert, read_src(assets, "pause.frag"));
        glUseProgram(pause);
        glUniform1i(glGetUniformLocation(pause, "bands"), 4);
        vote = program(vert, read_src(assets, "vote.frag"));
        glUseProgram(vote);
        glUniform1i(glGetUniformLocation(vote, "regions"), 4);
        strong = glGetUniformLocation(vote, "strong");
        gen(count, ids);
    }

    void submit(int slot, int64_t id, int extra = 0) {
        begin(GL_ANY_SAMPLES_PASSED_EXT, ids[slot]);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        end(GL_ANY_SAMPLES_PASSED_EXT);
        serial[slot] = id;
        extras[slot] = extra;
        ++pending;
    }

    ~Query() {
        if (prog) {
            del(count, ids);
            glDeleteProgram(vote);
            for (GLuint pass : tracks) if (pass) glDeleteProgram(pass);
            glDeleteProgram(travel);
            glDeleteProgram(pause);
            glDeleteProgram(bands);
            glDeleteProgram(stride);
            for (GLuint pass : thumb) glDeleteProgram(pass);
            glDeleteProgram(prog);
        }
    }
};

Gpu::Gpu(AAssetManager* assets, ASurfaceTexture* input, int w, int h, int fps, bool npu)
    : source(input), width(w), height(h), map_w(map_side(w, std::max(w, h), fps)),
      map_h(map_side(h, std::max(w, h), fps)), tiles_x((map_w + 17) / 18), tiles_y((map_h + 17) / 18),
      fine_w((map_w + 11) / 12), fine_h((map_h + 11) / 12),
      patch_w((map_w + 3) / 4), patch_h((map_h + 3) / 4), small_w((map_w + 7) / 8), small_h((map_h + 7) / 8),
      wide_w((map_w + 79) / 80), wide_h((map_h + 79) / 80), seed_w((map_w + 15) / 16), seed_h((map_h + 15) / 16),
      side_w((map_w + 6) / 7), side_h((map_h + 6) / 7), matte_w((map_w + 5) / 6), matte_h((map_h + 5) / 6),
      guide_w((4 * map_w + 2) / 5), guide_h((4 * map_h + 2) / 5) {
    const float dx = 1.f / map_w, dy = 1.f / map_h;
    glDisable(GL_DITHER); // Search coordinates and motion codes must survive a render pass.
    GLuint vert = shader(GL_VERTEX_SHADER, read_src(assets, "quad.vert"));
    copy = program(vert, read_src(assets, "copy.frag"));
    pack = program(vert, read_src(assets, "patch.frag"));
    reduce = program(vert, read_src(assets, "reduce.frag"));
    const std::string range = (Timing::long_gap(fps) ? "#define LONG_PAIR\n" : "") + read_src(assets, "motion.glsl");
    auto motion_src = [&](const char* name) { return range + read_src(assets, name); };
    const std::string cam_src = motion_src("camera.frag");
    camera[0] = program(vert, cam_src);
    camera[1] = program(vert, "#define PAN_GRID\n" + cam_src);
    camera[2] = Timing::long_gap(fps) ? program(vert, "#define TRACK_CAM\n#define PAN_GRID\n" + cam_src) : 0;
    plane = program(vert, motion_src("plane.frag"));
    minimum = program(vert, read_src(assets, "minimum.frag"));
    search = program(vert, motion_src("search.frag"));
    wide = program(vert, motion_src("wide.frag"));
    flow = program(vert, motion_src("flow.frag"));
    const std::string fine_src = motion_src("refine.glsl");
    const std::string fine_fs = fine_src + read_src(assets, "refine.frag");
    edge = program(vert, motion_src("edge.frag"));
    const bool slow = Timing::long_gap(fps);
    const bool native_map = w > 1.2f * map_w || h > 1.2f * map_h;
    const std::string warp = !slow && native_map ? "#define WARP_PASS\n#define SHORT_MAP\n" : "#define WARP_PASS\n";
    GLint vert_tex = 0, all_tex = 0;
    if (slow && native_map) {
        glGetIntegerv(GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, &vert_tex);
        glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &all_tex);
    }
    // The longest fragment program uses eight samplers. The vertex camera lookup counts separately.
    const bool pair_map = vert_tex > 0 && all_tex >= 9;
    const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    int major = 0, minor = 0;
    if (ver) std::sscanf(ver, "OpenGL ES %d.%d", &major, &minor);
    GLuint guide_vs = pair_map ? shader(GL_VERTEX_SHADER, range + read_src(assets, "guide.vert")) : vert;
    const std::string view_def = pair_map ? "#define PAIR_VIEW\n" : "";
    // Without a resolve pass, every low-rate draw writes color directly to the window.
    const std::string direct = slow && !native_map ? "#define DIRECT_OUT\n" : "";
    const std::string shade = direct + view_def + warp + motion_src("show.frag");
    show = program(guide_vs, shade);
    auto bind_out = [&](GLuint pass, bool pan) {
        glUseProgram(pass);
        glUniform1i(glGetUniformLocation(pass, "older"), 0);
        glUniform1i(glGetUniformLocation(pass, "newer"), 1);
        glUniform1i(glGetUniformLocation(pass, "flow"), 2);
        glUniform1i(glGetUniformLocation(pass, "guide"), 4);
        glUniform1i(glGetUniformLocation(pass, "pins"), 5);
        glUniform1i(glGetUniformLocation(pass, "front"), 3);
        glUniform1i(glGetUniformLocation(pass, "pose"), 7);
        glUniform2f(glGetUniformLocation(pass, "pixel"), dx, dy);
        glUniform2f(glGetUniformLocation(pass, "texel"), 1.f / w, 1.f / h);
        glUniform2f(glGetUniformLocation(pass, "guide_px"), 1.f / guide_w, 1.f / guide_h);
        if (pair_map) {
            // Only the selected quad reaches the fragment stage; each program carries its own sampling code.
            glUniform1i(glGetUniformLocation(pass, "camera"), 6);
            glUniform1i(glGetUniformLocation(pass, "map_pass"), pan ? 1 : 2);
        }
    };
    std::string display;
    if (native_map) {
        display = "#define WARP_PASS\n" + motion_src(slow ? "resolve.frag" : "sample.frag");
        resolve = program(guide_vs, display);
        bind_out(resolve, false);
        if (pair_map) {
            pan_show = program(guide_vs, "#define PAN_OUT\n" + display);
            bind_out(pan_show, true);
        }
        fine_at = glGetUniformLocation(resolve, "phase");
        if (pair_map) {
            pan_at = glGetUniformLocation(pan_show, "phase");
            view_at = glGetUniformLocation(show, "map_pass");
        }
    }
    const std::string scorer = slow ? motion_src("object.glsl") : "";
    const std::string obj_src = slow ? scorer + read_src(assets, "object.frag") : "";
    if (ext && std::strstr(ext, "GL_EXT_color_buffer_float") &&
            (major > 3 || (major == 3 && minor >= 1))) {
        candidates.reset(new Search(slow ? seed_w : wide_w, slow ? seed_h : wide_h));
        try {
            // Long pairs retain raster rounding for fractional vectors. Only their candidate index is stored.
            const std::string code = slow ? scorer + read_src(assets, "object.comp") :
                    "#define WIDE_GRID\n" + motion_src("wide.frag") + read_src(assets, "wide.comp");
            candidates->open(assets, code, slow ? Search::object : Search::regional, dx, dy);
            if (slow) object = program(vert, "#define GROUP_PICK\n" + obj_src);
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Motion compute unavailable: %s\n", e.what());
            candidates.reset();
        }
        fine_pick.reset(new Search(fine_w, fine_h));
        try {
            fine_pick->open(assets, "#define FINE_GRID\n#define FINE_PICK\n" + fine_src +
                    read_src(assets, "refine.comp"), Search::fine, dx, dy);
            glUseProgram(fine_pick->pass);
            glUniform2f(glGetUniformLocation(fine_pick->pass, "grid"), tiles_x, tiles_y);
            refine = program(vert, "#define FINE_PICK\n" + fine_fs);
            glUseProgram(refine);
            glUniform1i(glGetUniformLocation(refine, "picks"), 3);
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Fine motion compute unavailable: %s\n", e.what());
            fine_pick.reset();
        }
    }
    if (!fine_pick) refine = program(vert, fine_fs);
    if (slow) {
        if (!candidates) object = program(vert, obj_src);
        const std::string pose_src = read_src(assets, "project.frag");
        curve = program(vert, motion_src("curve.frag"));
        glUseProgram(curve);
        glUniform1i(glGetUniformLocation(curve, "pose"), 7);
        arc_at = glGetUniformLocation(curve, "phase");
        const std::string view_src = "#define VIEW_TRACK\n" + read_src(assets, "track.frag");
        corners = program(vert, read_src(assets, "sites.frag"));
        view_row = program(vert, "#define TRACK_ROW\n" + view_src);
        view_vec = program(vert, view_src);
        rank = program(vert, "#define RANK_POSE\n" + pose_src);
        fit = program(vert, "#define FIT_POSE\n" + pose_src);
        project = program(vert, pose_src);
        for (GLuint pass : {corners, view_row, view_vec, rank, fit, project}) {
            glUseProgram(pass);
            glUniform1i(glGetUniformLocation(pass, "older"), 0);
            glUniform1i(glGetUniformLocation(pass, "newer"), 1);
            glUniform1i(glGetUniformLocation(pass, "rows"), 2);
            glUniform1i(glGetUniformLocation(pass, "tracks"), 3);
            glUniform1i(glGetUniformLocation(pass, "sites"), 4);
            glUniform1i(glGetUniformLocation(pass, "winner"), 0);
            glUniform2f(glGetUniformLocation(pass, "pixel"), 1.f / 160, dy / (160 * dx));
            glUniform2f(glGetUniformLocation(pass, "step_uv"), 1.f / 160, dy / (160 * dx));
        }
        match = program(vert, motion_src("match.frag"));
        sides = program(vert, motion_src("sides.frag"));
        support = program(vert, motion_src("detail.frag"));
        front = program(vert, motion_src("front.frag"));
        survey = program(vert, motion_src("scene.frag"));
        smooth = program(vert, motion_src("smooth.frag"));
        expose = program(vert, motion_src("visible.frag"));
        gather = program(vert, motion_src("local.frag"));
        segment = program(vert, motion_src("matte.frag"));
        blend = program(guide_vs, motion_src("blend.frag"));
        mix_pass = glGetUniformLocation(blend, "map_pass");
        for (GLuint pass : {match, sides, support, expose, gather, segment, blend, object}) {
            glUseProgram(pass);
            glUniform1i(glGetUniformLocation(pass, "older"), 0);
            glUniform1i(glGetUniformLocation(pass, "newer"), 1);
            glUniform2f(glGetUniformLocation(pass, "pixel"), dx, dy);
        }
        glUseProgram(match);
        glUniform1i(glGetUniformLocation(match, "camera"), 2);
        glUniform1i(glGetUniformLocation(match, "coarse"), 3);
        glUseProgram(sides);
        glUniform1i(glGetUniformLocation(sides, "seeds"), 2);
        glUniform1i(glGetUniformLocation(sides, "field"), 3);
        glUniform1i(glGetUniformLocation(sides, "camera"), 4);
        glUniform2f(glGetUniformLocation(sides, "cells"), seed_w, seed_h);
        glUseProgram(support);
        glUniform1i(glGetUniformLocation(support, "field"), 2);
        glUniform1i(glGetUniformLocation(support, "camera"), 3);
        glUseProgram(front);
        glUniform1i(glGetUniformLocation(front, "object"), 5);
        glUniform1i(glGetUniformLocation(front, "paths"), 3);
        glUniform1i(glGetUniformLocation(front, "detail"), 4);
        glUniform2f(glGetUniformLocation(front, "pixel"), dx, dy);
        glUseProgram(object);
        glUniform1i(glGetUniformLocation(object, "picks"), 2);
        glUniform1i(glGetUniformLocation(object, "paths"), 3);
        glUniform1i(glGetUniformLocation(object, "camera"), 4);
        glUniform1i(glGetUniformLocation(object, "pose"), 5);
        glUseProgram(survey);
        glUniform1i(glGetUniformLocation(survey, "paths"), 2);
        glUseProgram(smooth);
        glUniform1i(glGetUniformLocation(smooth, "camera"), 2);
        glUseProgram(expose);
        glUniform1i(glGetUniformLocation(expose, "paths"), 2);
        glUniform1i(glGetUniformLocation(expose, "pan"), 3);
        glUniform1i(glGetUniformLocation(expose, "before"), 4);
        glUniform1i(glGetUniformLocation(expose, "prior"), 5);
        glUseProgram(gather);
        glUniform1i(glGetUniformLocation(gather, "paths"), 2);
        glUniform1i(glGetUniformLocation(gather, "evidence"), 3);
        glUniform1i(glGetUniformLocation(gather, "camera"), 5);
        glUseProgram(segment);
        glUniform1i(glGetUniformLocation(segment, "evidence"), 3);
        glUniform1i(glGetUniformLocation(segment, "region"), 4);
        glUniform1i(glGetUniformLocation(segment, "camera"), 5);
        glUseProgram(blend);
        glUniform1i(glGetUniformLocation(blend, "front"), 3);
        glUniform1i(glGetUniformLocation(blend, "field"), 2);
        glUniform1i(glGetUniformLocation(blend, "matte"), 4);
        glUniform1i(glGetUniformLocation(blend, "region"), 5);
        glUniform1i(glGetUniformLocation(blend, "camera"), 6);
        phase_at = glGetUniformLocation(blend, "phase");
    }
    blit = program(vert, read_src(assets, "blit.frag"));
    query.reset(new Query(assets, vert, Timing::long_gap(fps), map_w, map_h));
    glUseProgram(blit);
    glUniform1i(glGetUniformLocation(blit, "source"), 0);
    xform = glGetUniformLocation(copy, "xform");
    blend_at = glGetUniformLocation(show, "phase");
    glUseProgram(copy);
    glUniform1i(glGetUniformLocation(copy, "source"), 0);
    glUseProgram(pack);
    glUniform1i(glGetUniformLocation(pack, "source"), 0);
    glUniform2f(glGetUniformLocation(pack, "pixel"), dx, dy);
    glUseProgram(reduce);
    glUniform1i(glGetUniformLocation(reduce, "source"), 0);
    glUniform2f(glGetUniformLocation(reduce, "delta"), 1.f / patch_w, 1.f / patch_h);
    for (GLuint prog : {camera[0], camera[1], plane, search, flow, refine, edge}) {
        glUseProgram(prog);
        glUniform1i(glGetUniformLocation(prog, "older"), 0);
        glUniform1i(glGetUniformLocation(prog, "newer"), 1);
        glUniform2f(glGetUniformLocation(prog, "pixel"), dx, dy);
    }
    auto bind_map = [&](GLuint prog) {
        glUseProgram(prog);
        const char* inputs[] = {"older", "newer", "flow", "front", "mixture", "region", "camera", "pose"};
        for (int i = 0; i < 8; ++i) glUniform1i(glGetUniformLocation(prog, inputs[i]), i);
        glUniform2f(glGetUniformLocation(prog, "pixel"), dx, dy);
        glUniform2f(glGetUniformLocation(prog, "texel"), 1.f / w, 1.f / h);
        glUniform2f(glGetUniformLocation(prog, "grid"), patch_w, patch_h);
    };
    bind_map(show);
    guide_on = glGetUniformLocation(show, "guide_out");
    use_mask = glGetUniformLocation(show, "has_mask");
    glUseProgram(edge);
    glUniform1i(glGetUniformLocation(edge, "field"), 2);
    glUniform1i(glGetUniformLocation(edge, sides ? "paths" : "pan"), 3);
    glUniform2f(glGetUniformLocation(edge, "grid"), fine_w, fine_h);
    glUseProgram(refine);
    glUniform1i(glGetUniformLocation(refine, "field"), 2);
    glUniform1i(glGetUniformLocation(refine, "pan"), 5);
    glUniform2f(glGetUniformLocation(refine, "grid"), tiles_x, tiles_y);
    glUseProgram(plane);
    glUniform1i(glGetUniformLocation(plane, "sites"), 7);
    glUniform1i(glGetUniformLocation(plane, "pose"), 6);
    glUniform1i(glGetUniformLocation(plane, "tracks"), 4);
    glUniform1i(glGetUniformLocation(plane, "pan"), 5);
    glUniform1i(glGetUniformLocation(plane, "colorA"), 2);
    glUniform1i(glGetUniformLocation(plane, "colorB"), 3);
    for (int i = 0; i < (Timing::long_gap(fps) ? 3 : 2); ++i) {
        glUseProgram(camera[i]);
        if (i == 2) {
            glUniform1i(glGetUniformLocation(camera[i], "older"), 0);
            glUniform1i(glGetUniformLocation(camera[i], "newer"), 1);
            glUniform1i(glGetUniformLocation(camera[i], "tracks"), 3);
            glUniform2f(glGetUniformLocation(camera[i], "pixel"), dx, dy);
        }
        scan[i] = glGetUniformLocation(camera[i], "scan");
        glUniform1i(glGetUniformLocation(camera[i], "prior"), 2);
    }
    glUseProgram(minimum);
    min_side = glGetUniformLocation(minimum, "side");
    glUniform1i(glGetUniformLocation(minimum, "source"), 0);
    auto bind_row = [&](GLuint pass) {
        glUseProgram(pass);
        glUniform1i(glGetUniformLocation(pass, "newer"), 1);
        glUniform1i(glGetUniformLocation(pass, "colorA"), 2);
        glUniform1i(glGetUniformLocation(pass, "colorB"), 3);
        glUniform1i(glGetUniformLocation(pass, "history"), 4);
        glUniform1i(glGetUniformLocation(pass, "pan"), 5);
        glUniform2f(glGetUniformLocation(pass, "pixel"), dx, dy);
        glUniform2f(glGetUniformLocation(pass, "cell"), 1.f / wide_w, 1.f / wide_h);
    };
    bind_row(search);
    glUseProgram(wide);
    glUniform1i(glGetUniformLocation(wide, "rows"), 0);
    glUniform1i(glGetUniformLocation(wide, "colorA"), 2);
    glUniform1i(glGetUniformLocation(wide, "colorB"), 3);
    glUniform2f(glGetUniformLocation(wide, "pixel"), dx, dy);
    glUniform1f(glGetUniformLocation(wide, "lane"), 1.f / (row_count * wide_w));
    glUseProgram(flow);
    glUniform1i(glGetUniformLocation(flow, "colorA"), 2);
    glUniform1i(glGetUniformLocation(flow, "colorB"), 3);
    glUniform1i(glGetUniformLocation(flow, "coarse"), 4);
    glUniform1i(glGetUniformLocation(flow, "pan"), 5);
    glUniform2f(glGetUniformLocation(flow, "cell"), 1.f / wide_w, 1.f / wide_h);
    glGenTextures(external + 1, tex);
    glGenFramebuffers(external, fbo);
    for (int i = 0; i < external; ++i) {
        bind_tex(GL_TEXTURE_2D, tex[i]);
        int tw = i < patch0 ? w : patch_w, th = i < patch0 ? h : patch_h;
        if (i >= small0) { tw = small_w; th = small_h; }
        if (i == rows || i == wide_map) {
            tw = i == rows ? row_count * wide_w : wide_w;
            th = wide_h;
            // These are candidate vectors. Averaging adjacent candidates can erase a correct match.
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        }
        if (i == field) { tw = tiles_x; th = tiles_y; }
        if (i == dense) { tw = fine_w; th = fine_h; }
        if (i == edge_map) { tw = patch_w; th = patch_h; }
        if (i == surface) { tw = (map_w + 55) / 56; th = (map_h + 55) / 56; }
        if (i == seeds || i == paths || i == detail) {
            if (!sides) continue;
            tw = i == seeds ? seed_w : (i == paths ? side_w : patch_w);
            th = i == seeds ? seed_h : (i == paths ? side_h : patch_h);
        }
        if (i >= scene && i <= mixture) {
            if (!expose) continue;
            if (i <= last_pan) { tw = (map_w + 47) / 48; th = (map_h + 47) / 48; }
            else if (i == evidence) { tw = side_w; th = side_h; }
            else if (i <= last_reg) { tw = fine_w; th = fine_h; }
            else { tw = matte_w; th = matte_h; }
        }
        if (i >= sites && i <= arc_map) {
            if (!project) continue;
            tw = i <= view ? 12 : (i == coeff ? 4 : 48);
            th = i <= view ? 6 : (i == coeff ? 1 : 32);
            if (i == arc_map) tw *= 2;
            if (i <= coeff) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            }
        }
        if (i >= costs) {
            tw = th = i == costs ? 73 : (i == groups ? 9 : 1);
            if (i == thumb0 || i == thumb1) { tw = 64; th = 32; }
            if (i >= trackrow && Timing::long_gap(fps)) { tw = i == trackrow ? 132 : 12; th = 6; }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        }
        if (i == guide) {
            if (!resolve) continue;
            tw = guide_w; th = guide_h;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, slow ? GL_NEAREST : GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, slow ? GL_NEAREST : GL_LINEAR);
        }
        if (i == anchor && front) {
            tw = small_w; th = small_h;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        if (i == wide_map && !slow && candidates) glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, tw, th);
        else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Incomplete GPU frame buffer");
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[wide_map]);
    glClearColor(128.f / 255.f, 128.f / 255.f, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[pan_map]);
    glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glClearColor(0, 0, 0, 1);
    if (glGetError() != GL_NO_ERROR) throw std::runtime_error("GPU setup failed");
    if (slow && native_map && major >= 3 && ext && std::strstr(ext, "GL_OES_standard_derivatives") &&
            !(w % 2 || h % 2)) {
        pins.reset(new Pins);
        try {
            pins->open(assets, vert, guide_vs, display, pair_map, w, h);
            bind_out(pins->pass, false);
            if (pins->pan) bind_out(pins->pan, true);
            if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot bind edge mask");
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Edge mask unavailable: %s\n", e.what());
            pins.reset();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    if (!slow && native_map && major >= 3) {
        zero_flow.reset(new ZeroFlow);
        try {
            zero_flow->open(assets, vert, shade, patch_w, patch_h);
            bind_map(zero_flow->shade);
            glUniform1i(glGetUniformLocation(zero_flow->shade, "zero_map"), 3);
            glUniform2f(glGetUniformLocation(zero_flow->shade, "guide_px"), 1.f / guide_w, 1.f / guide_h);
            glUniform1i(glGetUniformLocation(zero_flow->shade, "guide_out"), 1);
            glUniform1f(glGetUniformLocation(zero_flow->shade, "phase"), 0.5f);
            if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot bind zero-motion guide");
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Zero-motion guide unavailable: %s\n", e.what());
            zero_flow.reset();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glActiveTexture(GL_TEXTURE0);
    }
    auto bind_pin = [&](Strokes::Pass& pass, const std::string& code) {
        pass.open(assets, code);
        bind_out(pass.save, false);
        bind_out(pass.load, false);
        glUniform1i(glGetUniformLocation(pass.load, "marks"), 5);
        if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Cannot bind stroke programs");
    };
    if (!slow && native_map && (major > 3 || (major == 3 && minor >= 1)) &&
            ext && std::strstr(ext, "GL_OES_standard_derivatives")) {
        GLint images = 0;
        glGetIntegerv(GL_MAX_FRAGMENT_IMAGE_UNIFORMS, &images);
        if (images > 0) {
            strokes.reset(new Strokes);
            try {
                bind_pin(strokes->moving, display);
            } catch (const std::runtime_error& e) {
                std::fprintf(stderr, "Stroke cache unavailable: %s\n", e.what());
                strokes.reset();
            }
        }
    }
    if ((pair_map && major >= 3) || strokes) {
        scene_test.reset(new Scene);
        try {
            scene_test->open(assets, vert);
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Scene query unavailable: %s\n", e.what());
            scene_test.reset();
        }
    }
    if (scene_test && strokes) {
        strokes->still.reset(new Strokes::Pass);
        try {
            bind_pin(*strokes->still, "#define STILL_MAP\n" + display);
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Stationary blend cache unavailable: %s\n", e.what());
            strokes->still.reset();
        }
    }
    if (scene_test && pair_map) {
        flat.reset(new Flat);
        try {
            glGenSamplers(1, &flat->sampler);
            glSamplerParameteri(flat->sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glSamplerParameteri(flat->sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glSamplerParameteri(flat->sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glSamplerParameteri(flat->sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            const std::string packed = "#define PACK_GUIDE\n";
            flat->shade = program(guide_vs, packed + shade);
            bind_map(flat->shade);
            auto open_out = [&](const std::string& defs) {
                GLuint prog = program(guide_vs, defs + packed + display);
                bind_out(prog, false);
                glUniform1i(glGetUniformLocation(prog, "footprint"), 9);
                return prog;
            };
            flat->pass = open_out("");
            if (pins) flat->cached = open_out("#define EDGE_MASK\n");
            glActiveTexture(GL_TEXTURE9);
            glBindTexture(GL_TEXTURE_2D, tex[guide]);
            glBindSampler(9, flat->sampler);
            glActiveTexture(GL_TEXTURE0);
            if (glGetError() != GL_NO_ERROR || !flat->sampler)
                throw std::runtime_error("Cannot bind filtered guide");
        } catch (const std::runtime_error& e) {
            std::fprintf(stderr, "Filtered guide unavailable: %s\n", e.what());
            flat.reset();
        }
    }
    try {
        hinted = program(vert, "#define USE_HINT\n" + motion_src("search.frag"));
        bind_row(hinted);
        hint_at = glGetUniformLocation(hinted, "offsets[0]");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Motion hints unavailable: %s\n", e.what());
    }
    if (pair_map) glDeleteShader(guide_vs);
    glDeleteShader(vert);
    if (ASurfaceTexture_attachToGLContext(source, tex[external]) != 0)
        throw std::runtime_error("Could not attach the game texture");
    bind_tex(GL_TEXTURE_EXTERNAL_OES, tex[external]);
    set_npu(assets, npu);
}

void Gpu::set_npu(AAssetManager* assets, bool enabled) {
    if (npu_on == enabled) return;
    npu_on = enabled;
    if (!enabled) hints.reset();
    else if (hint_at >= 0) {
        try { hints.reset(new Hints(assets)); }
        catch (const std::exception& e) { std::fprintf(stderr, "Motion hints unavailable: %s\n", e.what()); }
    }
}

NpuUse Gpu::npu_use() const {
    if (hints) return hints->usage();
    return {npu_on ? NpuState::missing : NpuState::off, 0};
}

Gpu::~Gpu() {
    if (hinted) glDeleteProgram(hinted);
    for (GLuint pass : {match, sides, support, object, front, corners, view_row, view_vec, rank, fit, project, curve, resolve, pan_show,
                        survey, smooth, expose, gather, segment, blend})
        if (pass) glDeleteProgram(pass);
    if (camera[2]) glDeleteProgram(camera[2]);
    ASurfaceTexture_detachFromGLContext(source); // Detach deletes the external texture.
    glDeleteFramebuffers(external, fbo);
    glDeleteTextures(external, tex);
    for (GLuint prog : {copy, pack, reduce, camera[0], camera[1], plane, minimum, search, wide, flow, refine, edge, show, blit}) glDeleteProgram(prog);
}

void Gpu::reset() {
    if (hints) hints->reset();
    if (strokes) strokes->first = -1;
    if (flat) flat->select(*this, false);
    if (scene_test) {
        scene_test->pending = scene_test->quiet = false;
        scene_test->next = 0;
    }
    // Timing starts a new sequence of slot IDs after a source-rate change.
    std::fill_n(query->serial, Query::count, int64_t(-1));
    query->pending = 0;
    query->first = query->last = -1;
    std::fill_n(serial, Timing::slots, uint64_t(0));
    history = pending = {};
    has_mask = new_mask = grid_pan = mid_ok = false;
    prepared = {-1, -1, 0.f};
    stage = empty;
    glClearColor(128.f / 255.f, 128.f / 255.f, 0, 1);
    for (int i : {wide_map, pan_map}) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glClearColor(0, 0, 0, 1);
}

int64_t Gpu::latch() {
    glActiveTexture(GL_TEXTURE0);
    if (ASurfaceTexture_updateTexImage(source) != 0) throw std::runtime_error("Game surface was lost");
    stamp = ASurfaceTexture_getTimestamp(source);
    return stamp;
}

void Gpu::copy_to(int slot, bool blend) {
    if (strokes && (slot == strokes->first || slot == strokes->last)) strokes->first = -1;
    if (expose || strokes) serial[slot] = ++sequence;
    if (expose) stamps[slot] = stamp;
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[slot]);
    glViewport(0, 0, width, height);
    glUseProgram(copy);
    GLfloat matrix[16];
    ASurfaceTexture_getTransformMatrix(source, matrix);
    glUniformMatrix4fv(xform, 1, GL_FALSE, matrix);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex[external]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo[patch0 + slot]);
    glViewport(0, 0, patch_w, patch_h);
    glUseProgram(pack);
    glBindTexture(GL_TEXTURE_2D, tex[slot]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo[small0 + slot]);
    glViewport(0, 0, small_w, small_h);
    glUseProgram(reduce);
    glBindTexture(GL_TEXTURE_2D, tex[patch0 + slot]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (hints) hints->copy(slot, tex[small0 + slot], blit, blend);
}

void Gpu::bind_pair(int older, int newer, GLenum unit) const {
    glActiveTexture(unit);
    glBindTexture(GL_TEXTURE_2D, tex[older]);
    glActiveTexture(unit + 1);
    glBindTexture(GL_TEXTURE_2D, tex[newer]);
}

void Gpu::track(int64_t frame) {
    const int slot = int(frame % Timing::slots);
    bind_pair(small0 + int((frame - 1) % Timing::slots), small0 + slot);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[trackrow]);
    glViewport(0, 0, 132, 6);
    glUseProgram(query->tracks[0]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[track0 + slot]);
    glViewport(0, 0, 12, 6);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[trackrow]);
    glUseProgram(query->tracks[1]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Gpu::stride(int64_t frame, bool grid) {
    const int slot = int(frame % Timing::slots);
    const int dst = thumb0 + int(frame % 2), back = thumb0 + int((frame + 1) % 2);
    if (frame != query->last + 1 || grid != query->grid) query->first = frame;
    query->last = frame;
    query->grid = grid;
    if (!grid) track(frame);
    const int w = grid ? 24 : 64, h = grid ? 12 : 32;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[dst]);
    glViewport(0, 0, w, h);
    glUseProgram(query->thumb[grid]);
    bind_pair(small0 + slot, back);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    const int full = Timing::slots + slot, half = 3 * Timing::slots + slot;
    if (frame < query->first + 3 || query->serial[full] >= 0 || (!grid && query->serial[half] >= 0)) return;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex[dst]);
    if (!grid) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[groups]);
        glViewport(0, 0, 4, 3);
        bind_pair(track0 + int((frame - 2) % Timing::slots), track0 + int((frame - 1) % Timing::slots), GL_TEXTURE2);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[track0 + slot]);
        glUseProgram(query->travel);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[groups]);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[rough]);
    glViewport(0, 0, 1, 1);
    glUseProgram(grid ? query->stride : query->vote);
    if (!grid) {
        glUniform1f(query->strong, 0.f);
        query->submit(half, frame - 1, 1);
        glUniform1f(query->strong, 1.f);
    }
    query->submit(full, frame - 1, grid ? 0 : 2);
}

void Gpu::probe(int64_t frame, bool near, bool grid, bool wide, bool slow) {
    grid_pan = grid && frame >= 3;
    if (frame < 3 || !query->prog) return;
    if (grid || slow) stride(frame, grid && !slow);
    const int slot = int(frame % Timing::slots), cell = 2 * Timing::slots + slot;
    const bool local = query->serial[cell] < 0;
    const bool broad = wide && query->serial[slot] < 0;
    if (!local && !broad) return;
    bind_pair(small0 + int((frame - 3) % Timing::slots), small0 + int((frame - 2) % Timing::slots));
    bind_pair(small0 + int((frame - 1) % Timing::slots), small0 + slot, GL_TEXTURE2);
    // Both attachments are scratch space between coarse searches.
    if (local) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[groups]);
        glViewport(0, 0, 4, 9);
        glUseProgram(query->bands);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[rough]);
    glViewport(0, 0, 1, 1);
    if (local) {
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[groups]);
        glUseProgram(query->pause);
        query->submit(cell, frame - 1);
    }
    if (!broad) return;
    glUseProgram(query->prog);
    if (near != query->tracking) {
        // Only a predicted repeat can use the lower spatial agreement threshold.
        glUniform2f(query->gate, near ? 0.60f : 0.25f, near ? 0.60f : 0.70f);
        query->tracking = near;
    }
    query->submit(slot, frame);
}

int64_t Gpu::poll(int64_t* jump, int64_t* pause, int* extra) {
    if (jump) *jump = -1;
    if (pause) *pause = -1;
    if (extra) *extra = 0;
    if (!query->pending) return -1;
    int64_t held = -1;
    for (int i = 0; i < Query::count; ++i) {
        if (query->serial[i] < 0) continue;
        GLuint ready = 0, result = 0;
        query->get(query->ids[i], GL_QUERY_RESULT_AVAILABLE_EXT, &ready);
        if (!ready) continue;
        query->get(query->ids[i], GL_QUERY_RESULT_EXT, &result);
        if (result && i < Timing::slots) held = std::max(held, query->serial[i]);
        if (result && (i / Timing::slots == 1 || i / Timing::slots == 3) && jump && query->serial[i] > *jump) {
            *jump = query->serial[i];
            if (extra) *extra = query->extras[i];
        }
        if (result && i / Timing::slots == 2 && pause) *pause = std::max(*pause, query->serial[i]);
        query->serial[i] = -1;
        --query->pending;
    }
    return held;
}

void Gpu::min_pass(int input, int output, int side, int out) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[output]);
    glViewport(0, 0, out, out);
    glUseProgram(minimum);
    glUniform1f(min_side, side);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex[input]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Gpu::motion(int older, int newer) {
    coarse(older, newer);
    fine(older, newer);
}

void Gpu::coarse(int older, int newer) {
    pan_pass(older, newer);
    regional(older, newer);
}

void Gpu::view_map(int older, int newer) {
    // The visual match spans the displayed pair, which may bridge a repeated capture.
    bind_pair(small0 + older, small0 + newer);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[sites]);
    glViewport(0, 0, 12, 6);
    glUseProgram(corners);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, tex[sites]);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[trackrow]);
    glViewport(0, 0, 132, 6);
    glUseProgram(view_row);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[view]);
    glViewport(0, 0, 12, 6);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[trackrow]);
    glUseProgram(view_vec);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Gpu::pan_pass(int older, int newer) {
    const bool tracked = project != 0;
    if (tracked) view_map(older, newer);
    const int method = tracked ? 2 : int(grid_pan);
    const int side = tracked ? 9 : 73;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[tracked ? groups : costs]);
    glViewport(0, 0, side, side);
    glUseProgram(camera[method]);
    glUniform2f(scan[method], 2.f, 36.f);
    bind_pair(older, newer);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[pan_map]);
    if (tracked) {
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, tex[view]);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (!tracked) min_pass(costs, groups, 73, 9);
    min_pass(groups, rough, 9, 1);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[groups]);
    glViewport(0, 0, 9, 9);
    const int detail = int(tracked || grid_pan);
    glUseProgram(camera[detail]);
    glUniform2f(scan[detail], 0.5f, 4.f);
    bind_pair(older, newer);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[rough]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    min_pass(groups, pan_map, 9, 1);
    if (!tracked) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[groups]);
    glViewport(0, 0, 9, 9);
    glUseProgram(rank);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    min_pass(groups, rough, 9, 1);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[coeff]);
    glViewport(0, 0, 4, 1);
    glUseProgram(fit);
    glBindTexture(GL_TEXTURE_2D, tex[rough]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[pose]);
    glViewport(0, 0, 48, 32);
    glUseProgram(project);
    glBindTexture(GL_TEXTURE_2D, tex[coeff]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Gpu::regional(int older, int newer) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[surface]);
    glViewport(0, 0, (map_w + 55) / 56, (map_h + 55) / 56);
    glUseProgram(plane);
    if (project) {
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[view]);
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, tex[pose]);
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, tex[sites]);
    }
    bind_pair(patch0 + older, patch0 + newer);
    bind_pair(older, newer, GL_TEXTURE2);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, tex[pan_map]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[rows]);
    glViewport(0, 0, row_count * wide_w, wide_h);
    if (!hints || !hints->use(older, newer, hinted, hint_at)) glUseProgram(search);
    bind_pair(small0 + older, small0 + newer);
    bind_pair(older, newer, GL_TEXTURE2);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, tex[wide_map]);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, tex[surface]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex[rows]);
    if (candidates && !match) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        candidates->run(tex[wide_map]);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[wide_map]);
        glViewport(0, 0, wide_w, wide_h);
        glUseProgram(wide);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    if (match) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[seeds]);
        glViewport(0, 0, seed_w, seed_h);
        glUseProgram(match);
        bind_pair(patch0 + older, patch0 + newer);
        bind_pair(surface, wide_map, GL_TEXTURE2);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

void Gpu::fine(int older, int newer) {
    vectors(older, newer);
    if (expose) exposure(older, newer);
    edges();
}

void Gpu::vectors(int older, int newer) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[field]);
    glViewport(0, 0, tiles_x, tiles_y);
    glUseProgram(flow);
    bind_pair(patch0 + older, patch0 + newer);
    bind_pair(older, newer, GL_TEXTURE2);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, tex[wide_map]);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, tex[surface]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo[dense]);
    glViewport(0, 0, fine_w, fine_h);
    bind_pair(older, newer);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[field]);
    if (fine_pick) {
        fine_pick->run(fine_pick->picks);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, fine_pick->picks);
    }
    glUseProgram(refine);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (sides) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[paths]);
        glViewport(0, 0, side_w, side_h);
        glUseProgram(sides);
        bind_pair(seeds, dense, GL_TEXTURE2);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[surface]);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

        glBindFramebuffer(GL_FRAMEBUFFER, fbo[detail]);
        glViewport(0, 0, patch_w, patch_h);
        glUseProgram(support);
        bind_pair(paths, surface, GL_TEXTURE2);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}

void Gpu::exposure(int older, int newer) {
    // The regional search has finished reading surface by this stage.
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[surface]);
    glViewport(0, 0, (map_w + 55) / 56, (map_h + 55) / 56);
    glUseProgram(survey);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[paths]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[scene]);
    glViewport(0, 0, (map_w + 47) / 48, (map_h + 47) / 48);
    glUseProgram(smooth);
    glBindTexture(GL_TEXTURE_2D, tex[surface]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    pending.older = older;
    pending.first = serial[older];
    pending.last = serial[newer];
    // A slot can be recycled while an older pair is still on screen.
    // Only a contiguous pair with its original observations may supply visibility.
    int prev = history.older;
    const int64_t gap = stamps[newer] - stamps[older], past = stamps[older] - stamps[prev];
    new_mask = history.first && history.last == pending.first && serial[prev] == history.first &&
               gap > 0 && past > 0 && gap < 100000000 && past < 100000000;
    if (!new_mask) return;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[evidence]);
    glViewport(0, 0, side_w, side_h);
    glUseProgram(expose);
    bind_pair(older, newer);
    bind_pair(paths, scene, GL_TEXTURE2);
    bind_pair(prev, last_pan, GL_TEXTURE4);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[region]);
    glViewport(0, 0, fine_w, fine_h);
    glUseProgram(gather);
    bind_pair(paths, evidence, GL_TEXTURE2);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, tex[scene]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[matte]);
    glViewport(0, 0, matte_w, matte_h);
    glUseProgram(segment);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, tex[region]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void Gpu::edges() {
    // Publishing a new edge field invalidates the midpoint derived from the preceding pair.
    mid_ok = false;
    if (strokes) strokes->first = -1;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[edge_map]);
    glViewport(0, 0, patch_w, patch_h);
    glUseProgram(edge);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tex[dense]);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, tex[sides ? paths : pan_map]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (front) {
        // The directional search has consumed its seeds. Reuse the attachment before committing the pair.
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[seeds]);
        glViewport(0, 0, seed_w, seed_h);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[pan_map]);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, tex[pose]);
        if (candidates) {
            candidates->run(candidates->picks);
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, candidates->picks);
        }
        glUseProgram(object);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[anchor]);
        glViewport(0, 0, small_w, small_h);
        glUseProgram(front);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, tex[detail]);
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, tex[seeds]);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        std::swap(tex[last_pose], tex[pose]);
        std::swap(fbo[last_pose], fbo[pose]);
        std::swap(tex[last_pan], tex[scene]);
        std::swap(fbo[last_pan], fbo[scene]);
        if (new_mask) {
            std::swap(tex[last_reg], tex[region]);
            std::swap(fbo[last_reg], fbo[region]);
            std::swap(tex[last_mat], tex[matte]);
            std::swap(fbo[last_mat], fbo[matte]);
        }
        history = pending;
        has_mask = new_mask;
    }
}

void Gpu::prepare(const Sample& pair, bool split) {
    const int a = int(pair.older % Timing::slots), b = int(pair.newer % Timing::slots);
    if (!prepared.same_pair(pair)) {
        prepared = pair;
        if (split) {
            pan_pass(a, b);
            stage = pan_done;
        } else {
            coarse(a, b);
            stage = map_done;
        }
    } else if (split && stage == pan_done) {
        regional(a, b);
        stage = map_done;
    } else if (stage == map_done && (split || !front)) {
        // The displayed pair owns edge_map and anchor until finish().
        vectors(a, b);
        stage = vec_done;
    } else if (split && stage == vec_done && expose) {
        exposure(a, b);
        stage = layer_ok;
    } else return;
    glFlush();
}

bool Gpu::finish(const Sample& pair) {
    const int a = int(pair.older % Timing::slots), b = int(pair.newer % Timing::slots);
    const bool ready = prepared.same_pair(pair);
    if (!ready) motion(a, b);
    else {
        if (stage == pan_done) regional(a, b);
        if (stage == vec_done || stage == layer_ok) {
            if (stage == vec_done && expose) exposure(a, b);
            bind_pair(a, b);
            edges();
        } else fine(a, b);
    }
    prepared.newer = -1;
    stage = empty;
    return ready;
}

void Gpu::draw(int older, int newer, float phase, int out_w, int out_h, bool reuse) {
    const bool real = older == newer || phase <= 0.f || phase >= 1.f;
    float scale = std::min(float(out_w) / width, float(out_h) / height);
    int w = std::lround(width * scale), h = std::lround(height * scale);
    const bool guided = resolve && !real && (w > 1.2f * map_w || h > 1.2f * map_h);
    auto screen = [&]() {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        // The opaque output quad covers the viewport. Only letterbox bars need clearing.
        if (w != out_w || h != out_h) glClear(GL_COLOR_BUFFER_BIT);
        glViewport((out_w - w) / 2, (out_h - h) / 2, w, h);
    };
    if (real) {
        screen();
        glUseProgram(blit);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex[phase <= 0.f ? older : newer]);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        return;
    }
    // Switch encodings only before this pair writes its first guide.
    if (flat && guided && !mid_ok) {
        scene_test->observe(*this, older, newer, 4);
        flat->select(*this, scene_test->quiet);
    }
    Strokes* marks = reuse && out_w == width && out_h == height ? strokes.get() : nullptr;
    // A pair keeps the same mark encoding from its first cached draw until either input changes.
    if (guided && marks && marks->still && (marks->first != older || marks->last != newer))
        scene_test->observe(*this, older, newer, 3);
    auto compose = [&](float at, int pass) {
        if (curve) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[arc_map]);
            glViewport(0, 0, 96, 32);
            glUseProgram(curve);
            glUniform1f(arc_at, at);
            glActiveTexture(GL_TEXTURE7);
            glBindTexture(GL_TEXTURE_2D, tex[last_pose]);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        bind_pair(older, newer);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, tex[edge_map]);
        // At the 1280 px cap, the mask pays for itself on quiet pairs. Reuse the stroke cache's scene check.
        if (zero_flow && guided && at == 0.5f &&
            (std::max(width, height) > 1280 || (marks && scene_test && scene_test->quiet))) {
            zero_flow->draw(*this);
            return;
        }
        if (front) {
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D, tex[anchor]);
            glActiveTexture(GL_TEXTURE6);
            glBindTexture(GL_TEXTURE_2D, tex[last_pan]);
            glActiveTexture(GL_TEXTURE7);
            glBindTexture(GL_TEXTURE_2D, tex[arc_map]);
        }
        if (has_mask) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[mixture]);
            glViewport(0, 0, matte_w, matte_h);
            glUseProgram(blend);
            glUniform1f(phase_at, at);
            glUniform1i(mix_pass, pass);
            bind_pair(last_mat, last_reg, GL_TEXTURE4);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        if (guided) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo[guide]);
            glViewport(0, 0, guide_w, guide_h);
        } else screen();
        glUseProgram(show);
        glUniform1f(blend_at, at);
        if (front) {
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, tex[mixture]);
        }
        glUniform1i(use_mask, has_mask ? 1 : 0);
        glUniform1i(guide_on, guided ? 1 : 0);
        glUniform1i(view_at, pass);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    };
    if (!guided) {
        compose(phase, 0);
        return;
    }
    // A pan keeps its midpoint guide. For independent motion, write visibility at the actual output phase.
    const bool first_mid = !mid_ok && view_at >= 0 && phase == 0.5f;
    if (!mid_ok && (!front || view_at >= 0)) {
        compose(0.5f, first_mid ? 0 : 1);
        mid_ok = true;
    }
    if (front && !first_mid) compose(phase, view_at >= 0 ? 2 : 0);
    else bind_pair(older, newer);
    // The packed quad and the display derivative quad must cover the same four source pixels.
    const bool cached = pins && reuse && out_w == width && out_h == height;
    if (cached) {
        if (pins->first != serial[older] || pins->last != serial[newer]) {
            glBindFramebuffer(GL_FRAMEBUFFER, pins->target);
            glViewport(0, 0, width / 2, height / 2);
            glUseProgram(pins->build);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            pins->first = serial[older];
            pins->last = serial[newer];
        }
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, pins->grid);
    }
    screen();
    if (marks && !marks->storage(out_w, out_h)) {
        strokes.reset();
        marks = nullptr;
    }
    if (marks) marks->select(older, newer, phase, scene_test && scene_test->quiet);
    else {
        glUseProgram(cached ? pins->pass : resolve);
        glUniform1f(cached ? pins->phase : fine_at, phase);
    }
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, tex[guide]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (pan_show) {
        glUseProgram(cached ? pins->pan : pan_show);
        glUniform1f(cached ? pins->pan_at : pan_at, phase);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
}
