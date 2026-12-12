#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2D flow;
out vec4 result;

void main() {
    ivec2 center = ivec2(gl_FragCoord.xy), limit = textureSize(flow, 0) - 1;
    vec2 low = vec2(1.0), high = vec2(0.0);
    // The four guide pixels can filter the center texel and any of its eight neighbors.
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 cell = clamp(center + ivec2(x, y), ivec2(0), limit);
            vec2 code = texelFetch(flow, cell, 0).rg;
            low = min(low, code);
            high = max(high, code);
        }
    }
    vec2 gap = max(abs(low * 255.0 - 128.0), abs(high * 255.0 - 128.0));
    result = vec4(float(max(gap.x, gap.y) < 0.25), 0.0, 0.0, 1.0);
}
