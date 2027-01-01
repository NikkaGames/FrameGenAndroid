precision highp float;
uniform highp sampler2D source;
uniform float side;

void main() {
    vec2 base = floor(gl_FragCoord.xy) * 9.0 + 0.5;
    vec4 best = vec4(1.0);
    float score = 258.0;
    for (int y = 0; y < 9; ++y) {
        for (int x = 0; x < 9; ++x) {
            vec4 trial = texture2D(source, (base + vec2(float(x), float(y))) / side);
            float cost = dot(trial.ba, vec2(256.0, 1.0));
            if (cost < score) {
                best = trial;
                score = cost;
            }
        }
    }
    gl_FragColor = best;
}
