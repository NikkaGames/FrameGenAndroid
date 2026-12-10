varying vec2 uv;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D field;
uniform sampler2D pan;
uniform vec2 pixel;
uniform vec2 grid;
const mediump vec3 luma = vec3(0.25, 0.5, 0.25);

vec2 decode(vec2 rg) {
    vec2 c = rg * 255.0 - 128.0;
    return readVec(c);
}

mediump vec3 residual(vec2 at, vec2 d, out mediump vec3 newerRgb) {
    newerRgb = texture2D(newer, at + d).rgb;
    return texture2D(older, at - d).rgb - newerRgb;
}

float cost(vec2 shift, out mediump vec3 rgb, out float change) {
    vec2 d = shift * pixel * 0.5;
    vec2 dx = vec2(3.0, 1.0) * pixel, dy = vec2(-1.0, 3.0) * pixel;
    mediump vec3 center, left, right, top, bottom;
    mediump vec3 r = residual(uv, d, center);
    mediump vec3 rx = residual(uv + dx, d, right), lx = residual(uv - dx, d, left);
    mediump vec3 ty = residual(uv + dy, d, top), by = residual(uv - dy, d, bottom);
    rgb = center + 0.5 * r;
    change = 0.20 * dot(abs(r) + abs(rx) + abs(lx) + abs(ty) + abs(by), luma);
    // A flat wall can match both frames even when a stroke crosses the tile.
    // Reward contrast only to the extent that the same structure matches across frames.
    mediump vec3 edge = abs(right - left) + abs(top - bottom) +
            abs(center - 0.25 * (right + left + top + bottom));
    mediump vec3 miss = abs(rx - lx) + abs(ty - by) + abs(r - 0.25 * (rx + lx + ty + by));
#ifdef LONG_PAIR
    return change - 0.76 * dot(max(edge - 1.4 * miss, 0.0), luma);
#else
    return change - 0.12 * dot(max(edge - 1.5 * miss, 0.0), luma);
#endif
}

void choose(vec2 candidate, inout vec2 best, inout float err, inout mediump vec3 rgb) {
    if (any(lessThan(candidate, vec2(MIN_MOVE))) || any(greaterThan(candidate, vec2(MAX_MOVE))) ||
            all(lessThan(abs(candidate - best), vec2(0.25)))) return;
    mediump vec3 color;
    float change;
    float v = cost(candidate, color, change);
    if (v + 0.0015 < err) {
        best = candidate;
        err = v;
        rgb = color;
    }
}

// The nine paired luminance samples supply both spatial derivatives and the temporal residual.
vec2 sampleAt(vec2 at, vec2 d) {
    float a = dot(texture2D(older, at - d).rgb, luma);
    float b = dot(texture2D(newer, at + d).rgb, luma);
    return vec2(0.5 * (a + b), a - b);
}

void row(vec2 at, vec2 d, vec2 dx, out vec3 avg, out vec3 r) {
    vec2 a = sampleAt(at - dx, d), b = sampleAt(at, d), c = sampleAt(at + dx, d);
    avg = vec3(a.x, b.x, c.x);
    r = vec3(a.y, b.y, c.y);
}

void accum(vec3 x, vec3 y, vec3 r, inout vec3 gram, inout vec2 rhs) {
    vec3 w = 1.0 / (1.0 + 8.0 * abs(r));
    gram += vec3(dot(w * x, x), dot(w * x, y), dot(w * y, y));
    rhs += vec2(dot(w * r, x), dot(w * r, y));
}

vec3 across(vec3 v) {
    return vec3(v.y - v.x, 0.5 * (v.z - v.x), v.z - v.y);
}

vec2 adjust(vec2 best) {
    const float gap = 1.5;
    vec2 d = best * pixel * 0.5;
    vec2 dx = vec2(gap * pixel.x, 0.0), dy = vec2(0.0, gap * pixel.y);
    vec3 a, b, c, ra, rb, rc;
    row(uv - dy, d, dx, a, ra);
    row(uv, d, dx, b, rb);
    row(uv + dy, d, dx, c, rc);
    vec3 gram = vec3(0.001 * gap * gap, 0.0, 0.001 * gap * gap);
    vec2 rhs = vec2(0.0);
    accum(across(a), b - a, ra, gram, rhs);
    accum(across(b), 0.5 * (c - a), rb, gram, rhs);
    accum(across(c), c - b, rc, gram, rhs);
    return gap * vec2(gram.z * rhs.x - gram.y * rhs.y, gram.x * rhs.y - gram.y * rhs.x)
            / (gram.x * gram.z - gram.y * gram.y);
}

float profile(vec2 at, vec2 d, vec2 axis, out mediump vec3 rgb) {
    vec2 p = at - d, q = at + d;
    mediump vec3 a = texture2D(older, p).rgb, b = texture2D(newer, q).rgb;
    mediump vec3 ap = texture2D(older, p + axis).rgb, bp = texture2D(newer, q + axis).rgb;
    mediump vec3 am = texture2D(older, p - axis).rgb, bm = texture2D(newer, q - axis).rgb;
    rgb = 0.5 * (a + b);
    mediump vec3 ca = a - 0.5 * (ap + am), cb = b - 0.5 * (bp + bm);
    mediump vec3 shared = abs(ca) + abs(cb) - abs(ca - cb);
    return dot(0.36 * abs(a - b) + 0.20 * (abs(ap - bp) + abs(am - bm)) - 0.35 * shared, luma);
}

void ridge(vec2 cam, vec2 axis, inout vec2 best, inout mediump vec3 rgb) {
    vec2 dir = axis * pixel, d = cam * (0.5 * pixel);
    float high = 0.0, low = 0.0, peak = 0.0, dip = 0.0;
    // After background registration, a narrow moving feature leaves opposite residuals at its two positions.
    for (int i = -6; i <= 6; ++i) {
        float t = 2.0 * float(i);
        vec2 at = uv + t * dir;
        float r = dot(texture2D(older, at - d).rgb - texture2D(newer, at + d).rgb, luma)
                * (1.0 - 0.018 * abs(t));
        if (r > high) { high = r; peak = t; }
        if (r < low) { low = r; dip = t; }
    }
    if (min(high, -low) < 0.055 || abs(peak - dip) < 1.5 || abs(peak + dip) > 10.0) return;
    vec2 at = uv + 0.5 * (peak + dip) * dir, offset = (dip - peak) * axis;
    mediump vec3 color;
    float rank = profile(at, 0.5 * best * pixel, 3.0 * dir, color);
    for (int signId = 0; signId < 2; ++signId) {
        vec2 v = clamp(cam + (signId == 0 ? offset : -offset), vec2(MIN_MOVE), vec2(MAX_MOVE));
        float next = profile(at, 0.5 * v * pixel, 3.0 * dir, color);
        if (next + 0.015 < rank) { rank = next; best = v; rgb = color; }
    }
}

struct Patch {
    vec2 at;
    vec3 center, left, right, top, bottom;
};

void anchor(vec2 at, vec2 span, inout vec2 key, inout float change) {
    vec3 a = texture2D(older, at).rgb, b = texture2D(newer, at + span).rgb;
    float diff = dot(abs(a - b), luma);
    if (diff > change) { change = diff; key = at; }
}

void seek(Patch tile, vec2 v, inout vec2 best, inout float rank) {
    vec2 at = tile.at + v * pixel;
    vec2 dx = vec2(2.5 * pixel.x, 0.0), dy = vec2(0.0, 2.5 * pixel.y);
    float score = 0.35 * dot(abs(tile.center - texture2D(newer, at).rgb), luma);
    if (score >= rank) return;
    vec3 diff = abs(tile.left - texture2D(newer, at - dx).rgb) + abs(tile.right - texture2D(newer, at + dx).rgb);
    score += 0.16 * dot(diff, luma);
    if (score >= rank) return;
    diff = abs(tile.top - texture2D(newer, at + dy).rgb) + abs(tile.bottom - texture2D(newer, at - dy).rgb);
    score += 0.16 * dot(diff, luma) + 0.0004 * length(v);
    if (score < rank) { rank = score; best = v; }
}

void track(vec2 cam, inout vec2 best, inout mediump vec3 rgb) {
    // With a steady camera the moving silhouette supplies a better search anchor than the tile center.
    vec2 at = uv - 0.5 * best * pixel, span = cam * pixel;
    vec2 dx = vec2(4.0 * pixel.x, 0.0), dy = vec2(0.0, 4.0 * pixel.y);
    float change = 0.0;
    Patch tile;
    tile.at = at;
    anchor(at, span, tile.at, change);
    anchor(at + dx, span, tile.at, change);
    anchor(at - dx, span, tile.at, change);
    anchor(at + dy, span, tile.at, change);
    anchor(at - dy, span, tile.at, change);
    if (change < 0.065) return;
    dx *= 0.625;
    dy *= 0.625;
    tile.center = texture2D(older, tile.at).rgb;
    tile.left = texture2D(older, tile.at - dx).rgb;
    tile.right = texture2D(older, tile.at + dx).rgb;
    tile.top = texture2D(older, tile.at + dy).rgb;
    tile.bottom = texture2D(older, tile.at - dy).rgb;
    float rank = 10.0;
    vec2 v = best;
    seek(tile, best, v, rank);
    if (rank < 0.018) return;
    float initial = rank;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x)
            seek(tile, cam + 5.0 * vec2(float(x), float(y)), v, rank);
    for (int i = 0; i < 2; ++i) {
        float step = i == 0 ? 2.0 : 1.0;
        vec2 base = v;
        seek(tile, base + vec2(step, 0.0), v, rank);
        seek(tile, base - vec2(step, 0.0), v, rank);
        base = v;
        seek(tile, base + vec2(0.0, step), v, rank);
        seek(tile, base - vec2(0.0, step), v, rank);
    }
    vec2 dest = tile.at + v * pixel;
    if (rank + 0.012 < initial && rank < 0.085 && length((tile.at - uv) / pixel + 0.5 * v) < 12.0 &&
            all(greaterThanEqual(dest, dx + dy)) && all(lessThanEqual(dest, 1.0 - dx - dy))) {
        best = v;
        rgb = 0.5 * (texture2D(older, uv - 0.5 * v * pixel).rgb + texture2D(newer, uv + 0.5 * v * pixel).rgb);
    }
}

void main() {
    vec2 cam = decode(texture2D(pan, uv).rg);
    vec2 best = cam;
    mediump vec3 rgb;
    float camDiff;
    float err = cost(cam, rgb, camDiff);
#ifdef LONG_PAIR
    // A camera warp can match a blank road perfectly while erasing the object crossing it.
    if (err > 0.002 || length(cam) > 2.0) {
#else
    if (err > 0.002) {
#endif
        choose(decode(texture2D(field, uv).rg), best, err, rgb);
        choose(decode(texture2D(field, (floor(uv * grid) + 0.5) / grid).rg), best, err, rgb);
        choose(vec2(0.0), best, err, rgb);
    }
#ifdef LONG_PAIR
    if (err > 0.012 || (length(cam) > 4.0 && err > -0.018)) {
#else
    if (err > 0.012) {
#endif
        vec2 cell = floor(uv * grid) + 0.5;
        vec2 side = sign(uv * grid - cell);
        choose(decode(texture2D(field, (cell + vec2(side.x, 0.0)) / grid).rg), best, err, rgb);
        choose(decode(texture2D(field, (cell + vec2(0.0, side.y)) / grid).rg), best, err, rgb);
        choose(decode(texture2D(field, (cell + side) / grid).rg), best, err, rgb);
    }
    float camSpeed = max(abs(cam.x), abs(cam.y));
    if (err > 0.005 && camSpeed > 2.0) {
        choose(1.5 * cam, best, err, rgb);
        choose(2.0 * cam, best, err, rgb);
        choose(2.75 * cam, best, err, rgb);
    }
    for (int pass = 0; pass < 2; ++pass) {
        if (err <= 0.005 || (pass == 1 && err < 0.013)) break;
        vec2 step = adjust(best);
        vec2 cand = best + clamp(step, vec2(-2.0), vec2(2.0));
        mediump vec3 color;
        float change;
        float next = cost(cand, color, change);
        if (next >= err) break;
        best = cand;
        err = next;
        rgb = color;
        if (max(abs(step.x), abs(step.y)) < 0.4) break;
    }
    vec2 axis = camSpeed < 1.0 ? best : cam;
    float speed = max(abs(axis.x), abs(axis.y));
#ifdef LONG_PAIR
    if (speed >= 1.0 && (err > 0.006 || (speed > 6.0 && err > -0.035))) ridge(cam, axis / speed, best, rgb);
#else
    if (speed >= 1.0 && (err > 0.006 || speed > 6.0)) ridge(cam, axis / speed, best, rgb);
#endif
    if (camSpeed < 1.5 && camDiff > 0.004) track(cam, best, rgb);
    vec2 guide = vec2(dot(rgb, luma), 0.5 + 0.5 * (rgb.r - rgb.b));
    vec2 code = codeVec(best);
    gl_FragColor = vec4((128.0 + code) / 255.0, guide);
}
