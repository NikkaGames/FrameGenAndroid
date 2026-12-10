varying vec2 uv;
uniform sampler2D older, newer, camera, coarse;
uniform vec2 pixel;

struct Patch { vec4 mid, right, top, left, bottom; };

float diff(vec4 a, vec4 b) {
    return dot(abs(a - b), vec4(0.25));
}

float cost(sampler2D dst, Patch src, vec2 at, vec2 x, vec2 y, float limit) {
    float err = 0.36 * diff(src.mid, texture2D(dst, at));
    if (err >= limit) return err;
    err += 0.16 * (diff(src.right, texture2D(dst, at + x)) + diff(src.top, texture2D(dst, at + y)));
    if (err >= limit) return err;
    return err + 0.16 * (diff(src.left, texture2D(dst, at - x)) + diff(src.bottom, texture2D(dst, at - y)));
}

void check(sampler2D dst, Patch src, vec2 v, vec2 x, vec2 y, inout vec2 best, inout float err) {
    float rank = cost(dst, src, uv + v * pixel, x, y, err) + 0.00009 * length(v);
    if (rank + 0.00035 < err) { best = v; err = rank; }
}

vec2 track(sampler2D src, sampler2D dst, vec2 pan, vec2 region) {
    vec2 predicted = uv + pan * pixel;
    // A camera projection outside the capture has no matching patch in the other image.
    if (any(lessThan(predicted, 0.5 * pixel)) || any(greaterThan(predicted, 1.0 - 0.5 * pixel))) return pan;
    vec2 x = vec2(5.0, 1.5) * pixel, y = vec2(-1.5, 5.0) * pixel;
    Patch p = Patch(texture2D(src, uv), texture2D(src, uv + x), texture2D(src, uv + y),
                    texture2D(src, uv - x), texture2D(src, uv - y));
    vec2 best = pan;
    float err = cost(dst, p, uv + pan * pixel, x, y, 1.0) + 0.00009 * length(pan);
    if (err < 0.004) return best;
    check(dst, p, vec2(0.0), x, y, best, err);
    check(dst, p, region, x, y, best, err);
    if (err > 0.014) {
        vec2 broad = best;
        float score = err;
        for (int j = -5; j <= 5; ++j) {
            // Stagger adjacent rows. The axis searches below fill the gaps around the winning seed.
            for (int i = 0; i < 6; ++i) {
                float col = float(2 * i - 5) + mod(float(j + 5), 2.0);
                if (col > 5.0) continue;
                vec2 v = 10.0 * vec2(col, float(j)), at = uv + v * pixel;
                float rank = 0.50 * diff(p.mid, texture2D(dst, at));
                if (rank < score)
                    rank += 0.25 * (diff(p.right, texture2D(dst, at + x)) + diff(p.top, texture2D(dst, at + y)));
                rank += 0.00013 * length(v);
                if (rank < score) { broad = v; score = rank; }
            }
        }
        check(dst, p, broad, x, y, best, err);
    }
    if (err > 0.006) {
        for (int i = 0; i < 3; ++i) {
            float step = i == 0 ? 4.0 : (i == 1 ? 2.0 : 1.0);
            vec2 base = best;
            check(dst, p, base + vec2(step, 0.0), x, y, best, err);
            check(dst, p, base - vec2(step, 0.0), x, y, best, err);
            base = best;
            check(dst, p, base + vec2(0.0, step), x, y, best, err);
            check(dst, p, base - vec2(0.0, step), x, y, best, err);
        }
    }
    return best;
}

void main() {
    vec2 pan = readVec(texture2D(camera, uv).rg * 255.0 - 128.0);
    vec2 region = unpackVec(texture2D(coarse, uv).rg * 255.0 - 128.0);
    vec2 a = track(older, newer, pan, region), b = -track(newer, older, -pan, -region);
    // RG starts at the older image, BA at the newer one. Both encode older-to-newer displacement.
    gl_FragColor = (128.0 + vec4(codeVec(a), codeVec(b))) / 255.0;
}
