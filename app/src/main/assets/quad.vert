attribute vec2 point;
varying vec2 uv;

void main() {
    uv = point * 0.5 + 0.5;
    gl_Position = vec4(point, 0.0, 1.0);
}
