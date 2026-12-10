varying vec2 uv;
uniform sampler2D older, newer, seeds, field, camera;
uniform vec2 pixel, cells;
const vec3 luma = vec3(0.25, 0.5, 0.25);

struct Patch { vec3 mid, right, top, left, bottom; vec4 weight; };

vec2 decode(vec2 rg) { return readVec(rg * 255.0 - 128.0); }
float diff(vec3 a, vec3 b) { return dot(abs(a - b), luma); }

float cost(sampler2D dst, Patch p, vec2 at, vec2 x, vec2 y, float limit) {
    float err = 0.36 * diff(p.mid, texture2D(dst, at).rgb);
    if (err >= limit) return err;
    err += p.weight.x * diff(p.right, texture2D(dst, at + x).rgb)
         + p.weight.y * diff(p.top, texture2D(dst, at + y).rgb);
    if (err >= limit) return err;
    return err + p.weight.z * diff(p.left, texture2D(dst, at - x).rgb)
               + p.weight.w * diff(p.bottom, texture2D(dst, at - y).rgb);
}

void check(sampler2D dst, Patch p, vec2 v, float dir, vec2 x, vec2 y, inout vec2 best, inout float err) {
    if (all(lessThan(abs(v - best), vec2(0.55)))) return;
    float rank = cost(dst, p, uv + dir * v * pixel, x, y, err) + 0.00006 * length(v);
    if (rank + 0.0008 < err) { best = v; err = rank; }
}

vec2 side(vec4 pair, float dir) { return decode(dir > 0.0 ? pair.rg : pair.ba); }

vec2 fit(sampler2D src, sampler2D dst, float dir, vec2 pan, vec2 mid, vec4 tl, vec4 tr, vec4 bl, vec4 br) {
    vec2 predicted = uv + dir * pan * pixel;
    if (any(lessThan(predicted, 0.5 * pixel)) || any(greaterThan(predicted, 1.0 - 0.5 * pixel))) return pan;
    vec2 x = vec2(3.8, 0.8) * pixel, y = vec2(-0.8, 3.8) * pixel;
    Patch p;
    p.mid = texture2D(src, uv).rgb;
    p.right = texture2D(src, uv + x).rgb; p.top = texture2D(src, uv + y).rgb;
    p.left = texture2D(src, uv - x).rgb; p.bottom = texture2D(src, uv - y).rgb;
    // Samples across a colour boundary can belong to another surface.
    p.weight = 1.0 / (1.0 + 11.0 * vec4(diff(p.mid, p.right), diff(p.mid, p.top),
                                         diff(p.mid, p.left), diff(p.mid, p.bottom)));
    p.weight *= 0.64 / dot(p.weight, vec4(1.0));
    vec2 best = pan;
    float err = cost(dst, p, uv + dir * pan * pixel, x, y, 1.0) + 0.00006 * length(pan);
    if (err <= 0.0035) return best;
    check(dst, p, mid, dir, x, y, best, err);
    check(dst, p, decode(texture2D(field, uv + 0.5 * dir * mid * pixel).rg), dir, x, y, best, err);
    check(dst, p, vec2(0.0), dir, x, y, best, err);
    check(dst, p, side(tl, dir), dir, x, y, best, err);
    check(dst, p, side(tr, dir), dir, x, y, best, err);
    check(dst, p, side(bl, dir), dir, x, y, best, err);
    check(dst, p, side(br, dir), dir, x, y, best, err);
    if (err > 0.012) {
        for (int i = 0; i < 2; ++i) {
            float step = i == 0 ? 3.0 : 1.0;
            vec2 base = best;
            check(dst, p, base + vec2(step, 0.0), dir, x, y, best, err);
            check(dst, p, base - vec2(step, 0.0), dir, x, y, best, err);
            base = best;
            check(dst, p, base + vec2(0.0, step), dir, x, y, best, err);
            check(dst, p, base - vec2(0.0, step), dir, x, y, best, err);
        }
    }
    return best;
}

void main() {
    vec2 cell = (floor(uv * cells - 0.5) + 0.5) / cells, step = 1.0 / cells;
    vec4 tl = texture2D(seeds, cell), tr = texture2D(seeds, cell + vec2(step.x, 0.0));
    vec4 bl = texture2D(seeds, cell + vec2(0.0, step.y)), br = texture2D(seeds, cell + step);
    vec2 pan = decode(texture2D(camera, uv).rg), mid = decode(texture2D(field, uv).rg);
    vec2 a = fit(older, newer, 1.0, pan, mid, tl, tr, bl, br);
    vec2 b = fit(newer, older, -1.0, pan, mid, tl, tr, bl, br);
    gl_FragColor = (128.0 + vec4(codeVec(a), codeVec(b))) / 255.0;
}
