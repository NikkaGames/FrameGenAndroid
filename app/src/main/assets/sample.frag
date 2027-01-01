varying vec2 uv;
uniform sampler2D older, newer, guide;
uniform vec2 guide_px, pixel, texel;
uniform float phase;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);

bool inside(vec2 at) { return all(equal(at, clamp(at, 0.5 * texel, 1.0 - 0.5 * texel))); }

void main() {
    // These unwarped samples are independent of the guide lookup chain.
    mediump vec3 ra = texture2D(older, uv).rgb, rb = texture2D(newer, uv).rgb;
#ifdef GL_OES_standard_derivatives
    vec2 tone = vec2(dot(ra, luma), dot(rb, luma)), dx = dFdx(tone), dy = dFdy(tone);
#endif
    vec3 cell = read_map(texture2D(guide, uv));
    // Without motion or a source preference, the warped samples would repeat the unwarped ones.
    if (all(lessThan(abs(cell), vec3(0.01, 0.01, 0.0005)))) {
        gl_FragColor = vec4(mix(ra, rb, phase), 1.0);
        return;
    }
    // The committed field describes the pair midpoint. Follow it to the requested display time.
    vec2 mid = uv + (0.5 - phase) * cell.xy * pixel;
    cell = read_map(texture2D(guide, mid));
    vec2 v = cell.xy * pixel, p = uv - phase * v, q = p + v;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    float err = dot(abs(a - b), luma);
    if (err > 0.047) {
        vec3 nearby = read_map(texture2D(guide, (floor(mid / guide_px) + 0.5) * guide_px));
        vec2 shift = nearby.xy * pixel, start = uv - phase * shift, end = start + shift;
        if (any(greaterThan(abs(cell.xy - nearby.xy), vec2(1.0))) && inside(start) && inside(end)) {
            mediump vec3 ca = texture2D(older, start).rgb, cb = texture2D(newer, end).rgb;
            float cost = dot(abs(ca - cb), luma);
            if (cost + 0.006 < err) {
                p = start;
                q = end;
                a = ca;
                b = cb;
                err = cost;
                cell.z = nearby.z;
            }
        }
    }
    float weight = phase + 2.0 * min(phase, 1.0 - phase) * cell.z * smoothstep(0.009, 0.062, err);
    bool left = inside(p), right = inside(q);
    if (left != right) weight = right ? 1.0 : 0.0;
    float still = dot(abs(ra - rb), luma);
    bool pin = (!left && !right) || (still + 0.018 < err && still < 0.045);
#ifdef GL_OES_standard_derivatives
    vec2 sa = vec2(dx.x, dy.x), sb = vec2(dx.y, dy.y);
    vec2 edge = 0.5 * (abs(sa) + abs(sb) - abs(sa - sb));
    pin = pin || (still < 0.037 && max(edge.x, edge.y) > 0.020 + 2.0 * still);
#endif
    gl_FragColor = vec4(pin ? mix(ra, rb, phase) : mix(a, b, weight), 1.0);
}
