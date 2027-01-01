varying vec2 uv;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D pan;
uniform sampler2D colorA;
uniform sampler2D colorB;
uniform vec2 pixel;
#ifdef LONG_PAIR
uniform sampler2D tracks;
uniform highp sampler2D pose;
uniform sampler2D sites;
#endif

float cost(vec2 shift) {
    vec2 d = 0.5 * shift * pixel;
    float err = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 at = uv + vec2(13.0 * float(x) + 3.0 * float(y), 11.0 * float(y) - 2.0 * float(x)) * pixel;
            vec4 delta = abs(texture2D(older, at - d) - texture2D(newer, at + d));
            err += min(dot(delta, vec4(0.25)), 0.12);
        }
    }
    return err;
}

void check(vec2 cand, vec2 seed, inout vec2 best, inout float err) {
    float next = cost(cand) + 0.001 * length(cand - seed);
    if (next < err) {
        best = cand;
        err = next;
    }
}

float detail(vec2 shift) {
    float err = 0.0;
    vec2 d = shift * pixel * 0.5;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 at = uv + vec2(11.0 * float(x) - 2.0 * float(y), 9.0 * float(y) + 3.0 * float(x)) * pixel;
            vec3 diff = abs(texture2D(colorA, at - d).rgb - texture2D(colorB, at + d).rgb);
            err += min(dot(diff, vec3(0.25, 0.5, 0.25)), 0.12);
        }
    }
    return err;
}

#ifdef LONG_PAIR
// Fit the displacement at this tile from tracks in a 5 by 3 neighborhood.
// Use trajectory midpoints because the regional field lives between the two images.
vec2 fit_pan(vec2 seed) {
    const vec2 count = vec2(12.0, 6.0), origin = vec2(0.05, 0.20), span = vec2(0.90, 0.62);
    vec2 at = (uv - 0.5 * seed * pixel - origin) * count / span;
    vec2 first = clamp(floor(at) - vec2(2.0, 1.0), vec2(0.0), count - vec2(5.0, 3.0));
    float scale = 0.019 / pixel.x + 0.60 * length(seed);
    float total = 0.0;
    vec2 center = vec2(0.0), mean = vec2(0.0), rowX = vec2(0.0), rowY = vec2(0.0);
    vec3 gram = vec3(0.0);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 5; ++x) {
            vec2 tile = (first + vec2(float(x), float(y)) + 0.5) / count;
            vec4 track = texture2D(tracks, tile);
            vec2 move = (track.rg * 255.0 - 128.0) / (320.0 * pixel.x);
            vec2 offset = (texture2D(sites, tile).rg * 255.0 - 128.0) * pixel / (160.0 * pixel.x);
            vec2 pos = (origin + tile * span + offset + 0.5 * move * pixel - uv) * vec2(3.0, 2.4);
            float weight = clamp((0.091 - track.b) * 20.0, 0.0, 1.0) * min(1.0, 4.0 * track.a);
            vec2 delta = move - seed;
            float loss = 1.0 + dot(delta, delta) / (scale * scale);
            weight *= exp2(-1.80 * dot(pos, pos)) / (loss * loss);
            total += weight;
            center += weight * pos;
            mean += weight * move;
            gram += weight * vec3(pos.x * pos.x, pos.x * pos.y, pos.y * pos.y);
            rowX += weight * pos.x * move;
            rowY += weight * pos.y * move;
        }
    }
    if (total < 0.11) return seed;
    center /= total;
    mean /= total;
    gram = gram / total - vec3(center.x * center.x, center.x * center.y, center.y * center.y);
    gram.xz += 0.006; // Bound the slope when the reliable tracks lie on one line.
    rowX = rowX / total - center.x * mean;
    rowY = rowY / total - center.y * mean;
    float det = max(0.000001, gram.x * gram.z - gram.y * gram.y);
    vec2 slopeX = (gram.z * rowX - gram.y * rowY) / det;
    vec2 slopeY = (gram.x * rowY - gram.y * rowX) / det;
    return clamp(mean - center.x * slopeX - center.y * slopeY, vec2(MIN_MOVE), vec2(MAX_MOVE));
}

void follow(vec2 cell, vec2 seed, inout vec2 best, inout float err) {
    vec4 v = texture2D(tracks, cell / vec2(12.0, 6.0));
    if (v.b < 0.065 && v.a > 0.10) {
        vec2 shift = clamp((v.rg * 255.0 - 128.0) / (320.0 * pixel.x), vec2(MIN_MOVE), vec2(MAX_MOVE));
        check(shift, seed, best, err);
    }
}
#endif

void main() {
    vec2 rg = texture2D(pan, vec2(0.5)).rg;
    vec2 c = rg * 255.0 - 128.0;
    vec2 seed = readVec(c);
#ifdef LONG_PAIR
    float first = detail(seed);
    vec2 global = seed;
    vec2 fit = fit_pan(seed);
    float trial = detail(fit);
    if (trial < first + 0.018) {
        seed = fit;
        first = trial;
    }
    vec2 turn = pose_uv(pose, uv) / pixel;
    if (length(turn) > 8.0) {
        trial = detail(turn);
        if (trial < first) {
            seed = turn;
            first = trial;
        }
    }
    rg = (128.0 + codeVec(seed)) / 255.0;
#endif
    vec2 best = seed;
#ifdef LONG_PAIR
    if (first > 0.024)
#else
    float first = detail(seed);
    if (first > 0.073)
#endif
    {
        float err = cost(seed);
#ifdef LONG_PAIR
        check(global, seed, best, err);
        check(vec2(0.0), seed, best, err);
        check(0.5 * seed, seed, best, err);
        check(1.5 * seed, seed, best, err);
        check(2.0 * seed, seed, best, err);
        // Tracks are centered on the older image. Look up the surrounding source patches.
        vec2 pos = ((uv - 0.5 * seed * pixel) - vec2(0.05, 0.20)) / vec2(0.90, 0.62);
        vec2 cell = floor(pos * vec2(12.0, 6.0) - 0.5) + 0.5;
        follow(cell, seed, best, err);
        follow(cell + vec2(1.0, 0.0), seed, best, err);
        follow(cell + vec2(0.0, 1.0), seed, best, err);
        follow(cell + 1.0, seed, best, err);
        vec2 anchor = best;
#else
        vec2 anchor = seed;
#endif
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                if (x != 0 || y != 0) check(anchor + 6.0 * vec2(float(x), float(y)), seed, best, err);
            }
        }
        float step = 3.0;
        for (int i = 0; i < 3; ++i) {
            vec2 base = best;
            check(base + vec2(step, 0.0), seed, best, err);
            check(base - vec2(step, 0.0), seed, best, err);
            base = best;
            check(base + vec2(0.0, step), seed, best, err);
            check(base - vec2(0.0, step), seed, best, err);
            step *= 0.5;
        }
        if (detail(best) + 0.012 >= first) best = seed;
        c = codeVec(best);
        rg = (c + 128.0) / 255.0;
    }
    gl_FragColor = vec4(rg, 0.0, 1.0);
}
