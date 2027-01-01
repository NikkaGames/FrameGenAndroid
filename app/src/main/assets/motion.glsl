#if __VERSION__ < 300 && defined(WARP_PASS) && defined(GL_OES_standard_derivatives)
#extension GL_OES_standard_derivatives : enable
#endif
precision highp float;

mediump vec2 colorKey(mediump vec3 rgb) {
    return vec2(dot(rgb, vec3(0.25, 0.5, 0.25)), 0.5 + 0.5 * (rgb.r - rgb.b));
}

#ifdef WARP_PASS
const float fixed_id = 0.0, flow_id = 1.0, pose_id = 2.0, front_id = 3.0, mixed_id = 4.0;
#endif

#ifdef LONG_PAIR
#if defined(WARP_PASS) && defined(GL_OES_standard_derivatives)
// The second difference of three bilinear samples gives the Catmull-Rom correction along one texel axis.
mediump vec3 edge_rgb(sampler2D src, vec2 at, vec2 texel, vec2 axis, mediump vec3 rgb) {
    float f = dot(fract(at / texel - 0.5), axis);
    vec2 step_uv = axis * texel;
    mediump vec3 sides = texture2D(src, at - step_uv).rgb + texture2D(src, at + step_uv).rgb;
    return clamp(rgb + 0.5 * f * (1.0 - f) * (2.0 * rgb - sides), 0.0, 1.0);
}
#endif

vec2 pose_uv(highp sampler2D map, vec2 at) {
    vec4 pair = texture2D(map, at) * 255.0;
    return (pair.rb * 256.0 + pair.ga - 32768.0) / 32768.0;
}

#ifdef WARP_PASS
// A persistent stroke can stay visible in front of a changing background.
bool fixed_rgb(sampler2D older, sampler2D newer, vec2 uv, vec2 texel, mediump vec3 a, mediump vec3 b, bool swept) {
    const mediump vec3 lum = vec3(0.25, 0.5, 0.25);
    mediump float stay = dot(abs(a - b), lum);
    if (stay >= 0.050) return false;
    vec2 x = vec2(2.0, 1.0) * texel, y = vec2(-1.0, 2.0) * texel;
    mediump vec3 ax = texture2D(older, uv + x).rgb, ay = texture2D(older, uv + y).rgb;
    mediump vec3 bx = texture2D(newer, uv + x).rgb, by = texture2D(newer, uv + y).rgb;
    mediump vec2 drift = vec2(dot(abs(ax - bx), lum), dot(abs(ay - by), lum));
    mediump vec2 edge = vec2(dot(abs(a - ax), lum), dot(abs(a - ay), lum));
    if (!swept && stay < 0.010) {
        mediump vec2 fit = edge - 5.0 * drift;
        float cut = 0.025 + 2.0 * stay;
        if ((drift.x < 0.009 && fit.x > cut) || (drift.y < 0.009 && fit.y > cut) ||
            (stay < 0.005 && max(drift.x, drift.y) < 0.006 && max(edge.x, edge.y) > 0.004)) return true;
    }
    if (swept) {
        mediump vec3 cx = a - ax, nx = b - bx, cy = a - ay, ny = b - by;
        mediump vec2 shared = 0.5 * vec2(dot(abs(cx) + abs(nx) - abs(cx - nx), lum),
                                         dot(abs(cy) + abs(ny) - abs(cy - ny), lum));
        if ((drift.x > 0.037 && shared.x > 0.060 + 2.0 * stay) ||
            (drift.y > 0.037 && shared.y > 0.060 + 2.0 * stay)) return true;
    }
    bool along_x = edge.x > edge.y;
    vec2 axis = along_x ? x : y;
    mediump vec3 left = a - texture2D(older, uv - axis).rgb, right = a - (along_x ? ax : ay);
    mediump vec3 next_l = b - texture2D(newer, uv - axis).rgb, next_r = b - (along_x ? bx : by);
    mediump vec3 low = min(min(left, right), min(next_l, next_r));
    mediump vec3 high = max(max(left, right), max(next_l, next_r));
    return dot(max(low, 0.0) + max(-high, 0.0), lum) > 0.060 + 2.0 * stay;
}

#endif

// Spend the most RGBA8 codes on short motions. Long camera moves still fit in one byte per axis.
vec2 readVec(vec2 code) {
    vec2 a = abs(code);
    return sign(code) * (0.5 * min(a, 48.0) + clamp(a - 48.0, 0.0, 32.0)
               + 2.0 * clamp(a - 80.0, 0.0, 20.0) + 4.0 * clamp(a - 100.0, 0.0, 12.0)
               + 8.0 * clamp(a - 112.0, 0.0, 8.0) + 24.0 * max(a - 120.0, 0.0));
}
#ifdef WARP_PASS
vec2 guide_v(sampler2D map, vec2 uv, vec2 pixel, float phase, bool weighted) {
    vec4 cell = texture2D(map, uv);
    vec2 v = readVec((255.0 * cell.rg - 128.0) / (weighted ? max(0.025, cell.b) : 1.0)) * pixel;
    if (phase == 0.5) return v;
    cell = texture2D(map, uv + (0.5 - phase) * v);
    return readVec((255.0 * cell.rg - 128.0) / (weighted ? max(0.025, cell.b) : 1.0)) * pixel;
}

vec4 guide_uv(sampler2D flow, sampler2D front, highp sampler2D pose, vec2 uv, vec2 pixel, float phase, float model) {
    vec2 v = vec2(0.0), bend = vec2(0.0);
    if (model == pose_id) {
        vec2 at = vec2(0.5 * clamp(uv.x, 0.5 / 48.0, 1.0 - 0.5 / 48.0), uv.y);
        v = pose_uv(pose, at);
        bend = pose_uv(pose, at + vec2(0.5, 0.0));
    } else if (model == front_id) {
        v = guide_v(front, uv, pixel, phase, true);
    } else if (model != fixed_id) {
        v = guide_v(flow, uv, pixel, phase, false);
    }
    vec2 p = uv + bend - phase * v;
    return vec4(p, p + v);
}
#endif

vec2 codeVec(vec2 move) {
    vec2 a = abs(move);
    return sign(move) * (2.0 * min(a, 24.0) + clamp(a - 24.0, 0.0, 32.0)
               + 0.5 * clamp(a - 56.0, 0.0, 40.0) + 0.25 * clamp(a - 96.0, 0.0, 48.0)
               + 0.125 * clamp(a - 144.0, 0.0, 64.0) + max(a - 208.0, 0.0) / 24.0);
}

vec2 rawVec(vec2 v) {
    vec2 a = abs(v);
    return sign(v) * (min(a, 72.0) + 0.5 * clamp(a - 72.0, 0.0, 80.0) + 0.0625 * max(a - 152.0, 0.0));
}

vec2 unpackVec(vec2 v) {
    vec2 a = abs(v);
    return sign(v) * (min(a, 72.0) + 2.0 * clamp(a - 72.0, 0.0, 40.0) + 16.0 * max(a - 112.0, 0.0));
}

vec2 trials(vec2 v) { return sign(v) * (4.0 * min(abs(v), 10.0) + 16.0 * max(abs(v) - 10.0, 0.0)); }
const float MIN_MOVE = -400.0, MAX_MOVE = 376.0;
#else
// Keep half-pixel steps through 48 px and whole pixels through 64 px. The outer codes cover fast camera turns.
vec2 readVec(vec2 code) {
    return code - 0.5 * clamp(code, -96.0, 96.0) + 3.0 * (code - clamp(code, -112.0, 112.0));
}

vec2 codeVec(vec2 v) {
    vec2 a = abs(v);
    return sign(v) * (2.0 * min(a, 48.0) + clamp(a - 48.0, 0.0, 16.0) + 0.25 * max(a - 64.0, 0.0));
}

vec2 rawVec(vec2 v) { return v; }
vec2 unpackVec(vec2 v) { return v; }
vec2 trials(vec2 v) { return 4.0 * v; }
const float MIN_MOVE = -128.0, MAX_MOVE = 124.0;
#ifdef WARP_PASS
// A guide cell holds a vector and a source weight. No motion with an even blend decodes to exactly zero.
#ifdef DEEP_MAP
vec4 pack_map(vec2 move, float weight) {
    return vec4((512.0 + vec3(clamp(4.0 * move, -511.0, 511.0), 1022.0 * weight - 511.0)) / 1023.0, 1.0);
}

vec3 read_map(vec4 cell) { return (cell.rgb * 1023.0 - 512.0) * vec3(0.25, 0.25, 1.0 / 1022.0); }
#else
vec4 pack_map(vec2 move, float weight) {
    return vec4((128.0 + vec3(codeVec(move), 254.0 * weight - 127.0)) / 255.0, 1.0);
}

vec3 read_map(vec4 cell) {
    vec3 code = cell.rgb * 255.0 - 128.0;
    return vec3(readVec(code.xy), code.z / 254.0);
}
#endif
#endif
#endif
