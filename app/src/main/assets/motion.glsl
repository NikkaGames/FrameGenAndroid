#if defined(WARP_PASS) && defined(GL_OES_standard_derivatives)
#extension GL_OES_standard_derivatives : enable
#endif
precision highp float;

mediump vec2 colorKey(mediump vec3 rgb) {
    return vec2(dot(rgb, vec3(0.25, 0.5, 0.25)), 0.5 + 0.5 * (rgb.r - rgb.b));
}

#ifdef LONG_PAIR
// Spend the most RGBA8 codes on short motions. Long camera moves still fit in one byte per axis.
vec2 readVec(vec2 code) {
    vec2 a = abs(code);
    return sign(code) * (0.5 * min(a, 48.0) + clamp(a - 48.0, 0.0, 32.0)
                       + 2.0 * clamp(a - 80.0, 0.0, 32.0) + 4.0 * max(a - 112.0, 0.0));
}
vec2 codeVec(vec2 move) {
    vec2 a = abs(move);
    return sign(move) * (2.0 * min(a, 24.0) + clamp(a - 24.0, 0.0, 32.0)
                       + 0.5 * clamp(a - 56.0, 0.0, 64.0) + 0.25 * max(a - 120.0, 0.0));
}
vec2 rawVec(vec2 v) { return sign(v) * (min(abs(v), 72.0) + 0.5 * max(abs(v) - 72.0, 0.0)); }
vec2 unpackVec(vec2 v) { return sign(v) * (min(abs(v), 72.0) + 2.0 * max(abs(v) - 72.0, 0.0)); }
vec2 trials(vec2 v) { return sign(v) * (4.0 * min(abs(v), 10.0) + 16.0 * max(abs(v) - 10.0, 0.0)); }
const float MIN_MOVE = -184.0, MAX_MOVE = 180.0;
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
#endif
