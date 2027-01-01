#pragma once
#include "meter.h"
#include "hints.h"
#include <android/asset_manager.h>
#include <GLES2/gl2.h>
#include <array>
#include <cstdint>
#include <vector>

class Hud {
public:
    static constexpr int atlas_w = 384, atlas_h = 192, glyphs = 96;
    static constexpr int bytes = atlas_w * atlas_h + glyphs;
    explicit Hud(AAssetManager* assets, int meter_fd = -1);
    ~Hud();
    void stamp(int64_t now);
    void draw(int w, int h, int pct, int fps, int input, NpuUse npu, int64_t now);
    struct Box { int pad, w, h; };
    static Box bounds(int w, int h, int pct);

private:
    struct Color { unsigned char r, g, b, a; };
    struct Vertex {
        float x, y, u, v;
        Color color;
    };

    static constexpr int width = 344, height = 193, samples = 150;
    Meter meter;
    GLuint prog, tex;
    std::array<unsigned char, glyphs> advance;
    std::vector<Vertex> mesh;
    std::array<float, samples> times = {};
    int count = 0, next = 0;
    int64_t last = 0, baked = 0;
    int64_t npu_at = 0;
    unsigned last_npu = 0;
    double npu_rate = NAN;
    void rect(float x, float y, float w, float h, Color c, float u, float v, float du, float dv);
    void text(float x, float y, const char* str, float size, Color c);
    float extent(const char* str, float size) const;
    float average(int64_t now) const;
    void build(int fps, int input, NpuUse npu, int64_t now);
};
