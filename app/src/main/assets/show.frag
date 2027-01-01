varying vec2 uv;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D flow;
uniform vec2 texel;
#ifdef LONG_PAIR
uniform sampler2D front;
uniform highp sampler2D pose;
#endif
#ifdef DIRECT_OUT
const bool guide_out = false;
#elif defined(LONG_PAIR) || defined(SHORT_MAP)
uniform bool guide_out;
#endif
uniform vec2 pixel;
uniform vec2 grid;
uniform float phase;

mediump float diff(mediump vec3 a, mediump vec3 b) {
    return dot(abs(a - b), vec3(0.25, 0.5, 0.25));
}

vec2 motion(vec2 rg) {
    vec2 code = rg * 255.0 - 128.0;
    return readVec(code);
}

void tryCell(vec2 cell, inout vec4 field, inout mediump vec3 a, inout mediump vec3 b, inout mediump float error) {
    vec4 sampleVec = texture2D(flow, (cell + 0.5) / grid);
    vec2 cand = motion(sampleVec.rg);
    if (all(lessThan(abs(cand - field.rg), vec2(0.5)))) return;
    vec2 p = uv - phase * cand * pixel, q = uv + (1.0 - phase) * cand * pixel;
    if (any(lessThan(min(p, q), 0.5 * texel)) || any(greaterThan(max(p, q), 1.0 - 0.5 * texel))) return;
    mediump vec3 ca = texture2D(older, p).rgb;
    mediump vec3 cb = texture2D(newer, q).rgb;
    mediump float cost = diff(ca, cb);
    if (cost + 0.008 < error) {
        // An isolated color match can pull a thin foreground feature onto the background behind it.
        vec2 dx = vec2(2.0, 1.0) * pixel, dy = vec2(-1.0, 2.0) * pixel;
        float patch = diff(texture2D(older, p + dx).rgb, texture2D(newer, q + dx).rgb)
                    + diff(texture2D(older, p + dy).rgb, texture2D(newer, q + dy).rgb);
        if (0.5 * patch > error + 0.018) return;
        field = vec4(cand, sampleVec.ba);
        a = ca;
        b = cb;
        error = cost;
    }
}

#ifdef PAIR_VIEW
varying float pan_view;
vec2 local_v;
#endif

vec4 compose(mediump vec3 rgb, mediump vec4 layer, float model, float weight, float fg_mix, vec2 move) {
#ifdef LONG_PAIR
#ifdef PAIR_VIEW
    local_v = move;
#endif
    // Five-bit source weights share the guide alpha channel with the dominant motion model.
    if (layer.a > 0.80) {
        model = front_id;
        weight = fg_mix;
    } else if (layer.a > 0.12) {
        model = mixed_id;
    }
    float code = (32.0 * model + floor(31.0 * weight + 0.5)) / 255.0;
    return vec4(mix(rgb, layer.rgb, layer.a), guide_out ? code : 1.0);
#else
#ifdef SHORT_MAP
    if (guide_out) return pack_map(move, weight);
#endif
    return vec4(rgb, 1.0);
#endif
}

vec4 shade(mediump vec3 rawA, mediump vec3 rawB, out bool swept) {
    float model = flow_id, fg_mix = phase;
    swept = false;
    // The flow field is centered halfway between the two real frames.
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
    vec2 pivot = uv;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    mediump float error = diff(a, b);
#ifdef LONG_PAIR
    // At depth boundaries, the filtered tile field can fall between the foreground and the camera motion.
    vec2 map_uv = vec2(0.5 * clamp(uv.x, 0.5 / 48.0, 1.0 - 0.5 / 48.0), uv.y);
    vec2 turn = pose_uv(pose, map_uv);
    if (length(turn / pixel) > 8.0) {
        vec2 bend = pose_uv(pose, map_uv + vec2(0.5, 0.0));
        vec2 cp = uv + bend - phase * turn, cq = uv + bend + (1.0 - phase) * turn;
        mediump vec3 ca = texture2D(older, cp).rgb, cb = texture2D(newer, cq).rgb;
        mediump float gap = diff(ca, cb);
        bool same = length(turn / pixel - field.rg) < 1.5 + 0.035 * length(field.rg);
        if ((gap + 0.003 < error || (same && gap < 0.027)) && all(greaterThanEqual(min(cp, cq), 0.5 * texel)) &&
                all(lessThanEqual(max(cp, cq), 1.0 - 0.5 * texel))) {
            vec2 x = vec2(3.0, 1.0) * pixel, y = vec2(-1.0, 3.0) * pixel;
            float patch = diff(texture2D(older, cp + x).rgb, texture2D(newer, cq + x).rgb)
                        + diff(texture2D(older, cp + y).rgb, texture2D(newer, cq + y).rgb);
            if (gap + 0.5 * patch < (same ? 0.044 : 0.025) + error) {
                p = cp;
                q = cq;
                a = ca;
                b = cb;
                pivot += bend;
                mid = uv + bend + (0.5 - phase) * turn;
                field = vec4(turn / pixel, colorKey(mix(ca, cb, phase)));
                model = pose_id;
                direct = false;
                error = gap;
            }
        }
    }
#endif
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
    // Adreno evaluates derivatives in the texture pipe. Group them into one instruction per axis.
    vec3 dx = dFdx(vec3(ya, yb, uv.x)), dy = dFdy(vec3(ya, yb, uv.y));
    mediump vec2 ga = vec2(dx.x, dy.x), gb = vec2(dx.y, dy.y);
    vec2 units = vec2(dx.z, dy.z) / pixel;
#ifdef LONG_PAIR
    vec2 edge_grad = (ga * gb) / (units * units);
    vec2 edge_vec = field.rg;
    vec2 edge_dir = edge_grad.x > edge_grad.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
#endif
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
        float gap = diff(fa, fb);
        float cut = clamp(0.62 + 0.18 * (ca - cb) / (0.045 + ca + cb), 0.36, 0.78);
        float w = mix(phase, smoothstep(cut - 0.085, cut + 0.085, phase), smoothstep(0.014, 0.070, gap));
        // A filtered foreground cell can overlap revealed scenery. Limit coverage to the evidence at this pixel.
        float shared = min(ca, cb) - 1.2 * gap;
        float both = smoothstep(0.006, 0.065, shared);
        float fit = smoothstep(-0.015, 0.075, error - gap);
        float one = abs(2.0 * w - 1.0) * smoothstep(0.012, 0.10, mix(ca, cb, w) - gap * min(w, 1.0 - w));
        float cover = layer.a * max(both, one * mix(0.24, 1.0, fit));
        cover = max(cover, smoothstep(0.04, 0.75, layer.a) * smoothstep(0.008, 0.080, shared));
        if (length(turn / pixel) < 8.0 && layer.a > 0.22 && gap < 0.060) {
            vec3 da = fa - texture2D(newer, fp).rgb, db = fb - texture2D(older, fq).rgb;
            float reveal = dot(abs(da) + abs(db) - abs(da - db), vec3(0.125, 0.25, 0.125));
            if (reveal > 0.035 + 1.5 * gap) {
                cover = max(cover, smoothstep(0.22, 0.65, layer.a) * smoothstep(0.025, 0.10, reveal - gap));
                swept = cover > 0.65;
            }
        }
        vec2 margin = 0.5 * texel;
        bool left_ok = all(greaterThanEqual(fp, margin)) && all(lessThanEqual(fp, 1.0 - margin));
        bool right_ok = all(greaterThanEqual(fq, margin)) && all(lessThanEqual(fq, 1.0 - margin));
        if (!left_ok || !right_ok) {
            swept = false;
            if (left_ok != right_ok) {
                w = right_ok ? 1.0 : 0.0;
            } else {
                cover = 0.0;
            }
        }
        if (!swept && diff(rawA, rawB) < 0.008) {
            // An edge that also matches its stationary neighbors can belong to an on-screen control.
            vec2 dx = vec2(3.0, 1.0) * pixel, dy = vec2(-1.0, 3.0) * pixel;
            vec3 ax = texture2D(older, uv + dx).rgb, bx = texture2D(newer, uv + dx).rgb;
            vec3 ay = texture2D(older, uv + dy).rgb, by = texture2D(newer, uv + dy).rgb;
            float still = max(diff(rawA, ax) * (1.0 - smoothstep(0.004, 0.018, diff(ax, bx))),
                              diff(rawA, ay) * (1.0 - smoothstep(0.004, 0.018, diff(ay, by))));
            cover *= 1.0 - smoothstep(0.006, 0.045, still);
        }
        foreground = vec4(mix(fa, fb, w), cover);
        fg_mix = w;
    }
#endif
    if (!direct && error < 0.052 && diff(rawA, rawB) < 0.012 &&
        min(diff(a, rawA), diff(b, rawB)) > 0.055 && length(field.rg) > 2.0) {
        // The same background can be visible in both captures while an object crosses it between them.
        mediump vec3 da = a - texture2D(newer, p).rgb, db = b - texture2D(older, q).rgb;
        float reveal = dot(abs(da) + abs(db) - abs(da - db), vec3(0.125, 0.25, 0.125));
        if (reveal > 0.052 + 1.5 * error) {
            vec2 dx = vec2(2.0, 1.0) * pixel, dy = vec2(-1.0, 2.0) * pixel;
            float gap = diff(texture2D(older, p + dx).rgb, texture2D(newer, q + dx).rgb)
                      + diff(texture2D(older, p + dy).rgb, texture2D(newer, q + dy).rgb);
            swept = swept || 0.5 * gap < min(0.065, 0.38 * reveal);
        }
    }
    if (direct) {
        mediump vec3 delta = abs(a - b);
        mediump vec3 rgb = max(max(delta.r, delta.g), delta.b) < 0.002 ? a : mix(a, b, phase);
        return compose(rgb, foreground, fixed_id, phase, fg_mix, vec2(0.0));
    }
    mediump vec3 delta = abs(rawA - rawB);
    if (!swept && max(max(delta.r, delta.g), delta.b) < 0.002) {
        // A stationary overlay and a repeating pattern that moved by one period can agree at the same pixel.
        bool crossing = error < 0.05 && min(diff(a, rawA), diff(b, rawB)) > 0.03;
        vec2 span = field.rg * pixel;
        if (!crossing || (max(diff(texture2D(newer, p).rgb, rawB), diff(texture2D(older, q).rgb, rawA)) > 0.04 &&
                max(diff(texture2D(newer, uv + span).rgb, rawA), diff(texture2D(older, uv - span).rgb, rawB)) > 0.025)) {
            return compose(rawA, foreground, fixed_id, 0.0, fg_mix, vec2(0.0));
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
                return compose(mix(rawA, rawB, phase), foreground, fixed_id, phase, fg_mix, vec2(0.0));
            }
        }
    }
    if (error > 0.045) {
        // Adjacent tiles can follow different objects. Test their actual vectors at the silhouette.
        vec2 start = field.rg, cell = floor(mid * grid);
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
            a = rawA;
            b = rawB;
            error = still;
        }
        if (any(notEqual(field.rg, start))) {
            pivot = uv;
            model = all(equal(field.rg, vec2(0.0))) ? fixed_id : mixed_id;
        }
    }
    p = pivot - phase * field.rg * pixel;
    q = pivot + (1.0 - phase) * field.rg * pixel;
    vec2 margin = 0.5 * texel;
    bool fromA = all(greaterThanEqual(p, margin)) && all(lessThanEqual(p, 1.0 - margin));
    bool fromB = all(greaterThanEqual(q, margin)) && all(lessThanEqual(q, 1.0 - margin));
    mediump float weight = phase;
    if (!fromA && !fromB) {
        a = rawA;
        b = rawB;
    } else if (fromA != fromB) {
        weight = fromB ? 1.0 : 0.0;
    } else if (error > 0.05) {
        // At occlusions, favor the source that resembles the surface which supplied the vector.
        mediump float bias = dot(abs(colorKey(b) - field.ba) - abs(colorKey(a) - field.ba), vec2(1.0));
        mediump float cut = clamp(0.58 + 1.5 * bias, 0.16, 0.84);
        weight = mix(phase, smoothstep(cut - 0.12, cut + 0.12, phase), smoothstep(0.05, 0.18, error));
    }
#if defined(LONG_PAIR) && defined(GL_OES_standard_derivatives)
    // A neighboring motion vector can belong to a surface with a different edge direction.
    if (fromA && fromB && error < 0.075 && max(edge_grad.x, edge_grad.y) > 0.0016 &&
        all(lessThan(abs(field.rg - edge_vec), vec2(1.0)))) {
        mediump vec3 ca = edge_rgb(older, p, texel, edge_dir, a), cb = edge_rgb(newer, q, texel, edge_dir, b);
        mediump float trust = 1.0 - smoothstep(0.005, 0.046, diff(ca, cb) - error);
        a = mix(a, ca, trust);
        b = mix(b, cb, trust);
    }
#endif
    return compose(mix(a, b, weight), foreground, model, weight, fg_mix, fromA || fromB ? field.rg : vec2(0.0));
}

#ifdef LONG_PAIR
uniform bool has_mask;
uniform sampler2D mixture, region, camera;

vec4 recover(vec3 base, mediump vec3 raw_a, mediump vec3 raw_b, vec4 mass, bool covered) {
    // Preserve stationary HUD edges when a neighboring game pixel moves.
    if (!covered && diff(raw_a, raw_b) < 0.012) {
        vec2 dx = vec2(3.0, 1.0) * pixel, dy = vec2(-1.0, 3.0) * pixel;
        vec3 ax = texture2D(older, uv + dx).rgb, ay = texture2D(older, uv + dy).rgb;
        float ex = diff(ax, texture2D(newer, uv + dx).rgb);
        float ey = diff(ay, texture2D(newer, uv + dy).rgb);
        if (max(ex, ey) < 0.010) return vec4(mix(raw_a, raw_b, phase), 1.0);
        if (diff(base, raw_a) < 0.012 &&
            ((ex < 0.014 && diff(raw_a, ax) > 0.04) || (ey < 0.014 && diff(raw_a, ay) > 0.04)))
            return vec4(0.0);
    }
    vec2 cam = motion(texture2D(camera, uv).rg);
    bool local = length(cam) <= 14.0;
    vec2 v;
    if (local) {
        vec4 layer = texture2D(front, uv);
        v = readVec((layer.rg * 255.0 - 128.0) / max(layer.b, 0.025));
        if (phase != 0.5) {
            layer = texture2D(front, uv + (0.5 - phase) * v * pixel);
            v = readVec((layer.rg * 255.0 - 128.0) / max(layer.b, 0.025));
        }
    } else {
        v = motion(texture2D(region, uv).rg);
        if (phase != 0.5) v = motion(texture2D(region, uv + (0.5 - phase) * v * pixel).rg);
    }
    if (phase != 0.5) cam = motion(texture2D(camera, uv + (0.5 - phase) * cam * pixel).rg);
    vec2 p = uv - phase * v * pixel, q = uv + (1.0 - phase) * v * pixel;
    vec2 pa = uv - phase * cam * pixel, pb = uv + (1.0 - phase) * cam * pixel;
    vec3 a = texture2D(older, pa).rgb, b = texture2D(newer, pb).rgb;
    vec3 fa = texture2D(older, p).rgb, fb = texture2D(newer, q).rgb;
    float alpha = clamp(mass.b / mass.a, 0.0, 1.0);
    float bg_mix = clamp(mass.r / max(1.0 / 255.0, mass.a - mass.b), 0.0, 1.0);
    float fg_mix = clamp(mass.g / max(1.0 / 255.0, mass.b), 0.0, 1.0);
    if (local) {
        vec3 rgb = mix(mix(a, b, bg_mix), mix(fa, fb, fg_mix), alpha);
        return vec4(rgb, smoothstep(0.10, 0.84, mass.a));
    }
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

    // Agreement between the two real observations survives a low-confidence neighboring cell.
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

#ifdef LONG_PAIR
struct Fit {
    vec2 move;
    vec3 gap;
    float model, weight, cost;
};

#ifdef PACK_GUIDE
vec4 fixed_tag(float weight) {
    return vec4(vec3(128.0 / 255.0), weight == 0.0 ? 0.0 : 1.0);
}
#endif

void fit_rgb(vec3 target, vec3 a, vec3 b, vec2 move, float model, float steps, inout Fit fit) {
    vec3 delta = b - a;
    float w = clamp(dot(target - a, delta) / max(0.0001, dot(delta, delta)), 0.0, 1.0);
    w = floor(w * steps + 0.5) / steps;
    vec3 gap = target - mix(a, b, w);
    float err = dot(abs(gap), vec3(0.25, 0.5, 0.25)) + 0.065 * diff(a, b);
    if (err < fit.cost) fit = Fit(move, gap, model, w, err);
}

vec4 encode_rgb(vec4 base, vec3 raw_a, vec3 raw_b) {
    float code = floor(255.0 * base.a + 0.5);
    float model = floor(code / 32.0), w = mod(code, 32.0) / 31.0;
    vec4 at = guide_uv(flow, front, pose, uv, pixel, phase, model);
    vec3 a = texture2D(older, at.xy).rgb, b = texture2D(newer, at.zw).rgb;
    vec3 gap = base.rgb - mix(a, b, w);
    Fit fit = Fit((at.zw - at.xy) / pixel, gap, model, w,
                  dot(abs(gap), vec3(0.25, 0.5, 0.25)) + 0.065 * diff(a, b));
#ifdef PAIR_VIEW
    bool pan = pan_view > 0.5;
#else
    const bool pan = false;
#endif
    float steps = pan ? 127.0 : 31.0;
    if (model == mixed_id || fit.cost > (pan ? 0.012 : 0.035)) {
        if (model == mixed_id) {
            model = flow_id;
            fit.model = flow_id;
        }
        if (!pan) fit_rgb(base.rgb, a, b, fit.move, model, steps, fit);
        fit_rgb(base.rgb, raw_a, raw_b, vec2(0.0), fixed_id, steps, fit);
#ifdef PAIR_VIEW
        if (pan) {
            vec2 half_uv = 0.5 * local_v * pixel;
            fit_rgb(base.rgb, texture2D(older, uv - half_uv).rgb, texture2D(newer, uv + half_uv).rgb,
                    local_v, flow_id, steps, fit);
        }
#endif
        if (fit.cost > (pan ? 0.012 : 0.025) && model != pose_id) {
            at = guide_uv(flow, front, pose, uv, pixel, phase, pose_id);
            fit_rgb(base.rgb, texture2D(older, at.xy).rgb, texture2D(newer, at.zw).rgb,
                    (at.zw - at.xy) / pixel, pose_id, steps, fit);
        }
        if (fit.cost > (pan ? 0.015 : 0.025) && model != front_id && texture2D(front, uv).a > 0.08) {
            at = guide_uv(flow, front, pose, uv, pixel, phase, front_id);
            fit_rgb(base.rgb, texture2D(older, at.xy).rgb, texture2D(newer, at.zw).rgb,
                    (at.zw - at.xy) / pixel, front_id, steps, fit);
        }
    }
#ifdef PAIR_VIEW
    if (pan) {
        // Two signed 12-bit axes retain quarter-pixel motion on the analysis grid.
        vec2 bits = floor(clamp(2048.0 + 4.0 * fit.move, 0.0, 4095.0) + 0.5);
        return vec4(floor(bits / 16.0), floor(127.0 * fit.weight + 0.5) + (fit.model == pose_id ? 128.0 : 0.0),
                    dot(mod(bits, 16.0), vec2(16.0, 1.0))) / 255.0;
    }
#endif
#ifdef PACK_GUIDE
    const float literal = 224.0 / 255.0;
#else
    const float literal = 1.0;
#endif
    if (fit.cost > 0.032) return vec4(base.rgb, literal);
    code = 32.0 * fit.model + floor(31.0 * fit.weight + 0.5);
#ifdef PACK_GUIDE
    // Both endpoint tags have a neutral RGBA8 residual. Leave a margin at the rounding boundary.
    if ((code == 0.0 || code == floor(31.0 * phase + 0.5)) && all(lessThan(abs(127.0 * fit.gap), vec3(0.45))))
        return fixed_tag(code);
    code += 32.0;
#endif
    return vec4((128.0 + 127.0 * fit.gap) / 255.0, code / 255.0);
}
#endif

#ifdef ZERO_FLOW
uniform sampler2D zero_map;
uniform vec2 guide_px;
#endif

void main() {
#ifdef ZERO_FLOW
    // Every lane in a derivative quad takes the same path. The guide is finer than the motion field.
    vec2 center = (2.0 * floor(gl_FragCoord.xy * 0.5) + 1.0) * guide_px;
    if (texture2D(zero_map, center).r > 0.5) {
        gl_FragColor = pack_map(vec2(0.0), phase);
        return;
    }
#endif
    mediump vec3 raw_a = texture2D(older, uv).rgb, raw_b = texture2D(newer, uv).rgb;
    bool swept;
    vec4 base = shade(raw_a, raw_b, swept);
#ifdef LONG_PAIR
    vec4 mass = has_mask && !swept ? texture2D(mixture, uv) : vec4(0.0);
    float fixed_w = floor(31.0 * phase + 0.5);
    if (guide_out && mass.a < 0.012 && base.a == fixed_w / 255.0) {
        float w = fixed_w / 31.0;
        vec3 center = mix(texture2D(older, uv).rgb, texture2D(newer, uv).rgb, w);
        vec3 held = mix(raw_a, raw_b, phase);
        // Either stroke decision fits the fixed model and rounds to the same RGBA8 residual.
        vec3 gap = max(abs(base.rgb - center), abs(held - center));
        if (all(lessThan(gap, vec3(0.0015))) && diff(raw_a, raw_b) < 0.060) {
#ifdef PAIR_VIEW
            if (pan_view > 0.5) {
                gl_FragColor = vec4(128.0, 128.0, floor(127.0 * w + 0.5), 0.0) / 255.0;
                return;
            }
#endif
#ifdef PACK_GUIDE
            gl_FragColor = fixed_tag(fixed_w);
#else
            gl_FragColor = vec4(vec3(128.0), fixed_w) / 255.0;
#endif
            return;
        }
    }
    bool covered = mass.b > max(0.28, 0.78 * mass.a) && length(motion(texture2D(camera, uv).rg)) <= 14.0;
    if (fixed_rgb(older, newer, uv, texel, raw_a, raw_b, swept || covered)) {
        base = vec4(mix(raw_a, raw_b, phase), guide_out ? fixed_w / 255.0 : 1.0);
    } else if (mass.a >= 0.012) {
        vec4 layer = recover(base.rgb, raw_a, raw_b, mass, covered);
        base.rgb = mix(base.rgb, layer.rgb, layer.a);
        if (guide_out && layer.a > 0.12) base.a = (128.0 + fixed_w) / 255.0;
    }
    if (guide_out) base = encode_rgb(base, raw_a, raw_b);
#endif
    gl_FragColor = base;
}
