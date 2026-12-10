precision highp float;
varying vec2 uv;
uniform sampler2D source;
uniform vec2 delta;

void main() {
    vec2 other = vec2(delta.x, -delta.y);
    gl_FragColor = 0.25 * (texture2D(source, uv - delta) + texture2D(source, uv + delta)
                        + texture2D(source, uv - other) + texture2D(source, uv + other));
}
