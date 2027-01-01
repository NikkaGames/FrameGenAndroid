varying vec2 uv;
uniform sampler2D older, newer, evidence, region, camera;
uniform vec2 pixel;

float diff(vec3 a, vec3 b) { return dot(abs(a - b), vec3(0.25, 0.5, 0.25)); }

vec2 patch_at(sampler2D src, sampler2D dst, vec2 p, vec2 q, vec2 off) {
    vec3 color = texture2D(src, uv + off).rgb;
    return vec2(diff(color, texture2D(dst, p + off).rgb), diff(color, texture2D(dst, q + off).rgb));
}

float surface(sampler2D src, sampler2D dst, vec2 move, vec2 cam, float hidden, float support) {
    if (support <= 0.022) return 0.0;
    vec2 p = uv + move * pixel, q = uv + cam * pixel;
    vec2 d = vec2(5.0, 1.0) * pixel, e = vec2(-1.0, 5.0) * pixel;
    vec3 color = texture2D(src, uv).rgb;
    vec2 error = 0.40 * vec2(diff(color, texture2D(dst, p).rgb), diff(color, texture2D(dst, q).rgb));
    error += 0.15 * patch_at(src, dst, p, q, d);
    error += 0.15 * patch_at(src, dst, p, q, -d);
    error += 0.15 * patch_at(src, dst, p, q, e);
    error += 0.15 * patch_at(src, dst, p, q, -e);
    float fit = (error.y - error.x) / (0.025 + error.x + error.y);
    return smoothstep(-0.29, 0.31, fit + 0.30 * (hidden - 0.2)) * smoothstep(0.008, 0.065, error.y + 0.055 * hidden)
         * smoothstep(0.022, 0.24, support);
}

void main() {
    vec2 cam = readVec(texture2D(camera, uv).rg * 255.0 - 128.0);
    if (length(cam) <= 14.0) {
        gl_FragColor = texture2D(evidence, uv).baba;
        return;
    }
    if (length(cam) < 16.0) {
        gl_FragColor = vec4(0.0);
        return;
    }
    vec4 cell = texture2D(region, uv);
    vec2 hidden = texture2D(evidence, uv).ba, cover = vec2(0.0);
    if (max(cell.b, cell.a) > 0.022) {
        vec2 move = readVec(cell.rg * 255.0 - 128.0);
        cover = vec2(surface(older, newer, move, cam, hidden.x, cell.b),
                     surface(newer, older, -move, -cam, hidden.y, cell.a));
    }
    // RG describes the foreground at each source pixel. BA excludes it from the background warp.
    gl_FragColor = vec4(cover, 0.50 * cell.ba + 0.25 * (hidden + cover));
}
