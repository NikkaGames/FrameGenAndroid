precision highp float;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D rows;
uniform vec2 pixel;
#ifdef VIEW_TRACK
uniform sampler2D sites;
#endif

// Compare the same small patch at each offset in a 160-pixel-wide coordinate system.
struct Patch {
    vec4 mid, a, b, c, d;
};

Patch sampleAt(vec2 at) {
    Patch p;
    p.mid = texture2D(older, at);
    p.a = texture2D(older, at + vec2(-3.0, -2.0) * pixel);
    p.b = texture2D(older, at + vec2(2.0, -3.0) * pixel);
    p.c = texture2D(older, at + vec2(-2.0, 3.0) * pixel);
    p.d = texture2D(older, at + vec2(3.0, 2.0) * pixel);
    return p;
}

float diff(vec4 a, vec4 b) {
    return min(dot(abs(a - b), vec4(0.25)), 0.20);
}

float cost(Patch p, vec2 at, vec2 v) {
    vec2 q = at + v * pixel;
#ifdef VIEW_TRACK
    if (any(lessThan(q, 3.0 * pixel)) || any(greaterThan(q, 1.0 - 3.0 * pixel))) return 1.0;
#endif
    return 0.24 * diff(p.mid, texture2D(newer, q)) +
           0.19 * (diff(p.a, texture2D(newer, q + vec2(-3.0, -2.0) * pixel)) +
                   diff(p.b, texture2D(newer, q + vec2(2.0, -3.0) * pixel)) +
                   diff(p.c, texture2D(newer, q + vec2(-2.0, 3.0) * pixel)) +
                   diff(p.d, texture2D(newer, q + vec2(3.0, 2.0) * pixel))) +
           0.00012 * length(v);
}

void main() {
    vec2 cell = floor(gl_FragCoord.xy);
#ifdef TRACK_ROW
    float row = mod(cell.x, 11.0);
    cell.x = floor(cell.x / 11.0);
#endif
    vec2 at = vec2(0.05, 0.20) + vec2(0.90, 0.62) * (cell + 0.5) / vec2(12.0, 6.0);
#ifdef VIEW_TRACK
    at += (texture2D(sites, (cell + 0.5) / vec2(12.0, 6.0)).rg * 255.0 - 128.0) * pixel;
#endif
    Patch patch = sampleAt(at);
    vec2 best = vec2(0.0);
    float rank = 1.0;
#ifdef TRACK_ROW
#ifdef VIEW_TRACK
    for (int x = -16; x <= 16; ++x) {
        vec2 id = vec2(float(x), row - 5.0);
        vec2 v = 2.0 * id + 2.0 * sign(id) * max(abs(id) - vec2(10.0, 3.0), 0.0);
#else
    for (int x = -11; x <= 11; ++x) {
        vec2 v = 2.0 * vec2(float(x), row - 5.0);
#endif
        float loss = cost(patch, at, v);
        if (loss < rank) {
            best = v;
            rank = loss;
        }
    }
    float word = floor(rank * 65535.0 + 0.5);
    gl_FragColor = vec4(128.0 + best, floor(word / 256.0), mod(word, 256.0)) / 255.0;
#else
    for (int y = 0; y < 11; ++y) {
        vec2 pos = vec2(11.0 * cell.x + float(y) + 0.5, cell.y + 0.5) / vec2(132.0, 6.0);
        vec4 code = floor(texture2D(rows, pos) * 255.0 + 0.5);
        float loss = dot(code.ba, vec2(256.0, 1.0)) / 65535.0;
        if (loss < rank) {
            best = code.rg - 128.0;
            rank = loss;
        }
    }
#ifdef VIEW_TRACK
    for (int pass = 0; pass < 3; ++pass) {
        vec2 seed = best;
        if (pass == 0 && all(lessThanEqual(abs(seed), vec2(20.0, 6.0)))) continue;
        float step = pass == 0 ? 2.0 : (pass == 1 ? 1.0 : 0.5);
#else
    for (int pass = 0; pass < 2; ++pass) {
        vec2 seed = best;
        float step = pass == 0 ? 1.0 : 0.5;
#endif
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                vec2 v = seed + step * vec2(float(x), float(y));
                float loss = cost(patch, at, v);
                if (loss < rank) {
                    best = v;
                    rank = loss;
                }
            }
    }
    float detail = diff(patch.a, patch.d) + diff(patch.b, patch.c);
#ifdef VIEW_TRACK
    gl_FragColor = vec4((128.0 + 2.0 * best) / 255.0, rank, min(1.0, 4.0 * detail));
#else
    gl_FragColor = vec4((128.0 + 4.0 * best) / 255.0, rank, min(1.0, 4.0 * detail));
#endif
#endif
}
