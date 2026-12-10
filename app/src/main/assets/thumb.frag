precision highp float;
varying vec2 uv;
uniform sampler2D source;
uniform sampler2D prior;

void main() {
#ifdef FINE_TIME
    const vec2 d = 0.42 / vec2(64.0, 32.0);
    vec4 sum = texture2D(source, uv - d) + texture2D(source, uv + d) +
               texture2D(source, uv + vec2(d.x, -d.y)) + texture2D(source, uv + vec2(-d.x, d.y));
    vec4 prev = texture2D(prior, uv);
    // Subpixel travel can change a region by less than one luminance level.
    float luma = floor(dot(sum, vec4(1.0 / 16.0)) * 65535.0 + 0.5);
    float delta = luma / 257.0 - dot(floor(prev.rg * 255.0 + 0.5), vec2(256.0, 1.0)) / 257.0;
    float code = sign(delta) * (4.0 * min(abs(delta), 16.0) + max(abs(delta) - 16.0, 0.0));
    gl_FragColor = vec4(floor(luma / 256.0), mod(luma, 256.0), 128.0 + code, prev.b * 255.0) / 255.0;
#else
    const vec2 size = vec2(24.0, 12.0);
    vec4 sum = vec4(0.0);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            vec2 offset = (vec2(float(x), float(y)) - 1.5) * 0.42 / size;
            sum += texture2D(source, uv + offset);
        }
    vec4 prev = texture2D(prior, uv * size / vec2(64.0, 32.0));
    float luma = floor(dot(sum, vec4(1.0 / 64.0)) * 255.0 + 0.5) / 255.0;
    // Keep three signed changes so a single lookup can compare adjacent camera moves.
    gl_FragColor = vec4(luma, 128.0 / 255.0 + 2.0 * (luma - prev.r), prev.gb);
#endif
}
