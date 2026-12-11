precision highp float;
varying vec2 uv;
uniform sampler2D older, newer;
uniform vec2 texel;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);

vec3 sample_at(vec2 uv) {
    mediump vec3 a = texture2D(older, uv).rgb, b = texture2D(newer, uv).rgb;
    return vec3(dot(a, luma), dot(b, luma), dot(abs(a - b), luma));
}

float strength(vec2 d) { return 0.5 * (abs(d.x) + abs(d.y) - abs(d.x - d.y)); }

float label(float still, float low, float high) {
    // Keep values near the mediump comparison boundaries on the original derivative path.
    const float eps = 0.002;
    if (still > 0.050 + eps || high < 0.017 + 2.0 * still - 3.0 * eps) return 0.0;
    if (still < 0.050 - eps && low > 0.017 + 2.0 * still + 3.0 * eps) {
        if (low > 0.10 + eps) return 2.0;
        if (high < 0.10 - eps) return 1.0;
    }
    return 3.0;
}

void main() {
    vec2 at = (2.0 * floor(uv / (2.0 * texel)) + 0.5) * texel;
    vec3 a = sample_at(at), b = sample_at(at + vec2(texel.x, 0.0));
    vec3 c = sample_at(at + vec2(0.0, texel.y)), d = sample_at(at + texel);
    // Bound both rows and columns so the decision holds for either derivative neighbor.
    vec2 x = vec2(strength(a.xy - b.xy), strength(c.xy - d.xy));
    vec2 y = vec2(strength(a.xy - c.xy), strength(b.xy - d.xy));
    float low = max(min(x.x, x.y), min(y.x, y.y)), high = max(max(x.x, x.y), max(y.x, y.y));
    vec4 tags = vec4(label(a.z, low, high), label(b.z, low, high),
                     label(c.z, low, high), label(d.z, low, high));
    // Derivatives require uniform control flow across the entire quad.
    float word = any(greaterThan(tags, vec4(2.5))) ? 255.0 : dot(tags, vec4(1.0, 4.0, 16.0, 64.0));
    gl_FragColor = vec4(word / 255.0, 0.0, 0.0, 1.0);
}
