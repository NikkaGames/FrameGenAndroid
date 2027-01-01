varying vec2 uv;
#ifdef GROUP_PICK
uniform highp sampler2D picks;
#endif

void trial(vec2 v, vec2 cam, inout vec2 best, inout float score) {
    float next = score_at(uv, v, cam);
    if (next > score) {
        score = next;
        best = v;
    }
}

void main() {
    const vec4 empty = vec4(vec2(128.0 / 255.0), 0.0, 0.0);
    vec2 cam;
#ifdef GROUP_PICK
    vec4 key = texture2D(picks, uv);
    if (key.a > 0.5) {
        gl_FragColor = empty;
        return;
    }
    cam = readVec(texture2D(camera, vec2(0.5)).rg * 255.0 - 128.0) * pixel;
#else
    if (!active_at(uv, cam)) {
        gl_FragColor = empty;
        return;
    }
#endif
    vec2 best = vec2(0.0);
    float score = 0.0;
#ifdef GROUP_PICK
    trial(choice(uv, int(floor(key.r * 255.0 + 0.5))), cam, best, score);
#else
    for (int i = 0; i < 5; ++i) {
        vec4 pair = path_at(uv, i);
        trial(readVec(pair.rg), cam, best, score);
        trial(readVec(pair.ba), cam, best, score);
    }
    for (int y = -3; y <= 3; ++y) {
        for (int x = -3; x <= 3; ++x) {
            vec2 cell = vec2(float(x), float(y));
            trial(7.0 * cell * abs(cell), cam, best, score);
        }
    }
#endif
    for (int i = 0; i < 3; ++i) {
        float step = i == 0 ? 8.0 : (i == 1 ? 3.0 : 1.0);
        vec2 v = best;
        trial(v + vec2(step, 0.0), cam, best, score);
        trial(v - vec2(step, 0.0), cam, best, score);
        v = best;
        trial(v + vec2(0.0, step), cam, best, score);
        trial(v - vec2(0.0, step), cam, best, score);
    }
    float mass = smoothstep(0.10, 0.44, score);
    gl_FragColor = vec4((128.0 + mass * codeVec(best)) / 255.0, mass, 1.0);
}
