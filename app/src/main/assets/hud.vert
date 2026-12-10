attribute vec4 pos_uv;
attribute vec4 tint;
uniform vec2 units;
varying vec2 uv;
varying vec4 color;
void main() {
    gl_Position = vec4(pos_uv.xy * units + vec2(-1.0, 1.0), 0.0, 1.0);
    uv = pos_uv.zw;
    color = tint;
}
