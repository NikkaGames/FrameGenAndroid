precision highp float;
uniform sampler2D older;
uniform vec2 step_uv;

float light(vec2 at) {
    return dot(texture2D(older, at), vec4(0.25));
}

void main() {
    vec2 at = vec2(0.05, 0.20) + vec2(0.90, 0.62) * gl_FragCoord.xy / vec2(12.0, 6.0);
    vec2 best = vec2(0.0);
    float top = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 offset = vec2(3.0 * float(x), 2.0 * float(y)), p = at + offset * step_uv;
            vec2 dx = vec2(step_uv.x, 0.0), dy = vec2(0.0, step_uv.y);
            float a = light(p - dx - dy), b = light(p + dx - dy);
            float c = light(p - dx + dy), d = light(p + dx + dy);
            vec2 g = vec2(b - a, c - a), h = vec2(d - c, d - b);
            float det = g.x * h.y - g.y * h.x;
            float score = det * det / (0.0001 + dot(g, g) + dot(h, h));
            if (score > top) {
                best = offset;
                top = score;
            }
        }
    }
    gl_FragColor = vec4((128.0 + best) / 255.0, 0.0, 1.0);
}
