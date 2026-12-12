varying vec2 uv;
uniform sampler2D older, newer, guide;
uniform vec2 guide_px, pixel, texel;
uniform float phase;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);
#ifdef SAVE_PIN
layout(binding=0, r32ui) writeonly uniform highp uimage2D marks;
#elif defined(LOAD_PIN)
uniform highp usampler2D marks;
#endif

vec2 move_uv(vec4 s) { return readVec(s.rg * 255.0 - 128.0) * pixel; }

#if defined(STILL_MAP) && defined(LOAD_PIN)
#define LOAD_MIX
#endif

#ifdef LOAD_MIX
// Keep a single final blend for ordinary and zero-displacement pixels.
bool sample_at(out mediump vec3 color_a, out mediump vec3 color_b, out float blend_w) {
    uint word = texelFetch(marks, ivec2(gl_FragCoord.xy), 0).r;
    float still = uintBitsToFloat(word);
    // Bit 30 is clear in source differences, the stroke sentinel and biases in [-0.5, 0.5].
    if (still == -1.0) return false;
    if ((word & 0x40000000u) != 0u) {
        color_a = texture2D(older, uv).rgb; color_b = texture2D(newer, uv).rgb;
        float bias = uintBitsToFloat(word ^ 0x40000000u);
        blend_w = phase + 2.0 * min(phase, 1.0 - phase) * bias;
        return true;
    }
#else
void main() {
#ifdef LOAD_PIN
    float still = uintBitsToFloat(texelFetch(marks, ivec2(gl_FragCoord.xy), 0).r);
#else
    // These unwarped samples are independent of the guide lookup chain.
    mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
    float still = dot(abs(ra - rb), luma);
#if defined(GL_OES_standard_derivatives) || defined(SAVE_PIN)
    float la = dot(ra, luma), lb = dot(rb, luma);
    vec2 sa = vec2(dFdx(la), dFdy(la)), sb = vec2(dFdx(lb), dFdy(lb));
    vec2 edge = 0.5 * (abs(sa) + abs(sb) - abs(sa - sb));
    bool stroke = still < 0.037 && max(edge.x, edge.y) > 0.020 + 2.0 * still;
#endif
#endif
#endif
    // The committed field describes the pair midpoint. Follow it to the requested display time.
#if defined(SAVE_PIN) && defined(STILL_MAP)
    vec2 first = move_uv(texture2D(guide, uv));
    vec2 mid = uv + (0.5 - phase) * first;
#else
    vec2 mid = uv + (0.5 - phase) * move_uv(texture2D(guide, uv));
#endif
    vec4 cell = texture2D(guide, mid);
    // Both guide reads use the midpoint and can run before the warped colors arrive.
    vec4 nearby = texture2D(guide, (floor(mid / guide_px) + 0.5) * guide_px);
    vec2 v = move_uv(cell), p = uv - phase * v, q = p + v;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    float err = dot(abs(a - b), luma);
#if defined(SAVE_PIN) && defined(STILL_MAP)
    // With both steps zero the endpoints stay fixed. Exclude the alternate-candidate search at every phase.
    bool fixed_uv = all(equal(first, vec2(0.0))) && all(equal(v, vec2(0.0))) && err < 0.046;
#endif
    if (err > 0.047) {
        vec2 shift = move_uv(nearby), start = uv - phase * shift, end = start + shift;
        if (any(greaterThan(abs(v - shift) / pixel, vec2(1.0))) &&
            all(greaterThanEqual(min(start, end), 0.5 * texel)) &&
            all(lessThanEqual(max(start, end), 1.0 - 0.5 * texel))) {
            vec3 ca = texture2D(older, start).rgb, cb = texture2D(newer, end).rgb;
            float cost = dot(abs(ca - cb), luma);
            if (cost + 0.006 < err) {
                p = start; q = end; a = ca; b = cb; err = cost; cell = nearby;
            }
        }
    }
    float bias = (cell.b - 0.5) * smoothstep(0.009, 0.062, err);
    float weight = phase + 2.0 * min(phase, 1.0 - phase) * bias;
    bool left = all(greaterThanEqual(p, 0.5 * texel)) && all(lessThanEqual(p, 1.0 - 0.5 * texel));
    bool right = all(greaterThanEqual(q, 0.5 * texel)) && all(lessThanEqual(q, 1.0 - 0.5 * texel));
    if (left != right) weight = right ? 1.0 : 0.0;
    bool pin = (!left && !right) || (still + 0.018 < err && still < 0.045);
#ifdef LOAD_PIN
#ifdef LOAD_MIX
    color_a = a; color_b = b; blend_w = weight;
    return !pin;
#else
    if (pin || still < 0.0) {
        mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
        gl_FragColor = vec4(mix(ra, rb, phase), 1.0);
        return;
    }
    gl_FragColor = vec4(mix(a, b, weight), 1.0);
#endif
#else
#if defined(GL_OES_standard_derivatives) || defined(SAVE_PIN)
    pin = pin || stroke;
#endif
#ifdef SAVE_PIN
    // A stroke pins every phase. Other pixels keep the exact source difference for the warped-error test.
    uint mark = floatBitsToUint(stroke ? -1.0 : still);
#ifdef STILL_MAP
    if (!stroke && fixed_uv && all(equal(a, ra)) && all(equal(b, rb)))
        mark = pin ? floatBitsToUint(-1.0) : floatBitsToUint(bias) | 0x40000000u;
#endif
    imageStore(marks, ivec2(gl_FragCoord.xy), uvec4(mark));
#endif
    gl_FragColor = vec4(pin ? mix(ra, rb, phase) : mix(a, b, weight), 1.0);
#endif
}

#ifdef LOAD_MIX
void main() {
    mediump vec3 a, b;
    float weight;
    if (sample_at(a, b, weight)) {
        gl_FragColor = vec4(mix(a, b, weight), 1.0);
    } else {
        mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
        gl_FragColor = vec4(mix(ra, rb, phase), 1.0);
    }
}
#endif
