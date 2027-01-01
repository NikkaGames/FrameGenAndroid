#ifdef WIDE_GRID
vec2 uv;
#else
varying vec2 uv;
#endif
uniform highp sampler2D rows;
uniform sampler2D colorA;
uniform sampler2D colorB;
uniform vec2 pixel;
uniform float lane;

float detail(vec2 shift, vec3 a, vec3 b, vec3 c, vec3 e) {
    vec2 pos = uv + shift * pixel;
    vec3 diff = abs(a - texture2D(colorB, pos).rgb)
              + abs(b - texture2D(colorB, pos + vec2(19.0, 11.0) * pixel).rgb)
              + abs(c - texture2D(colorB, pos + vec2(-13.0, 21.0) * pixel).rgb)
              + abs(e - texture2D(colorB, pos + vec2(7.0, -19.0) * pixel).rgb);
    return dot(diff, vec3(0.25, 0.5, 0.25)) + dot(shift, shift) * 0.0000002;
}

#ifndef WIDE_GRID
bool in_box(vec2 shift, vec2 center) {
    return all(lessThanEqual(abs(shift - center), vec2(4.0)));
}

void refine(vec2 base, int scanned, vec2 first, vec2 second, vec3 a, vec3 b, vec3 c, vec3 e,
            inout vec2 best, inout float score) {
    for (int y = -4; y <= 4; ++y) {
        for (int x = -4; x <= 4; ++x) {
            vec2 shift = base + vec2(float(x), float(y));
            // All three searches use integer displacements. An overlap has already faced the same score test.
            if ((scanned > 0 && in_box(shift, first)) || (scanned > 1 && in_box(shift, second))) continue;
            float cost = detail(shift, a, b, c, e);
            if (cost < score) {
                score = cost;
                best = shift;
            }
        }
    }
}

void rank(vec2 bytes, float row, inout vec2 best, inout vec2 alt, inout float score, inout float second) {
    float index = floor(bytes.x / 4.0);
    float cost = mod(bytes.x, 4.0) * 256.0 + bytes.y;
    vec2 shift = trials(vec2(index - 18.0, row));
    if (cost < score) {
        second = score;
        alt = best;
        score = cost;
        best = shift;
    } else if (cost < second) {
        second = cost;
        alt = shift;
    }
}

void seeds(out vec2 best, out vec2 alt) {
    float score = 1024.0, second = 1024.0;
    best = vec2(0.0);
    alt = vec2(0.0);
    for (int y = -18; y <= 18; ++y) {
        vec4 bytes = floor(texture2D(rows, uv + vec2(float(y) * lane, 0.0)) * 255.0 + 0.5);
        rank(bytes.rg, float(y), best, alt, score, second);
        rank(bytes.ba, float(y), best, alt, score, second);
    }
}

void main() {
    vec4 mid = texture2D(rows, uv);
    // Search rows agree on this marker when the previous vector fits the current RGB frames.
    if (mid.b > 0.9) {
        gl_FragColor = vec4(mid.rg, 0.0, 1.0);
        return;
    }
    vec2 best, alt;
    seeds(best, alt);
    vec3 a = texture2D(colorA, uv).rgb;
    vec3 b = texture2D(colorA, uv + vec2(19.0, 11.0) * pixel).rgb;
    vec3 c = texture2D(colorA, uv + vec2(-13.0, 21.0) * pixel).rgb;
    vec3 e = texture2D(colorA, uv + vec2(7.0, -19.0) * pixel).rgb;
    vec2 base = best;
    float score = detail(best, a, b, c, e);
    if (score > 0.002) refine(base, 0, base, alt, a, b, c, e, best, score);
    if (score > 0.002) refine(alt, 1, base, alt, a, b, c, e, best, score);
    if (score > 0.015) {
        vec2 nearVec = vec2(0.0);
        float cost = detail(nearVec, a, b, c, e);
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                vec2 shift = 8.0 * vec2(float(x), float(y));
                float trial = detail(shift, a, b, c, e);
                if (trial < cost) {
                    cost = trial;
                    nearVec = shift;
                }
            }
        }
        if (cost < score) {
            score = cost;
            best = nearVec;
        }
        if (score > 0.002) refine(nearVec, 2, base, alt, a, b, c, e, best, score);
    }
    gl_FragColor = vec4((128.0 + rawVec(best)) / 255.0, 0.0, 1.0);
}
#endif
