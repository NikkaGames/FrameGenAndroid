precision highp float;
uniform highp sampler2D bands;

vec2 total(vec2 cell) {
    vec4 bytes = floor(texture2D(bands, (cell + 0.5) / 9.0) * 255.0 + 0.5);
    return 256.0 * bytes.rb + bytes.ga;
}

void main() {
    vec2 side = vec2(0.0), center = vec2(0.0), votes = vec2(0.0);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 4; ++x) {
            vec2 cell = vec2(float(x), float(y));
            side += total(cell) / 64.0;
            center += total(cell + vec2(0.0, 3.0)) / 64.0;
            votes += (total(cell + vec2(0.0, 6.0)) - vec2(0.0, 32768.0)) / vec2(1.0, 6.0);
        }
    }
    // Require movement on both sides of a pause and reject continuing motion elsewhere.
    float low = min(side.x, side.y);
    if (votes.x < 3.0 || votes.x > 42.0 || low < 12.0 || votes.y <= 20.0 ||
            max(side.x, side.y) > 3.2 * low || center.x >= 0.36 * low ||
            center.y > max(5.0, 0.14 * low)) discard;
    gl_FragColor = vec4(1.0);
}
