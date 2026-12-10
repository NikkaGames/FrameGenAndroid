varying vec2 uv;
uniform sampler2D paths, evidence, camera;
uniform vec2 pixel;

void main() {
    vec2 cam = readVec(texture2D(camera, uv).rg * 255.0 - 128.0);
    if (length(cam) < 14.0) {
        gl_FragColor = vec4(vec2(128.0 / 255.0), 0.0, 0.0);
        return;
    }
    vec2 sum = vec2(0.0), cover = vec2(0.0);
    float mass = 0.0, total = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 d = vec2(float(x), float(y)), p = uv + 10.0 * d * pixel;
            vec4 pair = texture2D(paths, p), score = texture2D(evidence, p);
            float w = 1.0 / (1.0 + 0.30 * dot(d, d));
            vec2 vote = w * score.rg;
            sum += vote.x * readVec(255.0 * pair.rg - 128.0) + vote.y * readVec(255.0 * pair.ba - 128.0);
            mass += vote.x + vote.y;
            cover += w * mix(score.ba, score.rg, 0.35);
            total += w;
        }
    }
    gl_FragColor = vec4((128.0 + codeVec(sum / max(0.001, mass))) / 255.0, min(vec2(1.0), 1.15 * cover / total));
}
