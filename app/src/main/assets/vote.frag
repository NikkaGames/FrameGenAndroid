precision highp float;
uniform sampler2D regions;
uniform float strong;

void main() {
    vec4 left = vec4(0.0), right = vec4(0.0);
    float sites = 0.0;
    vec3 trackL = vec3(0.0), trackR = vec3(0.0);
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 4; ++x) {
            vec2 pos = (vec2(float(x), float(y)) + 0.5) / 9.0;
            vec4 votes = texture2D(regions, pos);
            float support = floor(votes.r * 255.0 + 0.5);
            votes.r = step(32.0, support);
            sites += support - 32.0 * votes.r;
            vec2 code = floor(votes.gb * 255.0 + 0.5);
            vec3 track = vec3(floor(code.x / 16.0), floor(mod(code.x, 16.0) / 2.0), floor(code.y / 2.0));
            votes.gb = mod(code, 2.0);
            if (x < 2) {
                trackL += track;
            } else {
                trackR += track;
            }
            if (x < 2) {
                left += votes;
            } else {
                right += votes;
            }
        }
    }
    vec4 total = left + right;
    // Cap support at 18 sites per region. Objects and labels can move on
    // both sides while most of the scenery between them stays stationary.
    float need = max(4.0, 0.42 * total.x);
    vec3 tracks = trackL + trackR;
    if (tracks.x >= 14.0 && min(trackL.x, trackR.x) >= 4.0) {
        if (tracks.y < 0.56 * tracks.x || min(trackL.y, trackR.y) < 2.0) discard;
        bool full = tracks.z >= 0.52 * tracks.x && min(trackL.z, trackR.z) >= 2.0;
        if (full != (strong > 0.5)) discard;
        gl_FragColor = vec4(1.0);
        return;
    }
    if (sites < 108.0 || total.w < 3.0 || total.y < need || min(left.y, right.y) < 1.0) discard;
    bool large = total.z >= need && min(left.z, right.z) >= 1.0;
    if (large != (strong > 0.5)) discard;
    gl_FragColor = vec4(1.0);
}
