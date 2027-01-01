varying vec2 uv;
uniform sampler2D camera;

void main() {
    vec2 moves[25];
    float weights[25];
    int k = 0;
    float fastest = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            vec2 d = vec2(float(x), float(y));
            moves[k] = readVec(texture2D(camera, uv + vec2(0.069, 0.116) * d).rg * 255.0 - 128.0);
            weights[k] = 1.0 / (1.0 + 0.19 * dot(d, d));
            fastest = max(fastest, dot(moves[k], moves[k]));
            ++k;
        }
    }
    vec2 mode = moves[12];
    if (fastest > 196.0) {
        // Screen motion varies smoothly through a foreground silhouette. Keep one motion mode.
        float peak = 0.0;
        for (int i = 0; i < 25; i += 2) {
            float r = 4.0 + 0.14 * length(moves[i]), score = 0.0;
            for (int j = 0; j < 25; ++j) {
                vec2 d = moves[j] - moves[i];
                float loss = 1.0 + dot(d, d) / (r * r);
                score += weights[j] / (loss * loss);
            }
            score *= 0.73 + 0.86 * smoothstep(5.0, 54.0, length(moves[i]));
            if (score > peak) {
                peak = score;
                mode = moves[i];
            }
        }
        vec2 sum = vec2(0.0);
        float mass = 0.0, r = 4.0 + 0.10 * length(mode);
        for (int j = 0; j < 25; ++j) {
            vec2 d = moves[j] - mode;
            float loss = 1.0 + dot(d, d) / (r * r);
            float w = weights[j] / (loss * loss);
            sum += w * moves[j];
            mass += w;
        }
        mode = sum / mass;
    }
    gl_FragColor = vec4((128.0 + codeVec(mode)) / 255.0, 0.0, 1.0);
}
