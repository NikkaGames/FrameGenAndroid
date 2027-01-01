uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D colorA;
uniform sampler2D colorB;
uniform sampler2D history;
uniform sampler2D pan;
uniform vec2 pixel;
uniform vec2 cell;

bool fits(vec2 center, vec4 patch, vec2 shift) {
    vec2 off = shift * pixel;
    if (dot(abs(patch - texture2D(newer, center + off)), vec4(1.0)) > 0.09) return false;
    vec2 p = center + vec2(19.0, 11.0) * pixel, q = center + vec2(-13.0, 21.0) * pixel;
    vec2 r = center + vec2(7.0, -19.0) * pixel;
    vec3 diff = abs(texture2D(colorA, center).rgb - texture2D(colorB, center + off).rgb)
              + abs(texture2D(colorA, p).rgb - texture2D(colorB, p + off).rgb)
              + abs(texture2D(colorA, q).rgb - texture2D(colorB, q + off).rgb)
              + abs(texture2D(colorA, r).rgb - texture2D(colorB, r + off).rgb);
    return dot(diff, vec3(0.25, 0.5, 0.25)) < 0.040;
}

vec2 encode(float index, float cost) {
    // Six bits identify the horizontal candidate and ten rank its matching cost.
    float word = index * 1024.0 + floor(1023.0 * cost / (1.0 + cost) + 0.5);
    return vec2(floor(word / 256.0), mod(word, 256.0)) / 255.0;
}

void main() {
    vec2 center = (vec2(floor(gl_FragCoord.x / 37.0), floor(gl_FragCoord.y)) + 0.5) * cell;
    vec4 a = texture2D(older, center);
    vec2 code = texture2D(pan, center).rg * 255.0 - 128.0;
    vec2 camera = readVec(code);
    if (fits(center, a, camera)) {
        gl_FragColor = vec4((floor(rawVec(camera) + 0.5) + 128.0) / 255.0, 1.0, 1.0);
        return;
    }
    vec2 prev = unpackVec(floor(texture2D(history, center).rg * 255.0 + 0.5) - 128.0);
    if (fits(center, a, prev)) {
        gl_FragColor = vec4((rawVec(prev) + 128.0) / 255.0, 1.0, 1.0);
        return;
    }
    if (any(notEqual(prev, vec2(0.0))) && fits(center, a, vec2(0.0))) {
        gl_FragColor = vec4(vec2(128.0 / 255.0), 1.0, 1.0);
        return;
    }
    vec2 p = center + vec2(19.0, 11.0) * pixel, q = center + vec2(-13.0, 21.0) * pixel;
    vec2 r = center + vec2(7.0, -19.0) * pixel, s = center + vec2(-24.0, -7.0) * pixel;
    vec4 b = texture2D(older, p), c = texture2D(older, q);
    vec4 e = texture2D(older, r), f = texture2D(older, s);
    float row = mod(floor(gl_FragCoord.x), 37.0) - 18.0;
    float best = 32.0, second = 32.0, x1 = 0.0, x2 = 0.0;
    for (int x = 0; x < 37; ++x) {
        vec2 shift = trials(vec2(float(x) - 18.0, row));
        vec2 off = shift * pixel;
        vec4 diff = abs(a - texture2D(newer, center + off)) + abs(b - texture2D(newer, p + off))
                  + abs(c - texture2D(newer, q + off)) + abs(e - texture2D(newer, r + off))
                  + abs(f - texture2D(newer, s + off));
        float cost = dot(diff, vec4(1.0)) + dot(shift, shift) * 0.000001;
        if (cost < best) {
            second = best;
            x2 = x1;
            best = cost;
            x1 = float(x);
        } else if (cost < second) {
            second = cost;
            x2 = float(x);
        }
    }
    gl_FragColor = vec4(encode(x1, best), encode(x2, second));
}
