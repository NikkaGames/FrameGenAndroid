varying vec2 uv;
uniform sampler2D paths;

// Both channels of a track pair describe older-to-newer motion. The surrounding
// tracks can still see the background when the central tile follows the foreground.
void main() {
    vec2 moves[27];
    float weights[27];
    int k = 0;
    float fastest = 0.0, mass_sum = 0.0;
    vec2 average = vec2(0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -4; x <= 4; ++x) {
            vec2 offset = vec2(0.067 * float(x), 0.060 * float(y));
            vec4 pair = texture2D(paths, uv + offset);
            vec2 a = readVec(255.0 * pair.rg - 128.0);
            vec2 b = readVec(255.0 * pair.ba - 128.0);
            vec2 mean = 0.5 * (a + b), delta = a - b;
            float fit = 1.0 / (1.0 + dot(delta, delta) / (8.0 + 0.004 * dot(mean, mean)));
            moves[k] = mean;
            weights[k] = (0.2 + 0.8 * fit) / (1.0 + 0.008 * float(x * x) + 0.8 * float(y * y));
            fastest = max(fastest, dot(mean, mean));
            average += weights[k] * mean;
            mass_sum += weights[k];
            ++k;
        }
    }
    if (fastest < 196.0) {
        gl_FragColor = vec4((128.0 + codeVec(average / mass_sum)) / 255.0, 0.0, 1.0);
        return;
    }
    float peak = 0.0;
    vec2 mode = vec2(0.0);
    for (int i = 1; i < 27; i += 3) {
        vec2 v = moves[i];
        float radius = 4.0 + 0.12 * length(v), mass = 0.0;
        for (int j = 0; j < 27; ++j) {
            vec2 delta = moves[j] - v;
            mass += weights[j] / (1.0 + dot(delta, delta) / (radius * radius));
        }
        // A stationary HUD should not outweigh several independent moving patches.
        mass *= 1.0 + 1.9 * smoothstep(2.0, 45.0, length(v));
        if (mass > peak) {
            peak = mass;
            mode = v;
        }
    }
    float radius = 3.0 + 0.13 * length(mode), total = 0.0;
    vec2 sum = vec2(0.0);
    for (int j = 0; j < 27; ++j) {
        vec2 delta = moves[j] - mode;
        float loss = 1.0 + dot(delta, delta) / (radius * radius);
        float w = weights[j] / (loss * loss);
        sum += w * moves[j];
        total += w;
    }
    gl_FragColor = vec4((128.0 + codeVec(sum / total)) / 255.0, 0.0, 1.0);
}
