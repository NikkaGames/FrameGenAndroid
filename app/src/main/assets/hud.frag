precision mediump float;
varying vec2 uv;
varying vec4 color;
uniform sampler2D atlas;
void main() {
    vec4 mask = texture2D(atlas, uv);
    gl_FragColor = vec4(color.rgb * (mask.r * color.a), mask.a * color.a);
}
