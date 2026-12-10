precision highp float;
uniform sampler2D start;
uniform sampler2D prior;
uniform sampler2D older;
uniform sampler2D newer;

void main() {
    // Each tile covers seven columns and four rows of the interior sample grid.
    vec2 tile = vec2(floor(gl_FragCoord.x), mod(floor(gl_FragCoord.y), 3.0));
    vec2 base = tile * vec2(7.0, 4.0) + 2.5;
    vec2 sum = vec2(0.0);
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 7; ++x) {
            vec2 pos = (base + vec2(float(x), float(y))) / vec2(32.0, 16.0);
            vec4 p = texture2D(prior, pos), a = texture2D(older, pos);
            vec4 pre = 255.0 * (p - texture2D(start, pos));
            vec4 post = 255.0 * (texture2D(newer, pos) - a);
            vec2 side = min(vec2(dot(abs(pre), vec4(0.25)), dot(abs(post), vec4(0.25))), 24.0);
            if (gl_FragCoord.y < 3.0) {
                sum += max(side - 1.5, 0.0);
            } else if (gl_FragCoord.y < 6.0) {
                float mid = min(255.0 * dot(abs(a - p), vec4(0.25)), 24.0);
                sum.x += max(0.0, mid - 1.5);
                if (mid > max(4.0, 0.65 * max(side.x, side.y))) sum.y += mid;
            } else if (min(side.x, side.y) >= 2.5) {
                sum += vec2(1.0, clamp(dot(pre, post), -150.0, 150.0));
            }
        }
    }
    // RGBA8 holds two fixed-point totals per texel. Only the dot product is signed.
    vec2 code = gl_FragCoord.y < 6.0 ? sum * 64.0 : sum * vec2(1.0, 6.0) + vec2(0.0, 32768.0);
    code = floor(code + 0.5);
    gl_FragColor = vec4(floor(code.x / 256.0), mod(code.x, 256.0),
                        floor(code.y / 256.0), mod(code.y, 256.0)) / 255.0;
}
