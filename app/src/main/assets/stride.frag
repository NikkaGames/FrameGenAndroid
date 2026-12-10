precision highp float;
uniform sampler2D history;

void main() {
    vec3 sums = vec3(0.0);
    vec3 left = vec3(0.0), right = vec3(0.0);
    vec2 agree = vec2(0.0);
    float bias = 0.0, count = 0.0;
    for (int y = 3; y < 10; ++y) {
        for (int x = 2; x < 22; ++x) {
            if (x >= 10 && x < 14 && y < 6) continue;
            vec2 pos = (vec2(float(x), float(y)) + 0.5) / vec2(64.0, 32.0);
            vec3 delta = texture2D(history, pos).gba - 128.0 / 255.0;
            vec3 change = abs(delta);
            sums += change;
            if (x <= 8) left += change;
            if (x >= 15) right += change;
            agree += delta.y * delta.xz;
            bias += delta.y;
            count += 1.0;
        }
    }
    // A catch-up move has motion on both sides. Cuts and direction changes
    // rarely preserve the sign of the surrounding changes across the scene.
    float low = min(sums.x, sums.z);
    float high = max(sums.x, sums.z);
    if (min(agree.x, agree.y) <= 0.0 || abs(bias) > 0.80 * sums.y) discard;
    if (low < count * (1.5 / 255.0) || sums.y < 1.35 * high || sums.y > 3.0 * low) {
        // Forward travel moves distant scenery by fractions of a pixel. Require
        // supporting changes on both sides before retiming the whole image.
        if (low < count * (0.18 / 255.0) || low >= count * (4.0 / 255.0) ||
                sums.y < 0.70 * (sums.x + sums.z) || sums.y < 1.08 * high || sums.y > 3.4 * low ||
                min(min(left.x, left.z), min(right.x, right.z)) < 4.0 / 255.0 ||
                left.y < 0.50 * (left.x + left.z) || right.y < 0.50 * (right.x + right.z)) discard;
    }
    gl_FragColor = vec4(1.0);
}
