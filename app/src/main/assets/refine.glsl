#ifdef FINE_GRID
vec2 uv;
#else
varying vec2 uv;
#endif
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
    // A plain surface can match both frames even when a thin feature crosses the tile.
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

#ifdef FINE_PICK
vec2 seed_at(int i, vec2 cam) {
    if (i == 0) return cam;
    if (i == 1) return decode(texture2D(field, uv).rg);
    if (i == 3) return vec2(0.0);
    if (i >= 7) return (i == 7 ? 1.5 : i == 8 ? 2.0 : 2.75) * cam;
    vec2 cell = floor(uv * grid) + 0.5;
    vec2 side = sign(uv * grid - cell);
    if (i == 4) cell.x += side.x;
    if (i == 5) cell.y += side.y;
    if (i == 6) cell += side;
    return decode(texture2D(field, cell / grid).rg);
}
#endif
