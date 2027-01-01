precision highp float;
uniform sampler2D older, newer;

void main() {
    float still = 0.0;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 8; ++x) {
            vec2 at = (vec2(float(x), float(y)) + 0.5) / vec2(8.0, 4.0);
            vec3 gap = abs(texture2D(older, at).rgb - texture2D(newer, at).rgb);
            if (dot(gap, vec3(1.0)) <= 9.0 / 255.0) still += 1.0;
        }
    }
    // The packed resolver is faster only when most of the background is stationary.
    if (still < 24.0) discard;
    gl_FragColor = vec4(1.0);
}
