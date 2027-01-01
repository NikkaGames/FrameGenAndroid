precision highp float;
varying vec2 uv;
uniform highp sampler2D tracks;
uniform sampler2D sites;
uniform highp sampler2D winner;
uniform vec2 step_uv;

vec2 endpoint(vec2 cell, out vec2 at, out vec4 track) {
    vec2 pos = (cell + 0.5) / vec2(12.0, 6.0);
    vec2 offset = texture2D(sites, pos).rg * 255.0 - 128.0;
    at = vec2(0.05, 0.20) + vec2(0.90, 0.62) * pos + offset * step_uv;
    track = texture2D(tracks, pos);
    return at + (track.rg * 255.0 - 128.0) * (0.5 * step_uv);
}

mat3 project(float id, out bool valid) {
    float lens = mod(id, 4.0);
    float idx = mod(29.0 * floor(id / 4.0) + 7.0 * lens, 72.0);
    vec2 cell = vec2(mod(idx, 12.0), floor(idx / 12.0));
    vec4 track;
    vec2 old;
    vec2 next = endpoint(cell, old, track);
    valid = track.b < 0.10 && track.a > 0.032;
    if (lens == 3.0) return mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(next - old, 1.0));
    // Seed yaw and pitch at 105, 85 and 65 degrees of horizontal field of view. The fitted homography is unconstrained.
    float f = lens == 0.0 ? 0.384 : (lens == 1.0 ? 0.546 : 0.785);
    float ar = step_uv.x / step_uv.y;
    mat3 intr = mat3(vec3(f, 0.0, 0.0), vec3(0.0, f / ar, 0.0), vec3(0.5, 0.5, 1.0));
    mat3 inv = mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, ar, 0.0), vec3(-0.5, -0.5 * ar, f));
    vec3 a = normalize(inv * vec3(old, 1.0)), b = normalize(inv * vec3(next, 1.0));
    float den = dot(a.xz, a.xz), rad = den - b.x * b.x;
    if (rad < 0.01) {
        valid = false;
        return mat3(1.0);
    }
    float z = sqrt(rad);
    vec2 yaw = vec2(a.x * b.x + a.z * z, a.z * b.x - a.x * z) / den;
    vec2 pitch = vec2(a.y * b.y + z * b.z, z * b.y - a.y * b.z) / (a.y * a.y + rad);
    mat3 ry = mat3(vec3(yaw.x, 0.0, -yaw.y), vec3(0.0, 1.0, 0.0), vec3(yaw.y, 0.0, yaw.x));
    mat3 rx = mat3(vec3(1.0, 0.0, 0.0), vec3(0.0, pitch.x, -pitch.y), vec3(0.0, pitch.y, pitch.x));
    return intr * rx * ry * inv;
}

vec2 map_uv(mat3 h, vec2 at) {
    vec3 p = h * vec3(at, 1.0);
    return p.xy / p.z;
}

#ifdef FIT_POSE
mat3 outer3(vec3 a) { return mat3(a * a.x, a * a.y, a * a.z); }

vec2 split16(float v) {
    float n = floor(clamp(v * 8192.0 + 32768.0, 0.0, 65535.0) + 0.5);
    return vec2(floor(n / 256.0), mod(n, 256.0)) / 255.0;
}

// Fit the projective denominator after eliminating the two affine numerators.
vec4 fit_pose(mat3 seed) {
    mat3 gram = mat3(0.0);
    vec3 sx = vec3(0.0), sy = vec3(0.0), xx = vec3(0.0), xy = vec3(0.0), yx = vec3(0.0), yy = vec3(0.0);
    vec3 den = vec3(0.0);
    vec2 bias = vec2(0.0);
    for (int y = 0; y < 6; ++y) {
        for (int x = 0; x < 12; ++x) {
            vec2 cell = vec2(float(x), float(y)), at;
            vec4 track;
            vec2 obs = endpoint(cell, at, track);
            vec2 error = (map_uv(seed, at) - obs) / step_uv;
            float loss = 1.0 + 0.45 * dot(error, error);
            float w = min(1.0, 6.0 * track.a) * (1.0 - smoothstep(0.045, 0.11, track.b)) / (loss * loss);
            vec3 p = vec3(2.0 * at - 1.0, 1.0);
            vec2 b = 2.0 * obs - 1.0, delta = b - p.xy;
            vec3 wp = w * p;
            gram += w * outer3(p);
            sx += wp * delta.x;
            sy += wp * delta.y;
            xx += wp * (p.x * b.x);
            xy += wp * (p.y * b.x);
            yx += wp * (p.x * b.y);
            yy += wp * (p.y * b.y);
            den += w * dot(b, b) * vec3(p.x * p.x, p.x * p.y, p.y * p.y);
            bias += w * dot(b, delta) * p.xy;
        }
    }
    float mass = gram[2].z;
    if (mass < 4.0) return vec4(0.0);
    vec2 mean = gram[2].xy / mass;
    vec3 cov = vec3(gram[0].x, gram[0].y, gram[1].y) / mass
             - vec3(mean.x * mean.x, mean.x * mean.y, mean.y * mean.y);
    if (cov.x * cov.z - cov.y * cov.y < 0.0006) return vec4(0.0);
    gram += mat3(0.0005);
    mat3 inv = mat3(cross(gram[1], gram[2]), cross(gram[2], gram[0]), cross(gram[0], gram[1]));
    inv /= dot(gram[0], inv[0]);
    vec3 ax = inv * sx, ay = inv * sy;
    vec3 ux = inv * xx, uy = inv * xy, vx = inv * yx, vy = inv * yy;
    vec3 k = den - vec3(dot(xx, ux) + dot(yx, vx), dot(xx, uy) + dot(yx, vy), dot(xy, uy) + dot(yy, vy));
    k.xz += 0.002;
    vec2 b = vec2(dot(xx, ax) + dot(yx, ay), dot(xy, ax) + dot(yy, ay)) - bias;
    vec2 g = vec2(k.z * b.x - k.y * b.y, k.x * b.y - k.y * b.x) / max(0.000001, k.x * k.z - k.y * k.y);
    if (abs(g.x) + abs(g.y) > 0.82) return vec4(0.0);
    ax += g.x * ux + g.y * uy;
    ay += g.x * vx + g.y * vy;
    int i = int(gl_FragCoord.x);
    vec2 coeff = i == 0 ? ax.xy : (i == 1 ? vec2(ax.z, ay.x) : (i == 2 ? ay.yz : g));
    return vec4(split16(coeff.x), split16(coeff.y));
}
#endif

vec2 join16(vec4 bytes) {
    return (bytes.rb * 65280.0 + bytes.ga * 255.0 - 32768.0) / 8192.0;
}

void main() {
#ifdef RANK_POSE
    float id = floor(gl_FragCoord.x) + 9.0 * floor(gl_FragCoord.y);
    bool valid;
    mat3 h = project(id, valid);
    float votes = 0.0, total = 0.0;
    if (valid) {
        for (int y = 0; y < 6; ++y) {
            for (int x = 0; x < 6; ++x) {
                vec2 cell = vec2(2.0 * float(x) + mod(float(y), 2.0), float(y));
                vec4 track;
                vec2 at;
                vec2 obs = endpoint(cell, at, track), err = (map_uv(h, at) - obs) / step_uv;
                float weight = min(1.0, 6.0 * track.a) * (1.0 - smoothstep(0.045, 0.11, track.b));
                float loss = 1.0 + 0.6 * dot(err, err);
                votes += weight / (loss * loss);
                total += weight;
            }
        }
    }
    float score = votes / max(1.0, total);
    bool accept = votes >= 2.8 && score >= 0.15;
    float word = floor(65535.0 * (1.0 - (accept ? score : 0.0)) + 0.5);
    gl_FragColor = vec4(id, float(accept) * 255.0, floor(word / 256.0), mod(word, 256.0)) / 255.0;
#elif defined(FIT_POSE)
    vec4 pick = texture2D(winner, vec2(0.5));
    bool valid;
    mat3 seed = project(floor(pick.r * 255.0 + 0.5), valid);
    gl_FragColor = valid && pick.g > 0.5 ? fit_pose(seed) : vec4(0.0);
#else
    vec4 c = texture2D(winner, vec2(0.125, 0.5));
    vec2 move = vec2(0.0);
    if (any(notEqual(c, vec4(0.0)))) {
        vec2 ab = join16(c), cd = join16(texture2D(winner, vec2(0.375, 0.5)));
        vec2 ef = join16(texture2D(winner, vec2(0.625, 0.5))), g = join16(texture2D(winner, vec2(0.875, 0.5)));
        mat3 h = mat3(vec3(1.0 + ab.x, cd.y, g.x), vec3(ab.y, 1.0 + ef.x, g.y), vec3(cd.x, ef.y, 1.0));
        vec2 mid = 2.0 * uv - 1.0, p = mid;
        for (int i = 0; i < 4; ++i) {
            if (1.0 + dot(g, p) < 0.2) break;
            p = mid - 0.5 * (map_uv(h, p) - p);
        }
        if (1.0 + dot(g, p) >= 0.2) move = 0.5 * (map_uv(h, p) - p);
    }
    // Two bytes per axis retain subpixel displacement through bilinear filtering.
    vec2 word = floor(clamp(32768.0 * (1.0 + move), 0.0, 65535.0) + 0.5);
    gl_FragColor = vec4(floor(word.x / 256.0), mod(word.x, 256.0),
                        floor(word.y / 256.0), mod(word.y, 256.0)) / 255.0;
#endif
}
