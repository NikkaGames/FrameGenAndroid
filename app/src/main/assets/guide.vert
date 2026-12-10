attribute vec2 point;
uniform sampler2D camera;
uniform int map_pass;
varying vec2 uv;
varying float pan_view;

void main() {
    uv = point * 0.5 + 0.5;
    vec2 a = readVec(texture2D(camera, vec2(0.25, 0.45)).rg * 255.0 - 128.0);
    vec2 b = readVec(texture2D(camera, vec2(0.75, 0.45)).rg * 255.0 - 128.0);
    // Both sides of the scene must move together before reusing foreground decisions across scans.
    pan_view = dot(a, b) > 48.0 ? 1.0 : 0.0;
    bool skip = (map_pass == 1 && pan_view < 0.5) || (map_pass == 2 && pan_view > 0.5);
    gl_Position = vec4(skip ? vec2(2.0) : point, 0.0, 1.0);
}
