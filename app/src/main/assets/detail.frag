varying vec2 uv;
uniform sampler2D older, newer, field, camera;
uniform vec2 pixel;
const vec3 luma = vec3(0.25, 0.5, 0.25);

float diff(vec3 a, vec3 b) { return dot(abs(a - b), luma); }
vec2 decode(vec2 rg) { return readVec(rg * 255.0 - 128.0); }

float contrast(sampler2D tex, vec2 p, vec3 color) {
    vec2 x = vec2(8.0, 1.5) * pixel, y = vec2(-1.5, 8.0) * pixel;
    return 0.25 * (diff(color, texture2D(tex, p + x).rgb) + diff(color, texture2D(tex, p - x).rgb)
                 + diff(color, texture2D(tex, p + y).rgb) + diff(color, texture2D(tex, p - y).rgb));
}

float support(sampler2D src, sampler2D dst, vec2 v, vec2 pan, float dir) {
    float travel = length(v - pan);
    if (travel <= 1.5) return 0.0;
    vec2 at = uv + dir * v * pixel, back = uv + dir * pan * pixel;
    vec3 a = texture2D(src, uv).rgb, b = texture2D(dst, back).rgb;
    float moving = smoothstep(1.5, 8.0, travel) * smoothstep(0.010, 0.065, diff(a, b));
    if (moving < 0.025) return 0.0;
    // At a moving outline the other frame can reveal pavement where this frame contains a shoe.
    float sharp = contrast(src, uv, a), exposed = contrast(dst, back, b);
    float detail = smoothstep(0.005, 0.050, sharp - exposed) * (1.0 - smoothstep(0.025, 0.09, exposed));
    vec4 other = texture2D(field, at);
    vec2 miss = v - decode(dir > 0.0 ? other.ba : other.rg);
    float agree = 0.36 + 0.64 / (1.0 + 0.010 * dot(miss, miss));
    float gap = diff(a, texture2D(dst, at).rgb);
    if (length(pan) < 8.0 && gap + 0.018 < diff(a, b)) {
        // A moving surface can reveal textured scenery with as much contrast as the surface itself.
        vec2 x = vec2(3.0, 1.0) * pixel, y = vec2(-1.0, 3.0) * pixel;
        float patch = 0.5 * gap
                    + 0.25 * (diff(texture2D(src, uv + x).rgb, texture2D(dst, at + x).rgb)
                            + diff(texture2D(src, uv + y).rgb, texture2D(dst, at + y).rgb));
        float track = smoothstep(0.010, 0.080, diff(a, b) - 1.5 * patch);
        detail = max(detail, track * (1.0 - smoothstep(0.018, 0.075, patch)));
    }
    return moving * detail * agree * (1.0 - 0.56 * smoothstep(0.034, 0.15, gap));
}

void main() {
    vec4 pair = texture2D(field, uv);
    vec2 pan = decode(texture2D(camera, uv).rg);
    float a = support(older, newer, decode(pair.rg), pan, 1.0);
    float b = support(newer, older, decode(pair.ba), pan, -1.0);
    gl_FragColor = vec4(a, b, 0.0, 1.0);
}
