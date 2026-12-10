precision highp float;
varying vec2 uv;
uniform sampler2D source;

void main() {
    gl_FragColor = vec4(texture2D(source, uv).rgb, 1.0);
}
