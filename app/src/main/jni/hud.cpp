#include "hud.h"
#include "gpu.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>

Hud::Hud(AAssetManager* assets, int meter_fd)
        : meter(meter_fd), prog(load_gl(assets, "hud.vert", "hud.frag")) {
    // 16 columns of 24 x 32 coverage masks, then advances for ASCII 32..126 and the degree sign.
    std::unique_ptr<AAsset, decltype(&AAsset_close)> file(
            AAssetManager_open(assets, "hud.font", AASSET_MODE_BUFFER), AAsset_close);
    const auto* font = file ? static_cast<const unsigned char*>(AAsset_getBuffer(file.get())) : nullptr;
    if (!font || AAsset_getLength(file.get()) != bytes) throw std::runtime_error("Invalid HUD font atlas");
    std::copy_n(font + atlas_w * atlas_h, glyphs, advance.begin());
    std::vector<unsigned char> mask(2 * atlas_w * atlas_h);
    for (int y = 1; y < atlas_h - 1; ++y) {
        for (int x = 1; x < atlas_w - 1; ++x) {
            int at = y * atlas_w + x;
            unsigned char rim = 0;
            for (int r = -1; r <= 1; ++r)
                for (int c = -1; c <= 1; ++c) rim = std::max(rim, font[at + r * atlas_w + c]);
            mask[2 * at] = font[at];
            mask[2 * at + 1] = rim;
        }
    }
    mask[2 * (atlas_w + 1)] = mask[2 * (atlas_w + 1) + 1] = 255;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, atlas_w, atlas_h, 0, GL_LUMINANCE_ALPHA,
            GL_UNSIGNED_BYTE, mask.data());
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "atlas"), 0);
    glUniform2f(glGetUniformLocation(prog, "units"), 2.0f / width, -2.0f / height);
    mesh.reserve(2400);
}

Hud::~Hud() {
    glDeleteTextures(1, &tex);
    glDeleteProgram(prog);
}

void Hud::stamp(int64_t now) {
    if (now <= last) return;
    if (last) {
        times[next] = float(now - last) / 1e6f;
        next = (next + 1) % samples;
        if (count < samples) ++count;
    }
    last = now;
}

float Hud::average(int64_t now) const {
    const float span = 500.0f;
    if (!count || now - last > 500000000) return NAN;
    float sum = 0.0f;
    int used = 0;
    while (used < count && sum < span) {
        float ms = times[(next + samples - 1 - used) % samples];
        if (ms > span) break;
        sum += ms;
        ++used;
    }
    return used ? sum / used : NAN;
}

void Hud::rect(float x, float y, float w, float h, Color c, float u, float v, float du, float dv) {
    Vertex a{x, y, u, v, c}, b{x + w, y, u + du, v, c};
    Vertex d{x, y + h, u, v + dv, c}, e{x + w, y + h, u + du, v + dv, c};
    mesh.insert(mesh.end(), {a, b, d, d, b, e});
}

void Hud::text(float x, float y, const char* str, float size, Color c) {
    for (const unsigned char* s = reinterpret_cast<const unsigned char*>(str); *s; ++s) {
        int i = *s - 32;
        if (i < 0 || i >= glyphs) continue;
        if (i) rect(x, y, 24 * size, 32 * size, c, float(i % 16) / 16, float(i / 16) / 6, 1.0f / 16, 1.0f / 6);
        x += advance[i] * size;
    }
}

float Hud::extent(const char* str, float size) const {
    float span = 0.0f;
    for (const char* s = str; *s; ++s) span += advance[*s - 32] * size;
    return span;
}

void Hud::build(int fps, int input, NpuUse npu, int64_t now) {
    const Color green{64, 153, 109, 255}, blue{63, 155, 195, 255}, amber{245, 161, 78, 255};
    const Color pink{199, 152, 165, 255}, white{244, 244, 244, 255};
    const float u = 1.5f / atlas_w, v = 1.5f / atlas_h;
    mesh.clear();
    rect(0, 0, width, height, {14, 12, 15, 217}, u, v, 0, 0);

    Reading r = meter.read();
    auto label = [&](int row, const char* name, Color c) { text(4, row * 18 - 1, name, 0.82f, c); };
    auto value = [&](float x, int row, double n, const char* unit, Color c, int digits = 0) {
        char buf[32] = "--";
        if (std::isfinite(n)) std::snprintf(buf, sizeof(buf), "%.*f", digits, n);
        float y = row * 18 - 1;
        text(x - 3 - extent(buf, 0.82f), y, buf, 0.82f, c);
        text(x, y + 1, unit, 0.49f, c);
    };

    label(0, "GPU", green);
    value(101, 0, r.gpu_c, "\177C", amber);
    value(172, 0, r.gpu_load, "%", amber);
    value(244, 0, r.gpu_mhz, "MHz", amber);
    if (std::isfinite(r.gpu_w)) value(315, 0, r.gpu_w, "W", amber, 1);

    label(1, "GPU RAM", green);
    value(133, 1, r.gpu_mb, "MiB shared", amber);

    label(2, "CPU", blue);
    value(101, 2, r.cpu_c, "\177C", amber);
    value(172, 2, r.cpu_load, "%", amber);
    if (std::isfinite(r.cpu_w)) value(244, 2, r.cpu_w, "W", amber, 1);

    label(3, "RAM", blue);
    value(109, 3, r.ram_mb, "MiB", amber);
    value(192, 3, r.ddr_c, "\177C", amber);
    if (std::isfinite(r.ddr_mts)) {
        value(283, 3, r.ddr_mts, "MT/s", amber);
    } else {
        value(283, 3, r.ddr_mhz, "MHz", amber);
    }

    if (std::isfinite(r.reg_c)) {
        label(4, r.pmic ? "PMIC" : "VRM", green);
        value(101, 4, r.reg_c, "\177C", amber);
    }

    label(5, "BATT", green);
    value(112, 5, r.bat_w, "W", amber, 1);
    const char* flow = r.flow == Flow::charge ? "charging" : r.flow == Flow::draw ? "discharging" :
            r.flow == Flow::idle ? "idle" : "";
    text(137, 89, flow, 0.72f, amber);

    label(6, "NPU", green);
    if (npu.state == NpuState::active) {
        if (!npu_at || npu.pairs < last_npu) {
            npu_at = now;
            last_npu = npu.pairs;
            npu_rate = NAN;
        }
        if (now - npu_at >= 1000000000) {
            npu_rate = (npu.pairs - last_npu) * 1.0e9 / (now - npu_at);
            npu_at = now;
            last_npu = npu.pairs;
        }
        value(104, 6, npu_rate, "pairs/s", amber);
        if (std::isfinite(r.hmx)) {
            text(158, 109, "HMX", 0.60f, green);
            value(223, 6, r.hmx, "%", amber);
        }
        if (std::isfinite(r.hvx)) {
            text(248, 109, "HVX", 0.60f, green);
            value(315, 6, r.hvx, "%", amber);
        }
    } else {
        npu_at = 0;
        text(74, 107, npu.state == NpuState::off ? "Off" :
             npu.state == NpuState::starting ? "Starting" : "GPU only", 0.72f, amber);
    }

    double ms = average(now);
    label(7, "GLES2", pink);
    value(101, 7, double(fps), "FPS", white);
    value(172, 7, ms, "ms", white, 1);
    text(216, 126, "IN", 0.65f, pink);
    value(285, 7, input > 0 ? double(input) : NAN, "FPS", white);

    text(4, 145, "Frametime", 0.53f, pink);
    char tag[32] = "-- ms";
    if (std::isfinite(ms)) std::snprintf(tag, sizeof(tag), "%.1f ms", ms);
    text(width - 4 - extent(tag, 0.53f), 154, tag, 0.53f, pink);

    float prev_x = 0, prev_y = 0;
    for (int i = 0; i < count; ++i) {
        int slot = (next + samples - count + i) % samples;
        float x = 4.0f + (samples - count + i) * (296.0f / (samples - 1));
        float y = height - 4.0f - std::min(times[slot] / 33.333f, 1.0f) * 29.0f;
        if (i > 0) {
            float dx = x - prev_x, dy = y - prev_y;
            float half = 0.65f / std::sqrt(dx * dx + dy * dy);
            float nx = -dy * half, ny = dx * half;
            Vertex a{prev_x + nx, prev_y + ny, u, v, pink}, b{x + nx, y + ny, u, v, pink};
            Vertex d{prev_x - nx, prev_y - ny, u, v, pink}, e{x - nx, y - ny, u, v, pink};
            mesh.insert(mesh.end(), {a, b, d, d, b, e});
        }
        prev_x = x;
        prev_y = y;
    }
}

Hud::Box Hud::bounds(int w, int h, int pct) {
    float scale = std::min(w / 960.0f, h / 436.0f) * pct / 100.0f;
    return {std::max(1, int(std::lround(5 * scale))),
            std::max(1, int(std::lround(width * scale))), std::max(1, int(std::lround(height * scale)))};
}

void Hud::draw(int w, int h, int pct, int fps, int input, NpuUse npu, int64_t now) {
    if (!baked || now - baked >= 100000000) {
        build(fps, input, npu, now);
        baked = now;
    }
    Box box = bounds(w, h, pct);
    glViewport(box.pad, h - box.pad - box.h, box.w, box.h);
    glUseProgram(prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDisableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, sizeof(Vertex), &mesh[0].x);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex), &mesh[0].color);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(mesh.size()));
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glEnableVertexAttribArray(0);
    glDisable(GL_BLEND);
}
