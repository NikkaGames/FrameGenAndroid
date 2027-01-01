uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D prior;
uniform vec2 pixel;
uniform vec2 scan;
#ifdef TRACK_CAM
uniform sampler2D tracks;
#endif
#ifdef SEED_CAM
// Displacements to check, in analysis pixels. The previous camera motion completes the three-by-three set.
uniform vec2 seeds[8];
#endif

void main() {
    vec2 code = texture2D(prior, vec2(0.5)).rg * 255.0 - 128.0;
    vec2 seed = readVec(code);
    vec2 shift = (floor(gl_FragCoord.xy) - scan.y) * scan.x;
#ifdef LONG_PAIR
    if (scan.x < 1.0) {
        shift = seed + shift * mix(vec2(1.0), vec2(2.0), step(vec2(40.0), abs(seed)));
    } else {
        shift = sign(shift) * (min(abs(shift), 40.0) + 4.0 * max(abs(shift) - 40.0, 0.0));
    }
#else
    if (scan.x < 1.0) {
        shift = seed + shift * mix(vec2(1.0), vec2(2.0), step(vec2(64.0), abs(seed)));
    } else if (max(abs(seed.x), abs(seed.y)) > max(8.0, 0.012 / pixel.x)) {
        shift += 4.0 * (shift - clamp(shift, -60.0, 60.0));
    }
#endif
#ifdef TRACK_CAM
    // The 72 measured displacements include foreground and background candidates.
    float index = floor(gl_FragCoord.x) + 9.0 * floor(gl_FragCoord.y);
    vec2 tile = vec2(mod(index, 12.0), floor(index / 12.0));
    vec4 track = texture2D(tracks, (tile + 0.5) / vec2(12.0, 6.0));
    shift = (track.rg * 255.0 - 128.0) / (320.0 * pixel.x);
    if (index >= 72.0) shift = (index - 72.0) * 0.25 * seed;
    shift = clamp(shift, vec2(MIN_MOVE), vec2(MAX_MOVE));
#endif
#ifdef SEED_CAM
    vec2 cell = floor(gl_FragCoord.xy), group = floor(cell / 3.0);
    int id = int(group.x + 3.0 * group.y);
    shift = (id < 8 ? seeds[id] : seed) + 3.0 * (mod(cell, 3.0) - 1.0);
    shift = clamp(floor(shift + 0.5), vec2(MIN_MOVE), vec2(MAX_MOVE));
#endif
    vec2 off = shift * pixel;
    float total = 0.0, peak = 0.0;
#ifdef PAN_GRID
    float weights = 0.0;
#endif
    for (int y = 0; y < 5; ++y) {
        for (int x = 0; x < 9; ++x) {
            vec2 tile = vec2(float(x), float(y));
            vec2 jitter = fract(vec2(dot(tile, vec2(0.37, 0.61)), dot(tile, vec2(0.73, 0.29))));
#ifdef PAN_GRID
            // Sample scenery away from the player character and the corner controls.
            vec2 pos = vec2(0.06, 0.34) + vec2(0.88, 0.49) * (tile + 0.2 + 0.6 * jitter) / vec2(9.0, 5.0);
            vec4 ref = texture2D(older, pos);
            float change = dot(abs(ref - texture2D(newer, pos)), vec4(0.25));
            float w = clamp(24.0 * change, 0.07, 1.0);
            weights += w;
            vec4 delta = abs(ref - texture2D(newer, pos + off));
#else
            vec2 pos = 0.12 + 0.76 * (tile + 0.2 + 0.6 * jitter) / vec2(9.0, 5.0);
            const float w = 1.0;
            vec4 delta = abs(texture2D(older, pos) - texture2D(newer, pos + off));
#endif
            float err = dot(delta, vec4(0.25));
            total += w * min(err, 0.22);
            peak = max(peak, err);
        }
    }
    // Tied repeating patterns favor a continuous pan. Independent foreground motion has bounded influence.
#ifndef PAN_GRID
    const float weights = 45.0;
#endif
    float cost = total / weights + min(length(shift - seed), 24.0) * 0.00045 + length(shift) * 0.00006;
    if (all(equal(shift, vec2(0.0))) && peak < 0.009) cost = 0.0;
    float word = floor(min(cost * 4.0, 1.0) * 65535.0 + 0.5);
    code = codeVec(shift);
    gl_FragColor = vec4(code + 128.0, floor(word / 256.0), mod(word, 256.0)) / 255.0;
}
