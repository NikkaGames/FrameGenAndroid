precision highp float;
uniform sampler2D history;
uniform sampler2D prior;
uniform sampler2D first;
uniform sampler2D middle;
uniform sampler2D last;

void main() {
    vec2 cell = floor(gl_FragCoord.xy);
    vec2 base = vec2(6.5 + 9.0 * cell.x + (cell.x >= 2.0 ? 15.0 : 0.0), 6.5 + 6.0 * cell.y);
    vec3 sums = vec3(0.0);
    vec2 agree = vec2(0.0);
    float bias = 0.0, sites = 0.0;
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 9; ++x) {
            vec2 pos = (base + vec2(float(x), float(y))) / vec2(64.0, 32.0);
            vec3 code = vec3(texture2D(prior, pos).a, texture2D(history, pos).ab) * 255.0 - 128.0;
            vec3 delta = sign(code) * (0.25 * min(abs(code), 64.0) + max(abs(code) - 64.0, 0.0));
            sums += abs(delta);
            if (min(min(abs(delta.x), abs(delta.z)), abs(delta.y)) > 0.375) sites += 1.0;
            agree += delta.y * delta.xz;
            bias += delta.y;
        }
    }
    float low = min(sums.x, sums.z), high = max(sums.x, sums.z);
    bool moving = low > 54.0 * 0.20;
    bool peak = moving && sums.y > 1.04 * high && sums.y < 3.5 * low && abs(bias) < 0.85 * sums.y;
    float sides = 0.5 * (sums.x + sums.z);
    float support = min(sites, 18.0) + (moving ? 32.0 : 0.0);
    // Signed displacements retain their scale when a fast pan crosses several texture features.
    vec3 count = vec3(0.0);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 3; ++x) {
            vec2 pos = (cell * vec2(3.0, 2.0) + vec2(float(x), float(y)) + 0.5) / vec2(12.0, 6.0);
            vec4 a = texture2D(first, pos), b = texture2D(middle, pos), c = texture2D(last, pos);
            vec2 va = (255.0 * a.rg - 128.0) * 0.25;
            vec2 vb = (255.0 * b.rg - 128.0) * 0.25;
            vec2 vc = (255.0 * c.rg - 128.0) * 0.25;
            vec2 axis = 0.5 * (va + vc);
            float norm = dot(axis, axis);
            if (norm < 1.5 || max(max(a.b, b.b), c.b) > 0.065 || min(min(a.a, b.a), c.a) < 0.10 ||
                    dot(va - vc, va - vc) > 0.55 * norm) continue;
            float ratio = dot(vb, axis) / norm;
            vec2 side = vb - ratio * axis;
            if (dot(side, side) > 0.3 * norm || ratio < 0.3 || ratio > 3.2) continue;
            count += vec3(1.0, float(ratio > 1.35), float(ratio > 1.72));
        }
    }
    gl_FragColor = vec4(support / 255.0, (16.0 * count.x + 2.0 * count.y + float(peak && sums.y > 1.16 * sides)) / 255.0,
                        (2.0 * count.z + float(peak && sums.y > 1.54 * sides)) / 255.0,
                        float(moving && min(agree.x, agree.y) > 0.0));
}
