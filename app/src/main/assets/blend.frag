varying vec2 uv;
uniform vec2 pixel;
uniform float phase;
uniform sampler2D older, newer, field, region, matte, camera;
uniform sampler2D front;

vec2 unpack(vec2 rg) { return readVec(255.0 * rg - 128.0); }
float diff(vec3 a, vec3 b) { return dot(abs(a - b), vec3(0.25, 0.5, 0.25)); }

vec2 center(sampler2D map, vec2 v) {
    if (phase == 0.5) return v;
    return unpack(texture2D(map, uv + (0.5 - phase) * v * pixel).rg);
}

bool outside(vec2 a, vec2 b) {
    return any(lessThan(min(a, b), 0.5 * pixel)) || any(greaterThan(max(a, b), 1.0 - 0.5 * pixel));
}

vec2 front_v(vec4 layer) {
    return readVec((255.0 * layer.rg - 128.0) / max(0.025, layer.b));
}

vec4 cross_fg(vec2 cam) {
    vec4 layer = texture2D(front, uv);
    if (layer.a < 0.12 || layer.b < 0.025) return vec4(0.0);
    if (phase != 0.5) layer = texture2D(front, uv + (0.5 - phase) * front_v(layer) * pixel);
    vec2 v = front_v(layer);
    if (layer.a < 0.12 || length(v - cam) < 3.0) return vec4(0.0);
    vec2 p = uv - phase * v * pixel, q = uv + (1.0 - phase) * v * pixel;
    vec2 fg = vec2(texture2D(matte, p).r, texture2D(matte, q).g);
    if (outside(p, p)) fg.x = 0.0;
    if (outside(q, q)) fg.y = 0.0;
    vec2 a = uv - phase * cam * pixel, b = uv + (1.0 - phase) * cam * pixel;
    vec2 occ = vec2(texture2D(matte, a).r, texture2D(matte, b).g);
    float cover = smoothstep(0.13, 0.65, mix(min(fg.x, fg.y), max(fg.x, fg.y), 0.55));
    float bg = clamp(phase + 0.95 * (occ.x - occ.y), 0.0, 1.0);
    float pick = clamp(phase + 0.95 * (fg.y - fg.x), 0.0, 1.0);
    float trust = layer.a * smoothstep(0.18, 0.72, max(max(fg.x, fg.y), abs(occ.x - occ.y)));
    return trust * vec4((1.0 - cover) * bg, cover * pick, cover, 1.0);
}

vec4 weights() {
    vec2 cam = unpack(texture2D(camera, uv).rg);
    float speed = length(cam);
    if (speed <= 14.0) return cross_fg(cam);
    if (speed < 24.0) return vec4(0.0);
    cam = center(camera, cam);
    vec2 p = uv - phase * cam * pixel, q = uv + (1.0 - phase) * cam * pixel;
    vec2 move = center(region, unpack(texture2D(region, uv).rg));
    vec2 fp = uv - phase * move * pixel, fq = uv + (1.0 - phase) * move * pixel;
    if (outside(p, q) || outside(fp, fq)) return vec4(0.0);

    vec2 support = vec2(texture2D(region, fp).b, texture2D(region, fq).a);
    vec4 rp = texture2D(region, p), rq = texture2D(region, q);
    vec2 other = vec2(texture2D(region, p + unpack(rp.rg) * pixel).a,
                      texture2D(region, q - unpack(rq.rg) * pixel).b);
    vec2 near_fg = min(vec2(rp.b, rq.a), other);
    float common = min(support.x, support.y);
    float zone = max(common, max(near_fg.x, near_fg.y));
    if (max(zone, max(rp.b, rq.a)) < 0.075) return vec4(0.0);

    vec2 mask = vec2(texture2D(matte, fp).r, texture2D(matte, fq).g);
    vec2 hidden = vec2(texture2D(matte, p).b, texture2D(matte, q).a) + 0.75 * near_fg;
    vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    vec3 fa = texture2D(older, fp).rgb, fb = texture2D(newer, fq).rgb;
    float gap = diff(fa, fb), contrast = diff(a, b);
    float delta = hidden.x - hidden.y;
    float seen = smoothstep(-0.034, 0.034, delta + 0.05 * (2.0 * phase - 1.0));
    float bg_mix = mix(phase, seen, max(smoothstep(0.045, 0.19, abs(delta)), smoothstep(0.011, 0.058, contrast)));

    vec2 reveal = vec2(diff(fa, texture2D(newer, fp + cam * pixel).rgb),
                       diff(fb, texture2D(older, fq - cam * pixel).rgb));
    float base = min(reveal.x, reveal.y), low = min(mask.x, mask.y), high = max(mask.x, mask.y);
    float cover = smoothstep(0.17, 0.59, mix(low, high, 0.3)) * smoothstep(0.060, 0.25, common);
    cover = max(cover, (1.0 - smoothstep(0.024, 0.092, gap)) * smoothstep(0.10, 0.28, common * (0.2 + low)));
    float agree = (base - gap) / (0.035 + base + gap);
    cover = max(cover, smoothstep(0.02, 0.30, common) * smoothstep(-0.02, 0.30, agree) * smoothstep(0.015, 0.07, base));

    // A partly exposed source contains background colour at the foreground coordinate.
    vec2 valid = mask * support * (0.30 + 0.70 * smoothstep(vec2(0.008), vec2(0.06), reveal));
    float total = mix(valid.x, valid.y, phase);
    float ratio = total > 0.002 ? phase * valid.y / total : phase;
    float fg_mix = mix(phase, smoothstep(0.35, 0.65, ratio),
                       max(smoothstep(0.020, 0.16, abs(valid.x - valid.y)), smoothstep(0.019, 0.12, gap)));
    cover *= smoothstep(0.004, 0.022, max(reveal.x, reveal.y));
    cover = smoothstep(0.21, 0.71, cover) * smoothstep(0.020, 0.092, mix(valid.x, valid.y, fg_mix));

    vec2 v = center(field, unpack(texture2D(field, uv).rg));
    vec2 pa = uv - phase * v * pixel, pb = uv + (1.0 - phase) * v * pixel;
    vec2 dx = vec2(4.0, 1.0) * pixel, dy = vec2(-1.0, 4.0) * pixel;
    float fit = 0.50 * diff(texture2D(older, pa).rgb, texture2D(newer, pb).rgb)
              + 0.25 * (diff(texture2D(older, pa + dx).rgb, texture2D(newer, pb + dx).rgb)
                      + diff(texture2D(older, pa + dy).rgb, texture2D(newer, pb + dy).rgb));
    float object = smoothstep(0.14, 0.46, common) * smoothstep(0.08, 0.46, low);
    float exposed = smoothstep(0.09, 0.39, abs(delta)) * smoothstep(0.12, 0.38, max(near_fg.x, near_fg.y));
    float error = smoothstep(0.004, 0.045, fit + 0.32 * clamp(fit - gap, 0.0, 0.2));
    float split = smoothstep(2.0, 12.0, length(v - cam)) * smoothstep(0.016, 0.08, contrast);
    float pan_gain = smoothstep(24.0, 48.0, speed);
    float gain = smoothstep(0.12, 0.35, zone) * pan_gain
               * max(object, exposed) * (0.30 + 0.70 * max(error, split));

    // A background patch can be visible in both images even when the local flow follows the silhouette.
    float aligned = 0.5 * contrast
                  + 0.25 * (diff(texture2D(older, p + dx).rgb, texture2D(newer, q + dx).rgb)
                          + diff(texture2D(older, p + dy).rgb, texture2D(newer, q + dy).rgb));
    float known = (1.0 - smoothstep(0.018, 0.080, aligned)) * smoothstep(0.014, 0.075, gap - aligned);
    float back = known * (1.0 - smoothstep(0.06, 0.45, cover))
               * smoothstep(0.075, 0.21, max(rp.b, rq.a)) * pan_gain;
    gain = max(gain, back);
    // Bilinear filtering must preserve each surface's source weights through empty neighbouring cells.
    return gain * vec4((1.0 - cover) * bg_mix, cover * fg_mix, cover, 1.0);
}

void main() { gl_FragColor = weights(); }
