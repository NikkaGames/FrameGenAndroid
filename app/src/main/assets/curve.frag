varying vec2 uv;
uniform highp sampler2D pose;
uniform float phase;

void main() {
    vec2 at = vec2(fract(2.0 * uv.x), uv.y);
    vec2 turn = pose_uv(pose, at);
    vec2 center = at + (0.5 - phase) * turn;
    turn = pose_uv(pose, center);
    vec2 bend = phase * (1.0 - phase) *
                (pose_uv(pose, center + 0.25 * turn) - pose_uv(pose, center - 0.25 * turn));
    vec2 move = uv.x < 0.5 ? pose_uv(pose, at + bend + (0.5 - phase) * turn) : bend;
    vec2 word = floor(clamp(32768.0 * (1.0 + move), 0.0, 65535.0) + 0.5);
    gl_FragColor = vec4(floor(word.x / 256.0), mod(word.x, 256.0),
                        floor(word.y / 256.0), mod(word.y, 256.0)) / 255.0;
}
