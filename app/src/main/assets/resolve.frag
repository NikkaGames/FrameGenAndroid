varying vec2 uv;
uniform sampler2D older, newer, flow, guide, front;
uniform highp sampler2D pose;
uniform vec2 pixel, texel, guide_px;
uniform float phase;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);

void main() {
    vec2 cell = uv / guide_px - 0.5;
    vec2 at = (floor(cell) + 0.5) * guide_px, f = fract(cell);
    vec4 a0 = texture2D(guide, at), a1 = texture2D(guide, at + vec2(guide_px.x, 0.0));
    vec4 b0 = texture2D(guide, at + vec2(0.0, guide_px.y)), b1 = texture2D(guide, at + guide_px);
    vec4 nearest = f.y < 0.5 ? (f.x < 0.5 ? a0 : a1) : (f.x < 0.5 ? b0 : b1);
    float code = floor(255.0 * nearest.a + 0.5), model = floor(code / 32.0);
    bool literal = code == 255.0;
    // Keep absolute colours out of the residual filter at disocclusion boundaries.
    vec4 weights = vec4(1.0 - f.x, f.x, 1.0 - f.x, f.x) * vec4(1.0 - f.y, 1.0 - f.y, f.y, f.y);
    vec4 mask = step(vec4(0.99), vec4(a0.a, a1.a, b0.a, b1.a));
    weights *= literal ? mask : 1.0 - mask;
    weights /= dot(weights, vec4(1.0));
    mediump vec3 field = a0.rgb * weights.x + a1.rgb * weights.y + b0.rgb * weights.z + b1.rgb * weights.w;
    mediump vec3 rgb = field;
    if (!literal) {
        float w = mod(code, 32.0) / 31.0;
        vec4 pair = guide_uv(flow, front, pose, uv, pixel, phase, model);
        mediump vec3 a = texture2D(older, pair.xy).rgb, b = texture2D(newer, pair.zw).rgb;
        rgb = mix(a, b, w) + (255.0 * field - 128.0) / 127.0;
    }
    mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
    mediump float still = dot(abs(ra - rb), luma);
#ifdef GL_OES_standard_derivatives
    float la = dot(ra, luma), lb = dot(rb, luma);
    vec2 sa = vec2(dFdx(la), dFdy(la)), sb = vec2(dFdx(lb), dFdy(lb));
    vec2 fixed_d = 0.5 * (abs(sa) + abs(sb) - abs(sa - sb));
    bool pin = still < 0.050 && max(fixed_d.x, fixed_d.y) > 0.017 + 2.0 * still &&
               (model != front_id || max(fixed_d.x, fixed_d.y) > 0.10);
#else
    bool pin = fixed_rgb(older, newer, uv, texel, ra, rb, model == front_id);
#endif
    gl_FragColor = vec4(pin ? mix(ra, rb, phase) : clamp(rgb, 0.0, 1.0), 1.0);
}
