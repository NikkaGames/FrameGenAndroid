varying vec2 uv;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D flow;
#ifdef LONG_PAIR
uniform sampler2D front;
#endif
uniform vec2 pixel;
uniform vec2 grid;
uniform float phase;

mediump float diff(mediump vec3 a, mediump vec3 b) {
    return dot(abs(a - b), vec3(0.25, 0.5, 0.25));
}

vec2 motion(vec2 rg) {
    vec2 code = rg * 255.0 - 128.0;
#ifdef LONG_PAIR
    return readVec(code);
#else
    return code - 0.5 * clamp(code, -96.0, 96.0);
#endif
}

mediump vec2 colorKey(mediump vec3 rgb) {
    return vec2(dot(rgb, vec3(0.25, 0.5, 0.25)), 0.5 + 0.5 * (rgb.r - rgb.b));
}

void tryCell(vec2 cell, inout vec4 field, inout mediump vec3 a, inout mediump vec3 b, inout mediump float error) {
    vec4 sampleVec = texture2D(flow, (cell + 0.5) / grid);
    vec2 cand = motion(sampleVec.rg);
    if (all(lessThan(abs(cand - field.rg), vec2(0.5)))) return;
    mediump vec3 ca = texture2D(older, uv - phase * cand * pixel).rgb;
    mediump vec3 cb = texture2D(newer, uv + (1.0 - phase) * cand * pixel).rgb;
    mediump float cost = diff(ca, cb);
    if (cost + 0.008 < error) {
        field = vec4(cand, sampleVec.ba);
        a = ca;
        b = cb;
        error = cost;
    }
}

vec4 compose(mediump vec3 rgb, mediump vec4 layer) {
#ifdef LONG_PAIR
    return vec4(mix(rgb, layer.rgb, layer.a), 1.0);
#else
    return vec4(rgb, 1.0);
#endif
}

vec4 shade() {
    // The flow field is centred halfway between the two real frames.
    vec2 mid = uv;
    vec4 field = texture2D(flow, uv);
    if (phase != 0.5) {
        mid += (0.5 - phase) * (motion(field.rg) * pixel);
        field = texture2D(flow, mid);
    }
    field.rg = motion(field.rg);
    // Within a half-pixel, sampling the two observations directly preserves small animated glyphs.
    bool direct = all(lessThanEqual(abs(field.rg), vec2(0.51)));
    vec2 warp = direct ? vec2(0.0) : field.rg * pixel;
    vec2 p = uv - phase * warp, q = uv + (1.0 - phase) * warp;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    mediump float error = diff(a, b);
#ifdef GL_OES_standard_derivatives
#ifdef LONG_PAIR
#define MIN_ERR 0.011
#define MIN_GRAD 0.00018
#define DAMPING 0.00045
#define REACH 3.5
#define MIN_GAIN 0.0025
#else
#define MIN_ERR 0.018
#define MIN_GRAD 0.0005
#define DAMPING 0.0008
#define REACH 1.5
#define MIN_GAIN 0.004
#endif
    mediump float ya = dot(a, vec3(0.25, 0.5, 0.25)), yb = dot(b, vec3(0.25, 0.5, 0.25));
    mediump vec2 ga = vec2(dFdx(ya), dFdy(ya)), gb = vec2(dFdx(yb), dFdy(yb));
    vec2 units = vec2(dFdx(uv.x), dFdy(uv.y)) / pixel;
    if (!direct && error > MIN_ERR && dot(ga, gb) > MIN_GRAD) {
        mediump vec2 g = mix(gb, ga, phase);
        vec2 step = clamp(units * g * ((ya - yb) / (dot(g, g) + DAMPING)), vec2(-REACH), vec2(REACH));
        mediump vec3 ca = texture2D(older, p - phase * step * pixel).rgb;
        mediump vec3 cb = texture2D(newer, q + (1.0 - phase) * step * pixel).rgb;
        mediump float next = diff(ca, cb);
        if (next + MIN_GAIN < error) {
            field.rg += step;
            p -= phase * step * pixel;
            q += (1.0 - phase) * step * pixel;
            a = ca;
            b = cb;
            error = next;
        }
    }
#endif
    vec4 foreground = vec4(0.0);
#ifdef LONG_PAIR
    vec4 layer = texture2D(front, uv);
    if (layer.a > 0.025 && layer.b > 0.025) {
        vec2 v = readVec((layer.rg * 255.0 - 128.0) / layer.b);
        if (phase != 0.5) {
            layer = texture2D(front, uv + (0.5 - phase) * v * pixel);
            v = readVec((layer.rg * 255.0 - 128.0) / max(0.025, layer.b));
        }
        vec2 fp = uv - phase * v * pixel, fq = uv + (1.0 - phase) * v * pixel;
        vec3 fa = texture2D(older, fp).rgb, fb = texture2D(newer, fq).rgb;
        vec2 back = field.rg * pixel;
        float ca = diff(fa, texture2D(newer, fp + back).rgb), cb = diff(fb, texture2D(older, fq - back).rgb);
        float cut = clamp(0.62 + 0.18 * (ca - cb) / (0.045 + ca + cb), 0.36, 0.78);
        float w = mix(phase, smoothstep(cut - 0.085, cut + 0.085, phase), smoothstep(0.014, 0.070, diff(fa, fb)));
        float cover = layer.a * mix(0.44, 1.0, smoothstep(0.007, 0.047, mix(ca, cb, w)));
        float shared = min(ca, cb) - 1.2 * diff(fa, fb);
        cover = max(cover, smoothstep(0.04, 0.75, layer.a) * smoothstep(0.008, 0.080, shared));
        vec2 margin = 0.5 * pixel;
        bool left_ok = all(greaterThanEqual(fp, margin)) && all(lessThanEqual(fp, 1.0 - margin));
        bool right_ok = all(greaterThanEqual(fq, margin)) && all(lessThanEqual(fq, 1.0 - margin));
        if (!left_ok || !right_ok) {
            if (left_ok != right_ok) w = right_ok ? 1.0 : 0.0;
            else cover = 0.0;
        }
        vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
        if (diff(ra, rb) < 0.008) {
            // An edge that also matches its stationary neighbours can belong to an on-screen control.
            vec2 dx = vec2(3.0, 1.0) * pixel, dy = vec2(-1.0, 3.0) * pixel;
            vec3 ax = texture2D(older, uv + dx).rgb, bx = texture2D(newer, uv + dx).rgb;
            vec3 ay = texture2D(older, uv + dy).rgb, by = texture2D(newer, uv + dy).rgb;
            float still = max(diff(ra, ax) * (1.0 - smoothstep(0.004, 0.018, diff(ax, bx))),
                              diff(ra, ay) * (1.0 - smoothstep(0.004, 0.018, diff(ay, by))));
            cover *= 1.0 - smoothstep(0.006, 0.045, still);
        }
        foreground = vec4(mix(fa, fb, w), cover);
    }
#endif
    if (direct) {
        mediump vec3 delta = abs(a - b);
        mediump vec3 rgb = max(max(delta.r, delta.g), delta.b) < 0.002 ? a : mix(a, b, phase);
        return compose(rgb, foreground);
    }
    mediump vec3 rawA = texture2D(older, uv).rgb, rawB = texture2D(newer, uv).rgb;
    mediump vec3 delta = abs(rawA - rawB);
    if (max(max(delta.r, delta.g), delta.b) < 0.002) {
        // A stationary overlay and a facade moving by one window spacing can agree at the same pixel.
        bool crossing = error < 0.05 && min(diff(a, rawA), diff(b, rawB)) > 0.03;
        vec2 span = field.rg * pixel;
        if (!crossing || (max(diff(texture2D(newer, p).rgb, rawB), diff(texture2D(older, q).rgb, rawA)) > 0.04 &&
                max(diff(texture2D(newer, uv + span).rgb, rawA), diff(texture2D(older, uv - span).rgb, rawB)) > 0.025)) {
            return compose(rawA, foreground);
        }
    } else {
        const mediump vec3 luma = vec3(0.25, 0.5, 0.25);
        mediump vec3 top = max(rawA, rawB);
        mediump float change = dot(delta, luma);
        mediump float warpY = dot(mix(a, b, phase), luma);
        if (max(max(top.r, top.g), top.b) < 0.38 && change < 0.08 && warpY > dot(top, luma) + 0.095) {
            // A dark silhouette can stay in place while its shading changes.
            // Check that following the estimated motion reveals brighter scenery in both directions.
            vec2 span = field.rg * pixel;
            mediump float fromA = dot(texture2D(newer, uv + span).rgb - rawA, luma);
            mediump float fromB = dot(texture2D(older, uv - span).rgb - rawB, luma);
            if (min(fromA, fromB) > change + 0.045 &&
                    min(diff(texture2D(newer, p).rgb, rawB), diff(texture2D(older, q).rgb, rawA)) > change + 0.018) {
                return compose(mix(rawA, rawB, phase), foreground);
            }
        }
    }
    if (error > 0.045) {
        // Adjacent tiles can follow different objects. Test their actual vectors at the silhouette.
        vec2 cell = floor(mid * grid);
        vec2 part = mid * grid - cell - 0.5;
        tryCell(cell, field, a, b, error);
        if (error > 0.045) {
            vec2 stepDir = abs(part.x) >= abs(part.y) ? vec2(sign(part.x), 0.0) : vec2(0.0, sign(part.y));
            tryCell(cell + stepDir, field, a, b, error);
        }
        mediump float still = dot(delta, vec3(0.25, 0.5, 0.25));
        if (still < 0.075 && still + 0.012 < error) {
            field.rg = vec2(0.0);
            field.ba = colorKey(0.5 * (rawA + rawB));
#ifdef LONG_PAIR
            field.a = 0.5;
#endif
            a = rawA;
            b = rawB;
            error = still;
        }
    }
    p = uv - phase * field.rg * pixel;
    q = uv + (1.0 - phase) * field.rg * pixel;
    vec2 margin = 0.5 * pixel;
    bool fromA = all(greaterThanEqual(p, margin)) && all(lessThanEqual(p, 1.0 - margin));
    bool fromB = all(greaterThanEqual(q, margin)) && all(lessThanEqual(q, 1.0 - margin));
    mediump float weight = phase;
    if (!fromA && !fromB) {
        a = rawA;
        b = rawB;
    } else if (fromA != fromB) {
        weight = fromB ? 1.0 : 0.0;
    } else if (error > 0.05) {
        // At occlusions favour the source that resembles the surface which supplied the vector.
#ifdef LONG_PAIR
        mediump float bias = abs(colorKey(b).x - field.b) - abs(colorKey(a).x - field.b) + 0.57 * (0.5 - field.a);
#else
        mediump float bias = dot(abs(colorKey(b) - field.ba) - abs(colorKey(a) - field.ba), vec2(1.0));
#endif
        mediump float cut = clamp(0.58 + 1.5 * bias, 0.16, 0.84);
        weight = mix(phase, smoothstep(cut - 0.12, cut + 0.12, phase), smoothstep(0.05, 0.18, error));
    }
    return compose(mix(a, b, weight), foreground);
}

#ifdef LONG_PAIR
uniform bool has_mask;
uniform sampler2D mixture, region, camera;

vec4 recover(vec3 base) {
    vec4 mass = texture2D(mixture, uv);
    if (mass.a < 0.012) return vec4(0.0);
    vec2 cam = motion(texture2D(camera, uv).rg), v = motion(texture2D(region, uv).rg);
    cam = motion(texture2D(camera, uv + (0.5 - phase) * cam * pixel).rg);
    v = motion(texture2D(region, uv + (0.5 - phase) * v * pixel).rg);
    vec2 p = uv - phase * v * pixel, q = uv + (1.0 - phase) * v * pixel;
    vec2 pa = uv - phase * cam * pixel, pb = uv + (1.0 - phase) * cam * pixel;
    vec3 a = texture2D(older, pa).rgb, b = texture2D(newer, pb).rgb;
    vec3 fa = texture2D(older, p).rgb, fb = texture2D(newer, q).rgb;
    vec3 raw_a = texture2D(older, uv).rgb, raw_b = texture2D(newer, uv).rgb;
    // Preserve stationary HUD edges when a neighbouring game pixel moves.
    if (diff(raw_a, raw_b) < 0.012) {
        vec2 dx = vec2(3.0, 1.0) * pixel, dy = vec2(-1.0, 3.0) * pixel;
        vec3 ax = texture2D(older, uv + dx).rgb, ay = texture2D(older, uv + dy).rgb;
        float ex = diff(ax, texture2D(newer, uv + dx).rgb);
        float ey = diff(ay, texture2D(newer, uv + dy).rgb);
        if (max(ex, ey) < 0.010) return vec4(mix(raw_a, raw_b, phase), 1.0);
        if (diff(base, raw_a) < 0.012 &&
            ((ex < 0.014 && diff(raw_a, ax) > 0.04) || (ey < 0.014 && diff(raw_a, ay) > 0.04)))
            return vec4(0.0);
    }
    float alpha = clamp(mass.b / mass.a, 0.0, 1.0);
    float bg_mix = clamp(mass.r / max(1.0 / 255.0, mass.a - mass.b), 0.0, 1.0);
    float fg_mix = clamp(mass.g / max(1.0 / 255.0, mass.b), 0.0, 1.0);
    float bg_err = diff(a, b), fg_err = diff(fa, fb);
    if (alpha > 0.035 && alpha < 0.965) {
        float ea = diff(fa, texture2D(newer, p + cam * pixel).rgb);
        float eb = diff(fb, texture2D(older, q - cam * pixel).rgb);
        float fit = (min(ea, eb) - fg_err) / (0.025 + min(ea, eb) + fg_err);
        alpha += (2.0 * smoothstep(-0.24, 0.34, fit) - 1.0) * min(alpha, 1.0 - alpha) * 0.96;
        fg_mix += min(fg_mix, 1.0 - fg_mix) * (eb - ea) / (0.05 + ea + eb);
    }
    bg_mix = mix(bg_mix, smoothstep(0.29, 0.71, bg_mix), smoothstep(0.018, 0.08, bg_err));
    vec3 rgb = mix(mix(a, b, bg_mix), mix(fa, fb, fg_mix), alpha);
    float trust = smoothstep(0.16, 0.81, mass.a);
    trust *= 1.0 - alpha * smoothstep(0.024, 0.14, fg_err);

    // Agreement between the two real observations survives a low-confidence neighbouring cell.
    float both = 1.0 - smoothstep(0.015, 0.062, bg_err);
    float from_bg = min(diff(base, a), diff(base, b));
    float clear = both * smoothstep(0.014, 0.085, min(fg_err, from_bg) - bg_err);
    trust = max(trust, (1.0 - smoothstep(0.025, 0.22, alpha)) * clear * smoothstep(0.012, 0.11, mass.a));
    if (alpha > 0.65 && fg_err < 0.085) {
        float from_fg = min(diff(base, fa), diff(base, fb));
        float crossed = smoothstep(0.008, 0.070, from_fg - from_bg);
        float front_ok = (1.0 - smoothstep(0.018, 0.085, fg_err)) * smoothstep(0.65, 0.94, alpha);
        trust = max(trust, crossed * front_ok * smoothstep(0.025, 0.16, mass.a));
    }

    // Measure the source preference relative to the ordinary blend at this output phase.
    bool use_b = bg_mix > phase;
    float pick = abs(bg_mix - phase) / max(1.0 / 255.0, use_b ? 1.0 - phase : phase);
    if (alpha < 0.14 && pick > 0.52) {
        vec2 occ = vec2(texture2D(region, pa).b, texture2D(region, pb).a);
        float reveal = use_b ? occ.x - occ.y : occ.y - occ.x;
        float visible = smoothstep(0.045, 0.18, reveal) * smoothstep(0.022, 0.12, bg_err);
        vec3 seen_rgb = use_b ? b : a, hidden_rgb = use_b ? a : b;
        float tint = diff(base, seen_rgb) - diff(base, hidden_rgb);
        visible *= smoothstep(-0.016, 0.045, tint);
        float uncover = (1.0 - smoothstep(0.025, 0.14, alpha)) * smoothstep(0.52, 0.92, pick);
        trust = max(trust, uncover * visible * smoothstep(0.035, 0.17, mass.a));
    }
    return vec4(rgb, trust);
}
#endif

void main() {
    vec4 base = shade();
#ifdef LONG_PAIR
    if (has_mask) {
        vec4 layer = recover(base.rgb);
        base.rgb = mix(base.rgb, layer.rgb, layer.a);
    }
#endif
    gl_FragColor = base;
}
