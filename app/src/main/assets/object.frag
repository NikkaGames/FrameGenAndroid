varying vec2 uv;
uniform sampler2D older, newer, paths, camera;
uniform highp sampler2D pose;
uniform vec2 pixel;

const vec3 luma = vec3(0.25, 0.5, 0.25);

// Score a surface only where following it reveals a different colour in both captures.
float vote(vec2 at, vec2 span, vec2 cam) {
    vec2 p = at - span, q = at + span;
    if (any(lessThan(min(p, q), 0.5 * pixel)) || any(greaterThan(max(p, q), 1.0 - 0.5 * pixel))) return 0.0;
    vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    vec3 da = a - texture2D(newer, p + cam).rgb, db = b - texture2D(older, q - cam).rgb;
    float seen = dot(abs(da) + abs(db) - abs(da - db), 0.5 * luma);
    float err = dot(abs(a - b), luma);
    return min(0.20, max(0.0, seen - 1.7 * err)) / (1.0 + 36.0 * err);
}

void trial(vec2 v, vec2 cam, inout vec2 best, inout float score) {
    vec2 span = 0.5 * v * pixel;
    vec2 x = vec2(9.0, 2.0) * pixel, y = vec2(-2.0, 9.0) * pixel;
    float sum = vote(uv, span, cam) + vote(uv + x, span, cam) + vote(uv - x, span, cam)
              + vote(uv + y, span, cam) + vote(uv - y, span, cam);
    sum /= 1.0 + 0.0018 * length(v);
    if (sum > score) { score = sum; best = v; }
}

void main() {
    vec2 cam = readVec(texture2D(camera, vec2(0.5)).rg * 255.0 - 128.0);
    vec4 empty = vec4(vec2(128.0 / 255.0), 0.0, 0.0);
    if (length(cam) > 10.0 || length(pose_uv(pose, uv) / pixel) > 10.0) { gl_FragColor = empty; return; }
    cam *= pixel;
    float change = 0.0;
    for (int i = 0; i < 5; ++i) {
        vec2 off = i == 0 ? vec2(0.0) : (i == 1 ? vec2(-15.0, -13.0) : (i == 2 ? vec2(13.0, -15.0) :
                   (i == 3 ? vec2(15.0, 13.0) : vec2(-13.0, 15.0))));
        vec2 at = uv + off * pixel;
        change = max(change, dot(abs(texture2D(older, at - 0.5 * cam).rgb - texture2D(newer, at + 0.5 * cam).rgb), luma));
    }
    if (change < 0.031) { gl_FragColor = empty; return; }
    vec2 best = vec2(0.0);
    float score = 0.0;
    for (int i = 0; i < 5; ++i) {
        vec2 off = i == 0 ? vec2(0.0) : (i == 1 ? vec2(-18.0, 0.0) : (i == 2 ? vec2(18.0, 0.0) :
                   (i == 3 ? vec2(0.0, -18.0) : vec2(0.0, 18.0))));
        vec4 pair = texture2D(paths, uv + off * pixel) * 255.0 - 128.0;
        trial(readVec(pair.rg), cam, best, score);
        trial(readVec(pair.ba), cam, best, score);
    }
    for (int y = -3; y <= 3; ++y) {
        for (int x = -3; x <= 3; ++x) {
            vec2 cell = vec2(float(x), float(y));
            trial(7.0 * cell * abs(cell), cam, best, score);
        }
    }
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
