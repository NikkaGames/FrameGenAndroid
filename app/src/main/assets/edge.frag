varying vec2 uv;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D field;
uniform vec2 pixel;
uniform vec2 grid;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);

vec2 motion(vec2 rg) {
    vec2 code = rg * 255.0 - 128.0;
    return readVec(code);
}

float diff(mediump vec3 a, mediump vec3 b) {
    return dot(abs(a - b), luma);
}

#ifdef LONG_PAIR
uniform sampler2D paths;

vec2 side(vec4 pair, bool older_side) {
    return readVec((older_side ? pair.rg : pair.ba) * 255.0 - 128.0);
}

float support(vec2 v, out float bias) {
    vec2 span = 0.5 * v * pixel;
    vec2 a = v - side(texture2D(paths, uv - span), true);
    vec2 b = v - side(texture2D(paths, uv + span), false);
    vec2 fit = 1.0 / (1.0 + 0.040 * vec2(dot(a, a), dot(b, b)));
    bias = fit.y / (fit.x + fit.y);
    return 0.065 * min(fit.x, fit.y) + 0.024 * max(fit.x, fit.y);
}

float edge_err(vec2 move, float bias, out mediump vec3 color) {
    vec2 d = 0.5 * move * pixel, p = uv - d, q = uv + d;
    vec2 dx = vec2(3.75, 0.75) * pixel, dy = vec2(-0.75, 3.75) * pixel;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    mediump vec3 ax = texture2D(older, p + dx).rgb - a, bx = texture2D(newer, q + dx).rgb - b;
    mediump vec3 ay = texture2D(older, p + dy).rgb - a, by = texture2D(newer, q + dy).rgb - b;
    mediump vec3 miss = abs(ax - bx) + abs(ay - by);
    mediump vec3 shared = 0.5 * (abs(ax) + abs(bx) + abs(ay) + abs(by) - miss);
    color = mix(a, b, bias);
    return dot(0.60 * abs(a - b) + 0.16 * miss - 0.60 * shared, luma);
}

void offer(vec2 move, inout vec4 best, inout float rank) {
    if (all(lessThan(abs(move - best.rg), vec2(0.65)))) return;
    mediump vec3 color;
    float bias;
    float vote = support(move, bias);
    float err = edge_err(move, bias, color) - vote;
    if (err + 0.002 < rank) {
        rank = err;
        best = vec4(move, colorKey(color));
    }
}
#else
uniform sampler2D pan;

// A slower foreground surface must agree across captures and reveal a different surface along the camera motion.
void occlude(vec2 move, vec2 cam, mediump vec3 back, inout vec4 pick, inout float score) {
    if (dot(move, move) > 0.4225 * dot(cam, cam)) return;
    vec2 d = 0.5 * move * pixel, p = uv - d, q = uv + d;
    vec2 bp = p + cam * pixel, bq = q - cam * pixel, margin = 0.5 * pixel;
    if (any(lessThan(min(min(p, q), min(bp, bq)), margin)) ||
        any(greaterThan(max(max(p, q), max(bp, bq)), 1.0 - margin))) return;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    mediump float gap = diff(a, b);
    if (gap > 0.084 || min(diff(a, back), diff(b, back)) < 0.045) return;
    mediump vec3 da = a - texture2D(newer, bp).rgb, db = b - texture2D(older, bq).rgb;
    mediump float reveal = dot(abs(da) + abs(db) - abs(da - db), 0.5 * luma);
    if (reveal < 0.055 + 2.0 * gap) return;
    vec2 dx = vec2(2.5, 0.75) * pixel, dy = vec2(-0.75, 2.5) * pixel;
    mediump float fit = 0.5 * gap +
        0.25 * (diff(texture2D(older, p + dx).rgb, texture2D(newer, q + dx).rgb) +
                diff(texture2D(older, p + dy).rgb, texture2D(newer, q + dy).rgb));
    float seen = smoothstep(0.045, 0.15, reveal - 2.0 * fit) * (1.0 - smoothstep(0.015, 0.065, fit));
    if (seen <= 0.68 || fit >= score) return;
    score = fit;
    pick = vec4((128.0 + codeVec(move)) / 255.0, colorKey(0.5 * (a + b)));
}

void choose(vec4 local, vec2 span, mediump vec3 back, inout vec4 best, inout float rank) {
    vec2 v = motion(local.rg);
    if (all(lessThan(abs(v - best.rg), vec2(0.6)))) return;

    vec2 d = 0.5 * v * pixel;
    mediump vec3 a = texture2D(older, uv - d).rgb, b = texture2D(newer, uv + d).rgb;
    float err = diff(a, b);
    if (err < 0.10 && min(diff(a, back), diff(b, back)) > 0.055) {
        // At a crossing, each endpoint should reveal the background when followed along its motion.
        mediump vec3 oldBack = texture2D(newer, uv - d + span).rgb;
        mediump vec3 newBack = texture2D(older, uv + d - span).rgb;
        mediump vec3 da = a - oldBack, db = b - newBack;
        float shared = dot(abs(da) + abs(db) - abs(da - db), 0.5 * luma);
        float miss = min(diff(back, oldBack), diff(back, newBack));
        if (shared > max(0.075, miss + err)) err -= 0.7 * min(0.30, shared - miss);
    }
    if (err + 0.01 < rank) {
        rank = err;
        best = vec4(v, local.ba);
    }
}
#endif

void main() {
    vec4 fieldVal = texture2D(field, uv);
    vec2 cell = floor(uv * grid - 0.5) + 0.5;
    vec4 tl = texture2D(field, cell / grid);
    vec4 tr = texture2D(field, (cell + vec2(1.0, 0.0)) / grid);
    vec4 bl = texture2D(field, (cell + vec2(0.0, 1.0)) / grid);
    vec4 br = texture2D(field, (cell + 1.0) / grid);
    // Consecutive equal vectors have the same score. Keep their first occurrence in scan order.
    bvec3 changed = bvec3(any(notEqual(tl.rg, tr.rg)), any(notEqual(tr.rg, bl.rg)), any(notEqual(bl.rg, br.rg)));
    bool uniform_v = !any(changed);
#ifndef LONG_PAIR
    vec2 cam = motion(texture2D(pan, vec2(0.5)).rg), v = motion(fieldVal.rg);
    // Resolve the foreground at the pair midpoint so all output phases share its motion.
    if (length(cam) > max(10.0, 0.019 / pixel.x) && length(v - cam) < 0.55 * length(cam)) {
        vec2 span = 0.5 * v * pixel;
        mediump vec3 back = 0.5 * (texture2D(older, uv - span).rgb + texture2D(newer, uv + span).rgb);
        vec4 held = fieldVal;
        float score = 1.0;
        occlude(vec2(0.0), cam, back, held, score);
        if (!uniform_v) {
            occlude(motion(tl.rg), cam, back, held, score);
            if (changed.x) occlude(motion(tr.rg), cam, back, held, score);
            if (changed.y) occlude(motion(bl.rg), cam, back, held, score);
            if (changed.z) occlude(motion(br.rg), cam, back, held, score);
        }
        for (int side = -1; side <= 1; side += 2) {
            vec2 at = uv + float(side) * 0.3 * v * pixel;
            vec2 cell_uv = (floor(at * grid) + 0.5) / grid;
            occlude(motion(texture2D(field, cell_uv).rg), cam, back, held, score);
        }
        if (score < 1.0) {
            gl_FragColor = held;
            return;
        }
    }
    if (uniform_v) {
        gl_FragColor = vec4(tl.rg, fieldVal.ba);
        return;
    }
#endif
    vec4 best = vec4(motion(fieldVal.rg), fieldVal.ba);
#ifdef LONG_PAIR
    vec2 base = best.rg, span = 0.5 * base * pixel;
    if (max(abs(base.x), abs(base.y)) > 64.0) {
        vec2 lo = min(min(tl.rg, tr.rg), min(bl.rg, br.rg));
        vec2 hi = max(max(tl.rg, tr.rg), max(bl.rg, br.rg));
        if (length(motion(hi) - motion(lo)) <= 2.0) {
            gl_FragColor = fieldVal;
            return;
        }
    }
    vec2 left = side(texture2D(paths, uv - span), true), right = side(texture2D(paths, uv + span), false);
    vec4 here = texture2D(paths, uv);
    vec2 a = side(here, true), b = side(here, false);
    if (uniform_v && max(max(length(base - left), length(base - right)), max(length(base - a), length(base - b))) < 1.5) {
        gl_FragColor = vec4(tl.rg, fieldVal.ba);
        return;
    }
    mediump vec3 color;
    float bias;
    float vote = support(base, bias);
    float rank = edge_err(base, bias, color) - vote;
    best.ba = colorKey(color);
    offer(motion(tl.rg), best, rank);
    if (changed.x) offer(motion(tr.rg), best, rank);
    if (changed.y) offer(motion(bl.rg), best, rank);
    if (changed.z) offer(motion(br.rg), best, rank);
    offer(left, best, rank);
    if (any(notEqual(right, left))) offer(right, best, rank);
    offer(a, best, rank);
    if (any(notEqual(b, a))) offer(b, best, rank);
    if (rank > -0.062) {
        for (int i = 0; i < 4; ++i) {
            vec2 dir = i == 0 ? vec2(12.0, 0.0) : (i == 1 ? vec2(0.0, 12.0) :
                      (i == 2 ? vec2(-12.0, 0.0) : vec2(0.0, -12.0)));
            vec4 pair = texture2D(paths, uv + dir * pixel);
            offer(side(pair, true), best, rank);
            if (any(notEqual(pair.rg, pair.ba))) offer(side(pair, false), best, rank);
        }
    }
    if (dot(left - right, left - right) < 45.0) offer(0.5 * (left + right), best, rank);
#else
    vec2 span = best.rg * pixel;
    mediump vec3 a = texture2D(older, uv - 0.5 * span).rgb;
    mediump vec3 b = texture2D(newer, uv + 0.5 * span).rgb;
    mediump vec3 back = 0.5 * (a + b);
    float rank = diff(a, b);
    choose(tl, span, back, best, rank);
    if (changed.x) choose(tr, span, back, best, rank);
    if (changed.y) choose(bl, span, back, best, rank);
    if (changed.z) choose(br, span, back, best, rank);
#endif
    vec2 code = codeVec(best.rg);
    gl_FragColor = vec4((128.0 + code) / 255.0, best.ba);
}
