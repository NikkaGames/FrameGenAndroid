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

float score_at(vec2 uv, vec2 v, vec2 cam) {
    vec2 span = 0.5 * v * pixel;
    vec2 x = vec2(9.0, 2.0) * pixel, y = vec2(-2.0, 9.0) * pixel;
    float sum = vote(uv, span, cam) + vote(uv + x, span, cam) + vote(uv - x, span, cam)
              + vote(uv + y, span, cam) + vote(uv - y, span, cam);
    return sum / (1.0 + 0.0018 * length(v));
}

bool active_at(vec2 uv, out vec2 cam) {
    cam = readVec(texture2D(camera, vec2(0.5)).rg * 255.0 - 128.0);
    if (length(cam) > 10.0 || length(pose_uv(pose, uv) / pixel) > 10.0) return false;
    cam *= pixel;
    float change = 0.0;
    for (int i = 0; i < 5; ++i) {
        vec2 off = i == 0 ? vec2(0.0) : (i == 1 ? vec2(-15.0, -13.0) : (i == 2 ? vec2(13.0, -15.0) :
                   (i == 3 ? vec2(15.0, 13.0) : vec2(-13.0, 15.0))));
        vec2 at = uv + off * pixel;
        change = max(change, dot(abs(texture2D(older, at - 0.5 * cam).rgb - texture2D(newer, at + 0.5 * cam).rgb), luma));
    }
    return change >= 0.031;
}

vec4 path_at(vec2 uv, int i) {
    vec2 off = i == 0 ? vec2(0.0) : (i == 1 ? vec2(-18.0, 0.0) : (i == 2 ? vec2(18.0, 0.0) :
           (i == 3 ? vec2(0.0, -18.0) : vec2(0.0, 18.0))));
    return texture2D(paths, uv + off * pixel) * 255.0 - 128.0;
}

vec2 choice(vec2 uv, int id) {
    if (id < 10) {
        vec4 pair = path_at(uv, id / 2);
        return readVec(mod(float(id), 2.0) == 0.0 ? pair.rg : pair.ba);
    }
    float index = float(id - 10);
    vec2 cell = vec2(mod(index, 7.0), floor(index / 7.0)) - 3.0;
    return 7.0 * cell * abs(cell);
}
