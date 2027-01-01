varying vec2 uv;
uniform sampler2D older, newer, seeds, field, camera;
uniform vec2 pixel, cells;
const vec3 luma = vec3(0.25, 0.5, 0.25);

struct Patch {
    vec3 mid, right, top, left, bottom;
    vec4 weight;
};

vec2 decode(vec2 rg) { return readVec(rg * 255.0 - 128.0); }
float diff(vec3 a, vec3 b) { return dot(abs(a - b), luma); }

float patch_err(Patch p, vec3 mid, vec3 right, vec3 top, vec3 left, vec3 bottom) {
    float err = 0.36 * diff(p.mid, mid);
    err += p.weight.x * diff(p.right, right) + p.weight.y * diff(p.top, top);
    return err + p.weight.z * diff(p.left, left) + p.weight.w * diff(p.bottom, bottom);
}

float cost(sampler2D dst, Patch p, vec2 at, vec2 x, vec2 y) {
    return patch_err(p, texture2D(dst, at).rgb, texture2D(dst, at + x).rgb, texture2D(dst, at + y).rgb,
                     texture2D(dst, at - x).rgb, texture2D(dst, at - y).rgb);
}

void check(sampler2D dst, Patch p, vec2 v, float dir, vec2 x, vec2 y, inout vec2 best, inout float err) {
    if (all(lessThan(abs(v - best), vec2(0.55)))) return;
    float rank = cost(dst, p, uv + dir * v * pixel, x, y) + 0.00006 * length(v);
    if (rank + 0.0008 < err) {
        best = v;
        err = rank;
    }
}

vec2 side(vec4 pair, float dir) { return decode(dir > 0.0 ? pair.rg : pair.ba); }

Patch patch_at(sampler2D src, vec2 x, vec2 y) {
    Patch p;
    p.mid = texture2D(src, uv).rgb;
    p.right = texture2D(src, uv + x).rgb;
    p.top = texture2D(src, uv + y).rgb;
    p.left = texture2D(src, uv - x).rgb;
    p.bottom = texture2D(src, uv - y).rgb;
    // Samples across a color boundary can belong to another surface.
    p.weight = 1.0 / (1.0 + 11.0 * vec4(diff(p.mid, p.right), diff(p.mid, p.top),
                                         diff(p.mid, p.left), diff(p.mid, p.bottom)));
    p.weight *= 0.64 / dot(p.weight, vec4(1.0));
    return p;
}

vec2 fit(Patch p, Patch other, sampler2D dst, float dir, vec2 x, vec2 y, vec2 pan, vec2 mid,
         vec4 tl, vec4 tr, vec4 bl, vec4 br) {
    vec2 predicted = uv + dir * pan * pixel;
    if (any(lessThan(predicted, 0.5 * pixel)) || any(greaterThan(predicted, 1.0 - 0.5 * pixel))) return pan;
    // The unshifted candidate uses the same five samples in both search directions.
    float still = patch_err(p, other.mid, other.right, other.top, other.left, other.bottom);
    vec2 best = pan;
    float err = all(equal(pan, vec2(0.0))) ? still :
                cost(dst, p, predicted, x, y) + 0.00006 * length(pan);
    if (err <= 0.0035) return best;
    check(dst, p, mid, dir, x, y, best, err);
    check(dst, p, decode(texture2D(field, uv + 0.5 * dir * mid * pixel).rg), dir, x, y, best, err);
    if (any(greaterThanEqual(abs(best), vec2(0.55))) && still + 0.0008 < err) {
        best = vec2(0.0);
        err = still;
    }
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
    vec2 x = vec2(3.8, 0.8) * pixel, y = vec2(-0.8, 3.8) * pixel;
    Patch pa = patch_at(older, x, y), pb = patch_at(newer, x, y);
    vec2 a = fit(pa, pb, newer, 1.0, x, y, pan, mid, tl, tr, bl, br);
    vec2 b = fit(pb, pa, older, -1.0, x, y, pan, mid, tl, tr, bl, br);
    gl_FragColor = (128.0 + vec4(codeVec(a), codeVec(b))) / 255.0;
}
