precision highp float;
varying vec2 uv;
uniform sampler2D source;
uniform vec2 pixel;

void main() {
    vec2 d = 3.0 * pixel;
    vec3 a = texture2D(source, uv - d).rgb;
    vec3 b = texture2D(source, uv + vec2(d.x, -d.y)).rgb;
    vec3 c = texture2D(source, uv + vec2(-d.x, d.y)).rgb;
    vec3 e = texture2D(source, uv + d).rgb;
    // Four spatial samples per lookup, with chroma retained at isoluminant edges.
    gl_FragColor = vec4(dot(a, vec3(0.25, 0.5, 0.25)), b.r, c.g, e.b);
}
