precision highp float;
uniform sampler2D start;
uniform sampler2D prior;
uniform sampler2D older;
uniform sampler2D newer;
uniform vec2 gate;

float change(vec4 a, vec4 b) {
    return min(dot(abs(a - b), vec4(0.25)), 0.20);
}

void main() {
    vec3 sums = vec3(0.0);
    float count = 0.0, quiet = 0.0;
    vec2 lo = vec2(9.0, 5.0), hi = vec2(-1.0);
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 9; ++x) {
            vec2 cell = vec2(float(x), float(y));
            vec2 offset = fract(vec2(dot(cell, vec2(0.37, 0.61)), dot(cell, vec2(0.73, 0.29))));
            vec2 pos = 0.12 + 0.76 * (cell + 0.2 + 0.6 * offset) / vec2(9.0, 5.0);
            vec4 p = texture2D(prior, pos), a = texture2D(older, pos);
            float before = change(p, a), after = change(a, texture2D(newer, pos));
            float first = change(texture2D(start, pos), p);
            float moving = min(first, before);
            if (moving > 0.012) {
                sums += vec3(first, before, after);
                count += 1.0;
                if (after <= 0.005 + gate.x * moving) {
                    quiet += 1.0;
                    lo = min(lo, cell);
                    hi = max(hi, cell);
                }
            }
        }
    }
    // Sky and flat walls contribute little motion evidence. Require agreement
    // across separated moving features so an animated HUD alone cannot vote.
    if (quiet < max(7.0, gate.y * count) || any(lessThan(hi - lo, vec2(4.0, 2.0))) ||
            sums.z > gate.x * min(sums.x, sums.y)) discard;
    gl_FragColor = vec4(1.0);
}
