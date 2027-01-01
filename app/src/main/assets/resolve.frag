varying vec2 uv;
uniform sampler2D older, newer, flow, guide, front;
uniform highp sampler2D pose;
uniform vec2 pixel, texel, guide_px;
uniform float phase;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);

#ifdef EDGE_MASK
uniform sampler2D pins;

float edge_tag() {
    float word = floor(texture2D(pins, uv).r * 255.0 + 0.5);
    vec2 cell = mod(floor(uv / texel), 2.0);
    return mod(floor(word / exp2(2.0 * (cell.x + 2.0 * cell.y))), 4.0);
}

mediump vec3 fixed_at() {
    mediump vec3 a = texture2D(older, uv).rgb, b = texture2D(newer, uv).rgb;
    return mix(a, b, phase);
}
#endif

#ifdef PAN_OUT
vec2 move_uv(vec4 cell) {
    vec4 code = floor(cell * 255.0 + 0.5);
    vec2 low = vec2(floor(code.a / 16.0), mod(code.a, 16.0));
    return (16.0 * code.rg + low - 2048.0) * (0.25 * pixel);
}

void main() {
#ifdef EDGE_MASK
    float tag = edge_tag();
#endif
    vec2 at = vec2(0.5 * clamp(uv.x, 0.5 / 48.0, 1.0 - 0.5 / 48.0), uv.y);
    vec2 cam = pose_uv(pose, at), bend = pose_uv(pose, at + vec2(0.5, 0.0));
    vec2 cp = uv + bend - phase * cam, cq = cp + cam;
    vec2 mid = uv;
    vec4 cell = texture2D(guide, uv);
    if (phase != 0.5) {
        mid += (0.5 - phase) * move_uv(cell);
        cell = texture2D(guide, mid);
    }
    vec2 v = move_uv(cell), p = uv - phase * v, q = p + v;
    bool curved = cell.b > 0.5;
    if (curved) {
        p = cp;
        q = cq;
    }
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    mediump float err = dot(abs(a - b), luma);
    vec2 margin = 0.5 * texel;
    // A midpoint cell can belong to the foreground while its output pixel has moved onto the background.
    if (!curved && err > 0.035 && any(greaterThan(abs(cam - v), pixel)) &&
        all(greaterThanEqual(min(cp, cq), margin)) && all(lessThanEqual(max(cp, cq), 1.0 - margin))) {
        mediump vec3 ca = texture2D(older, cp).rgb, cb = texture2D(newer, cq).rgb;
        mediump float next = dot(abs(ca - cb), luma);
        if (next + 0.012 < err) {
            a = ca;
            b = cb;
            p = cp;
            q = cq;
            err = next;
        }
    }
    float bias = (mod(floor(cell.b * 255.0 + 0.5), 128.0) / 127.0 - 0.5) * smoothstep(0.008, 0.045, err);
    float w = phase + 2.0 * min(phase, 1.0 - phase) * bias;
    bool left = all(greaterThanEqual(p, margin)) && all(lessThanEqual(p, 1.0 - margin));
    bool right = all(greaterThanEqual(q, margin)) && all(lessThanEqual(q, 1.0 - margin));
    if (left != right) w = right ? 1.0 : 0.0;
#ifdef EDGE_MASK
    if (tag != 3.0) {
        bool pin = (!left && !right) || tag != 0.0;
        gl_FragColor = vec4(pin ? fixed_at() : mix(a, b, w), 1.0);
        return;
    }
#endif
    mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
    mediump float still = dot(abs(ra - rb), luma);
    bool pin = !left && !right;
#ifdef GL_OES_standard_derivatives
    vec2 tone = vec2(dot(ra, luma), dot(rb, luma)), dx = dFdx(tone), dy = dFdy(tone);
    vec2 sa = vec2(dx.x, dy.x), sb = vec2(dx.y, dy.y);
    vec2 edge = 0.5 * (abs(sa) + abs(sb) - abs(sa - sb));
    pin = pin || (still < 0.050 && max(edge.x, edge.y) > 0.017 + 2.0 * still);
#else
    pin = pin || fixed_rgb(older, newer, uv, texel, ra, rb, false);
#endif
    gl_FragColor = vec4(pin ? mix(ra, rb, phase) : mix(a, b, w), 1.0);
}
#else
#ifdef PACK_GUIDE
uniform sampler2D footprint;
#endif

mediump vec3 surface(out float model) {
    vec2 cell = uv / guide_px - 0.5;
    vec2 at = (floor(cell) + 0.5) * guide_px, f = fract(cell);
    vec4 weights = vec4(1.0 - f.x, f.x, 1.0 - f.x, f.x) * vec4(1.0 - f.y, 1.0 - f.y, f.y, f.y);
#ifdef PACK_GUIDE
    // At the footprint center each tap contributes a quarter. All ordinary codes lie in [32, 224].
    vec4 group = texture2D(footprint, at + 0.5 * guide_px);
    if (group.a < 0.01 || group.a > 0.99) {
        model = fixed_id;
        float code = group.a < 0.01 ? 0.0 : floor(31.0 * phase + 0.5);
        mediump vec3 field = group.rgb;
        mediump vec3 a = texture2D(older, uv).rgb, b = texture2D(newer, uv).rgb;
        mediump vec3 rgb = mix(a, b, mod(code, 32.0) / 31.0) + (255.0 * field - 128.0) / 127.0;
        return rgb;
    }
#endif
    vec4 a0 = texture2D(guide, at), a1 = texture2D(guide, at + vec2(guide_px.x, 0.0));
    vec4 b0 = texture2D(guide, at + vec2(0.0, guide_px.y)), b1 = texture2D(guide, at + guide_px);
    vec4 nearest = f.y < 0.5 ? (f.x < 0.5 ? a0 : a1) : (f.x < 0.5 ? b0 : b1);
    float code = floor(255.0 * nearest.a + 0.5);
    vec4 alpha = vec4(a0.a, a1.a, b0.a, b1.a);
#ifdef PACK_GUIDE
    bool literal = code == 224.0;
    vec4 mask = step(vec4(0.84), alpha) - step(vec4(0.94), alpha);
    if (code == 255.0) {
        code = floor(31.0 * phase + 0.5);
    } else if (literal) {
        code = 255.0;
    } else {
        code = max(0.0, code - 32.0);
    }
#else
    bool literal = code == 255.0;
    vec4 mask = step(vec4(0.99), alpha);
#endif
    model = floor(code / 32.0);
    // Keep absolute colors out of the residual filter at disocclusion boundaries.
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
    return rgb;
}

void main() {
#ifdef EDGE_MASK
    float tag = edge_tag();
#endif
    float model;
    mediump vec3 rgb = surface(model);
#ifdef EDGE_MASK
    if (tag != 3.0) {
        bool pin = tag == 2.0 || (tag == 1.0 && model != front_id);
        gl_FragColor = vec4(pin ? fixed_at() : clamp(rgb, 0.0, 1.0), 1.0);
        return;
    }
#endif
    mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
    mediump float still = dot(abs(ra - rb), luma);
#ifdef GL_OES_standard_derivatives
    vec2 tone = vec2(dot(ra, luma), dot(rb, luma)), dx = dFdx(tone), dy = dFdy(tone);
    vec2 sa = vec2(dx.x, dy.x), sb = vec2(dx.y, dy.y);
    vec2 fixed_d = 0.5 * (abs(sa) + abs(sb) - abs(sa - sb));
    bool pin = still < 0.050 && max(fixed_d.x, fixed_d.y) > 0.017 + 2.0 * still &&
               (model != front_id || max(fixed_d.x, fixed_d.y) > 0.10);
#else
    bool pin = fixed_rgb(older, newer, uv, texel, ra, rb, model == front_id);
#endif
    gl_FragColor = vec4(pin ? mix(ra, rb, phase) : clamp(rgb, 0.0, 1.0), 1.0);
}
#endif
