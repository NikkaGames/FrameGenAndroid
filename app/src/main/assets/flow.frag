varying vec2 uv;
uniform sampler2D older;
uniform sampler2D newer;
uniform sampler2D colorA;
uniform sampler2D colorB;
uniform sampler2D coarse;
uniform sampler2D pan;
uniform vec2 cell;
uniform vec2 pixel;

float cost(vec2 shift) {
    vec2 halfMove = 0.5 * shift * pixel;
    vec4 diff = abs(texture2D(older, uv - halfMove) - texture2D(newer, uv + halfMove));
    return dot(diff, vec4(0.25)) + dot(shift, shift) * 0.000003;
}

void probe(vec2 shift, inout vec2 best, inout float score) {
    float trial = cost(shift);
    if (trial < score) {
        best = shift;
        score = trial;
    }
}

vec3 diffAt(vec2 p, vec2 d) {
    return abs(texture2D(colorA, p - d).rgb - texture2D(colorB, p + d).rgb);
}

float fineCost(vec2 shift) {
    vec2 d = 0.5 * shift * pixel;
    vec3 diff = diffAt(uv, d) + diffAt(uv + pixel * vec2(-3.0, 2.0), d)
              + diffAt(uv + pixel * vec2(2.0, 3.0), d) + diffAt(uv + pixel * vec2(4.0, -3.0), d);
    return dot(diff, vec3(0.25, 0.5, 0.25)) * 0.25 + min(dot(shift, shift), 512.0) * 0.000003;
}

void fine(vec2 shift, inout vec2 best, inout float score) {
    float trial = fineCost(shift);
    if (trial < score) {
        best = shift;
        score = trial;
    }
}

vec2 region(vec2 pos) {
    return unpackVec(floor(texture2D(coarse, pos).rg * 255.0 + 0.5) - 128.0);
}

vec2 neighbor(vec2 pos, vec2 seed, inout vec2 best, inout float score) {
    vec2 cand = region(pos);
    if (any(notEqual(cand, seed)) && any(notEqual(cand, best))) fine(cand, best, score);
    return cand;
}

void writeVec(vec2 shift) {
    vec2 code = codeVec(shift);
    gl_FragColor = vec4((128.0 + code) / 255.0, 0.0, 1.0);
}

void main() {
    vec2 best = vec2(0.0);
    float score = cost(best);
    vec2 code = texture2D(pan, uv).rg * 255.0 - 128.0;
    vec2 camera = readVec(code);
    float camCost = fineCost(camera);
    if (camCost < 0.023 && (any(greaterThan(abs(camera), vec2(0.25))) || score < 0.005)) {
        writeVec(camera);
        return;
    }
    vec2 seed = region(uv);
    if (score <= 0.005 && any(notEqual(seed, vec2(0.0))) && fineCost(seed) < 0.007) {
        writeVec(seed);
        return;
    }
    if (score > 0.005) {
        float seedCost = fineCost(seed);
        vec2 pick = seed, pos = uv - 0.5 * seed * pixel;
        vec4 row_a = seed.xyxy, row_b = seed.xyxy;
        if (seedCost > 0.005) {
            row_a.xy = neighbor(pos, seed, pick, seedCost);
            vec2 stepDir = sign(fract(pos / cell) - 0.5) * cell;
            row_a.zw = neighbor(pos + vec2(stepDir.x, 0.0), seed, pick, seedCost);
            row_b.xy = neighbor(pos + vec2(0.0, stepDir.y), seed, pick, seedCost);
            row_b.zw = neighbor(pos + stepDir, seed, pick, seedCost);
        }
        if (seedCost < 0.005 && seedCost < score) {
            writeVec(pick);
            return;
        }
        // Check independent coarse candidates before refining a local minimum.
        for (int y = -2; y <= 2; ++y) {
            for (int x = -2; x <= 2; ++x) {
                probe(8.0 * vec2(float(x), float(y)), best, score);
            }
        }
        float stride = 4.0;
        for (int level = 0; level < 2; ++level) {
            vec2 base = best;
            probe(base + vec2(stride, 0.0), best, score);
            probe(base - vec2(stride, 0.0), best, score);
            base = best;
            probe(base + vec2(0.0, stride), best, score);
            probe(base - vec2(0.0, stride), best, score);
            stride *= 0.5;
        }
        // Resolve single-pixel motion and match confidence from the original RGB frames.
        if (all(equal(best, camera))) {
            score = camCost;
        } else if (all(equal(best, pick))) {
            score = seedCost;
        } else {
            score = fineCost(best);
        }
        fine(vec2(0.0), best, score);
        vec2 base = best;
        fine(base + vec2(1.0, 0.0), best, score);
        fine(base - vec2(1.0, 0.0), best, score);
        base = best;
        fine(base + vec2(0.0, 1.0), best, score);
        fine(base - vec2(0.0, 1.0), best, score);
        if (score > 0.002) {
            if (seedCost < score) {
                best = pick;
                score = seedCost;
            }
            if (score > 0.002) {
                // The score already includes zero, the seed and the first four sampled vectors.
                // Compare returned vectors because clamping can map several tiles to the same one.
                vec2 last = vec2(0.0);
                for (int y = -1; y <= 1; ++y) {
                    for (int x = -1; x <= 1; ++x) {
                        vec2 cand = region(pos + vec2(float(x), float(y)) * cell);
                        bool repeat = all(equal(cand, last)) || all(equal(cand, seed)) || all(equal(cand, best)) ||
                                      all(equal(cand, vec2(0.0))) || all(equal(cand, row_a.xy)) ||
                                      all(equal(cand, row_a.zw)) || all(equal(cand, row_b.xy)) || all(equal(cand, row_b.zw));
                        if (!repeat) fine(cand, best, score);
                        last = cand;
                    }
                }
            }
        }
    }
    if (score > 0.005 && camCost <= score + 0.012) best = camera;
    writeVec(best);
}
