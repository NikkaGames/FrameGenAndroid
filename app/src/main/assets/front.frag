varying vec2 uv;
uniform sampler2D paths, detail, object;
uniform vec2 pixel;

void main() {
    vec4 patch = texture2D(object, uv);
    if (patch.b > 0.45) {
        gl_FragColor = vec4(patch.rgb, smoothstep(0.12, 0.65, patch.b));
        return;
    }
    vec2 sum = vec2(0.0);
    float mass = 0.0, peak = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 off = 14.0 * vec2(float(x), float(y)), p = uv + off * pixel;
            vec2 weight = texture2D(detail, p).rg;
            if (max(weight.x, weight.y) < 0.02) continue;
            vec4 pair = texture2D(paths, p);
            vec2 a = readVec(255.0 * pair.rg - 128.0), b = readVec(255.0 * pair.ba - 128.0);
            // Weight each source sample at the position it reaches halfway through the pair.
            vec2 da = off + 0.5 * a, db = off - 0.5 * b;
            weight *= exp(-vec2(dot(da, da), dot(db, db)) / (2.0 * 15.0 * 15.0));
            sum += weight.x * a + weight.y * b;
            mass += weight.x + weight.y;
            peak = max(peak, max(weight.x, weight.y));
        }
    }
    vec2 v = sum / max(0.002, mass);
    float cover = smoothstep(0.27, 1.85, mass) * smoothstep(0.13, 0.48, peak);
    // Normalize after bilinear sampling so an empty neighbor cannot pull a silhouette toward zero motion.
    float trust = min(1.0, mass);
    if (patch.b > max(0.17, 0.45 * cover)) {
        gl_FragColor = vec4(patch.rgb, smoothstep(0.12, 0.65, patch.b));
        return;
    }
    gl_FragColor = vec4((128.0 + codeVec(v) * trust) / 255.0, trust, cover);
}
