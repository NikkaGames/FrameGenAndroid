varying vec2 uv;
uniform sampler2D older, newer, before, paths, pan, prior;
uniform vec2 pixel;
const vec3 luma = vec3(0.25, 0.5, 0.25);

vec2 decode(vec2 rg) { return readVec(255.0 * rg - 128.0); }
float diff(vec3 a, vec3 b) { return dot(abs(a - b), luma); }

struct Patch { vec3 mid, x, y; };

float loss(sampler2D image, Patch patch, vec2 p, vec2 dx, vec2 dy) {
    return 0.50 * diff(patch.mid, texture2D(image, p).rgb)
         + 0.25 * (diff(patch.x, texture2D(image, p + dx).rgb)
                 + diff(patch.y, texture2D(image, p + dy).rgb));
}

float probe(sampler2D image, Patch patch, vec2 p, vec2 move, vec2 dx, vec2 dy) {
    float error = loss(image, patch, p, dx, dy);
    if (error < 0.012) return error;
    vec2 axis = move / max(1.0, length(move));
    vec2 along = axis * (1.5 + 0.061 * length(move)) * pixel;
    vec2 across = 2.5 * vec2(-axis.y, axis.x) * pixel;
    error = min(error, loss(image, patch, p + along, dx, dy));
    error = min(error, loss(image, patch, p - along, dx, dy));
    error = min(error, loss(image, patch, p + across, dx, dy));
    error = min(error, loss(image, patch, p - across, dx, dy));
    return error;
}

float hidden(sampler2D src, sampler2D dst, vec2 flow, vec2 cam, float side) {
    vec2 p = uv + side * cam * pixel;
    vec2 dx = vec2(3.5, 1.0) * pixel, dy = vec2(-1.0, 3.5) * pixel;
    Patch patch = Patch(texture2D(src, uv).rgb, texture2D(src, uv + dx).rgb, texture2D(src, uv + dy).rgb);
    float error = probe(dst, patch, p, side * cam, dx, dy);
    if (error < 0.013) return 0.0;
    // Both endpoints are compared in the preceding image's coordinate system.
    vec2 origin = side > 0.0 ? uv : p;
    vec2 prev = decode(texture2D(prior, origin).rg);
    prev = decode(texture2D(prior, origin - 0.5 * prev * pixel).rg);
    vec2 back = origin - prev * pixel;
    if (all(greaterThan(back, 5.0 * pixel)) && all(lessThan(back, 1.0 - 5.0 * pixel))) {
        error = min(error, probe(before, patch, back, (back - uv) / pixel, dx, dy));
    }
    float local = loss(dst, patch, uv + side * flow * pixel, dx, dy);
    if (length(flow - cam) < 4.0 + 0.20 * length(cam)) error = min(error, local);
    return smoothstep(0.012, 0.071, error) * (1.0 - 0.42 * smoothstep(0.060, 0.160, local));
}

float moving(sampler2D src, sampler2D dst, vec2 v, vec2 cam, vec2 past) {
    // Both projections give the same patch loss, so the surface has no independent-motion weight.
    if (all(equal(v, cam))) return 0.0;
    vec2 x = vec2(3.0, 1.0) * pixel, y = vec2(-1.0, 3.0) * pixel;
    Patch p = Patch(texture2D(src, uv).rgb, texture2D(src, uv + x).rgb, texture2D(src, uv + y).rgb);
    float stayed = loss(dst, p, uv + cam * pixel, x, y);
    if (stayed < 0.022) return 0.0;
    float track = loss(dst, p, uv + v * pixel, x, y);
    float earlier = loss(before, p, uv - past * pixel, x, y);
    // The preceding observation distinguishes revealed scenery from a newly occupied surface.
    float changed = smoothstep(0.010, 0.094, earlier - 0.18 * stayed);
    return smoothstep(0.014, 0.095, stayed - track) * (0.24 + 0.76 * changed);
}

void main() {
    vec4 scene = texture2D(pan, uv);
    vec2 cam = decode(scene.rg);
    if (length(cam) <= 14.0) {
        vec2 prev = decode(texture2D(prior, uv).rg);
        vec4 pair = texture2D(paths, uv);
        vec2 fg = vec2(moving(older, newer, decode(pair.rg), cam, prev),
                       moving(newer, older, -decode(pair.ba), -cam, cam + prev));
        gl_FragColor = vec4(0.0, 0.0, fg);
        return;
    }
    vec4 pair = texture2D(paths, uv);
    vec2 a = decode(pair.rg), b = decode(pair.ba);
    vec2 start = decode(texture2D(pan, uv + 0.5 * cam * pixel).rg);
    vec2 end = decode(texture2D(pan, uv - 0.5 * cam * pixel).rg);

    vec2 p = uv + a * pixel, q = uv - b * pixel;
    vec2 da = a - decode(texture2D(paths, p).ba), db = b - decode(texture2D(paths, q).rg);
    vec2 error = vec2(diff(texture2D(older, uv).rgb, texture2D(newer, p).rgb),
                      diff(texture2D(newer, uv).rgb, texture2D(older, q).rgb));
    vec2 weight = smoothstep(vec2(4.0), vec2(23.0), vec2(length(a - start), length(b - end)));
    weight /= (1.0 + 0.0009 * vec2(dot(a, a), dot(b, b)))
            * (1.0 + 0.014 * vec2(dot(da, da), dot(db, db))) * (1.0 + 20.0 * error);
    vec2 mask = vec2(hidden(older, newer, a, start, 1.0), hidden(newer, older, b, end, -1.0));
    gl_FragColor = vec4(weight, mask);
}
