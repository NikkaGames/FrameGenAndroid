#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

struct Sample {
    int64_t older, newer;
    float phase;

    bool same_pair(const Sample& b) const { return older == b.older && newer == b.newer; }

    bool operator==(const Sample& b) const {
        return same_pair(b) && phase == b.phase;
    }
};

class Timing {
public:
    // A pan can span a repeated image while two newer captures are already queued.
    static constexpr int slots = 5;
    static bool long_gap(int fps) { return fps <= 36; }

    Timing(int fps, float hz) : input(std::llround(1e9 / fps)), low_fps(long_gap(fps)), period(input) {
        set_rate(hz);
        std::fill(gaps, gaps + window, input);
    }

    static float limit(float hz) { return std::min(hz, 185.0f); }
    bool can_mix() const { return output < input - input / 200; }

    bool retune(const Timing& next) {
        if (!use_pts || !next.use_pts || low_fps != next.low_fps || !stamp_at ||
                output != next.output || mode_ns != next.mode_ns) return false;
        // Both rates use the same producer clock and motion pipeline. Captures
        // already queued for presentation keep their timestamps and slot IDs.
        input = next.input;
        next_src = stamp_at + input;
        period = input;
        hint = unit = next.hint;
        aligned = false;
        look_lag = 0;
        reset_stride();
        return true;
    }

    void set_rate(float hz, float panel = 0.0f) {
        const float target = limit(hz);
        const int64_t step = std::llround(1e9 / target);
        const int scans = int(std::lround(double(input) / step));
        const float ratio = panel / target;
        const bool mixed = panel > 0.0f && std::abs(ratio - std::max(1.0f, std::round(ratio))) > 0.005f * ratio;
        // Even a 2x output has uneven capture arrivals on a nondivisible panel.
        const bool timed = step < input && (low_fps || mixed || std::abs(input - scans * step) > step / 100);
        const int64_t raster = mixed && panel > target && timed ? std::llround(1.0e9 / panel) : 0;
        const bool changed = raster != mode_ns || step != output;
        if (changed) {
            mode_ns = panel_ns = raster;
            reset_mix();
        }
        const int ticks = int(std::floor(input * panel / 1.0e9));
        const int64_t sub = ticks >= 2 ? std::llround(ticks * 1.0e9 / panel) : 0;
        const int64_t grid = timed && sub < input - input / 20 ? sub : 0;
        if (grid != hint || timed != use_pts || (low_fps && changed)) {
            hint = unit = grid;
            aligned = false;
            look_lag = 0;
            reset_stride();
        }
        follow = hz - target < 0.001f;
        if (step == output && timed == use_pts) return;
        output = step;
        use_pts = timed;
        prime = use_pts;
        reset_pause();
        held = -1;
        cycle = 0;
        lead = 0;
        next_out = 0;
    }

    bool due(int64_t now) {
        int64_t gap = now - last_tick;
        view_off = 0;
        if (mode_ns && (gap > pause_ns || gap <= 0)) reset_mix();
        if (last_tick && gap > 0 && gap < 100000000) {
            // A missed callback spans two scans. Keep the playback delay stable across it.
            int64_t gaps[] = {gap, prev_gap, last_gap};
            std::sort(gaps, gaps + 3);
            scan += (gaps[1] - scan) / 8;
            prev_gap = last_gap;
            last_gap = gap;
            if (mode_ns) {
                const int64_t scans = std::max<int64_t>(1, (gap + panel_ns / 2) / panel_ns);
                const int64_t each = gap / scans;
                if (std::abs(each - mode_ns) < mode_ns / 32) panel_ns += (each - panel_ns) / 8;
            }
        }
        prev_tick = last_tick;
        last_tick = now;
        // The nominal 165 Hz mode can scan at 165.67 Hz. Let each matching
        // physical scan through without accumulating a periodic one-scan hold.
        if (follow && std::abs(scan - output) <= output / 200 &&
                std::abs(gap - output) <= output / 200) {
            next_out = now + output;
            return true;
        }
        if (!next_out) next_out = now;
        const int64_t early = std::min(scan, output) / 2;
        if (now + early < next_out) {
            gated_at = now;
            return false;
        }
        // Keep one missed slot available. Android may already have paced the callback
        // stream to the target on a faster panel, with alternating short and long scans.
        next_out = std::max(next_out + output, now);
        if (mode_ns) {
            // With Android-paced callbacks the first callback can be anywhere
            // within a scan of the deadline. Their phase bounds locate the next one.
            offsets[mix_idx] = now - (next_out - output);
            mix_idx = (mix_idx + 1) % mix_len;
            int64_t gate = early;
            if (now - gated_at >= 500000000) {
                const auto bounds = std::minmax_element(offsets, offsets + mix_len);
                gate = (panel_ns - *bounds.first - *bounds.second) / 2;
            }
            const int64_t scans = std::max<int64_t>(1, (next_out - now - gate + panel_ns - 1) / panel_ns);
            // One image covers all these scans. Sample their mean time.
            view_off = (scans - 1) * panel_ns / 2;
        }
        return true;
    }

    // Downsample faster producer queues on an absolute clock, including fractional ratios.
    bool accept(int64_t stamp) {
        if (stamp <= 0 || stamp == seen) return false;
        bool reset = !next_src || stamp < seen;
        const int64_t gap = reset ? input : stamp - seen;
        if (reset) {
            next_src = stamp;
            stamp_at = 0;
        }
        seen = stamp;
        // Use half a producer interval to pick the nearest buffer. A fast capture queue
        // needs a tighter window than a jittery game running at its declared rate.
        const int64_t early = (std::min(gap, input) - 1) / 2;
        if (stamp + early < next_src) return false;
        next_src = std::max(next_src + input, stamp);
        return true;
    }

    int push(int64_t now) { return push(now, now); }

    int push(int64_t now, int64_t arrival) {
        const int64_t gap = seen - stamp_at;
        const bool cut = !stamp_at || now - latched > pause_ns || gap > pause_ns;
        if (cut) {
            first = last + 1;
            prime = use_pts;
            reset_pause();
            held = -1;
            cycle = 0;
            lead = 0;
            wide_at = -1;
            seen_wide = -1;
            reset_stride();
            look_lag = 0;
            aligned = false;
            unit = hint;
        }
        const int64_t time = map_pts(use_pts ? arrival : now, gap, cut);
        stamp_at = seen;
        latched = now;
        if (last >= 0) {
            if (cut) {
                std::fill(gaps, gaps + window, input);
                std::fill(ages, ages + window, 0);
            } else {
                gaps[last % window] = use_pts ? gap : time - pts[last % slots];
                // This was the last scan that had to play without the new buffer.
                ages[last % window] = prev_tick - pts[last % slots];
                if (last > first) {
                    const int a = int((last - 1) % slots);
                    ready[last % window] = now + scan - (stride_on() ? knots[a] : pts[a]);
                }
            }
            const int64_t* spans = use_pts ? ages : gaps;
            span = *std::max_element(spans, spans + window);
            // The game's declared limit and the cadence actually arriving from the compositor can differ.
            int64_t sum = 0;
            for (int i = 0; i < 6; ++i) sum += gaps[(last + window - i) % window];
            period = std::max(input, std::min(2 * input, sum / 6));
            if (use_pts) {
                fit_grid();
                // One late buffer can skew a single gap. Check the cadence over three groups.
                int64_t groups[3] = {};
                for (int i = 0; i < window; ++i) groups[i / 8] += gaps[(last + window - i) % window];
                std::sort(groups, groups + 3);
                steady = std::abs(groups[1] - 8 * input) <= jitter();
            }
        }
        int slot = int(++last % slots);
        extras[last % window] = 0;
        pts[slot] = time;
        hidden[slot] = false;
        bend[slot] = 0;
        place(last);
        return slot;
    }

    bool has_next(int64_t frame) const {
        return use_pts && frame >= first && frame < last && frame >= last - slots + 1;
    }

    int64_t probe_id() const { return output < input && last >= first + 3 ? last : -1; }
    bool wide_probe() const { return use_pts; }
    bool split() const { return low_fps && 3 * output <= input + input / 100; }
    bool stride_on() const { return low_fps && use_pts; }

    bool on_grid() const { return aligned; }

    // Zero identifies the capture-grid probe. Image votes count extra half steps.
    bool stretch(int64_t id, int extra = 0) {
        // The following image confirms that this was a single large camera move.
        if ((extra ? !stride_on() : !aligned) || id < first + 2 || id < last - 2 || id >= last ||
                id <= seen_wide || held >= id - 1) return false;
        const int64_t prior = seen_wide;
        seen_wide = id;
        const int p = int((id - 2) % slots), a = int((id - 1) % slots), b = int(id % slots);
        if (hidden[a] || hidden[b]) return false;
        int64_t step = unit, duration = 2 * unit;
        if (extra) {
            if (pause_at >= first && id - pause_at <= pause_gap + 1) return false;
            const bool recent = prior >= first && id - prior < window && extras[prior % window];
            extras[id % window] = extra;
            if (!recent) return false;
            stride_at = id;
            int total = 0;
            for (int weight : extras) total += weight;
            // Measure ordinary travel time from a window of half-step votes.
            // A longer move borrows from the following ordinary poses.
            step = 2 * window * input / (2 * window + total);
            duration = (2 + extra) * step / 2;
        }
        const int64_t end = std::min(pts[b] + input, knots[a] + duration);
        if (played >= knots[b] || end <= knots[b]) return false;
        // A capture stall can precede the large move by one image. Transfer
        // its surplus time while both boundaries are still ahead of playback.
        if (!extra && prior != id - 1 && !hidden[p] && !bend[a] && gaps[(id - 2) % window] > 5 * unit / 2 &&
                knots[a] - knots[p] > 3 * unit / 2) {
            const int64_t begin = std::max({knots[p] + unit, knots[a] - unit, played + output});
            if (begin < knots[a]) retime(p, a, begin);
        }
        retime(a, b, end);
        wide_at = id;
        tail = step;
        for (int64_t i = id + 1; i <= last; ++i) place(i);
        return true;
    }

    bool near_hold(int64_t id) const {
        const int64_t dist = id - held;
        if (!cycle || held < first || dist < 3 || dist > 5 * cycle) return false;
        // A coalesced capture can shift the next repeat by one image.
        const int64_t turns = (dist + cycle / 2) / cycle;
        return turns > 0 && std::abs(dist - turns * cycle) <= 1;
    }

    bool hold(int64_t id) {
        if (!use_pts || id < first + 3 || id < last - 1 || id > last) return false;
        const int p = int((id - 2) % slots), a = int((id - 1) % slots), h = int(id % slots);
        if (id <= held || hidden[p] || hidden[a] || !one_step(pts[a] - pts[p]) ||
                !one_step(pts[h] - pts[a]) || played >= knots[h]) return false;
        reset_pause();
        const int64_t dist = id - held;
        if (!near_hold(id) || dist <= cycle + 1)
            cycle = held >= first && dist >= 3 && dist < spread ? int(dist) : 0;
        held = id;
        wide_at = -1;
        reset_stride();
        retime(p, a, cycle ? std::max(knots[a], pts[a] + input / 2) : knots[a] + input / spread);
        hidden[h] = true;
        if (last == id + 1) place(last);
        return true;
    }

    bool repeat(int64_t id) {
        if (id < first + 2 || id <= pause_seen || id < last - 2 || id >= last ||
                (held >= first && id - held < 4)) return false;
        const int64_t dist = id - pause_seen;
        const int turns = pause_gap ? int((dist + pause_gap / 2) / pause_gap) : 0;
        // Missed confirmations can make the first measured interval a multiple of the actual one.
        const bool shorter = dist >= 3 && dist < pause_gap - 1 &&
                (std::abs(2 * dist - pause_gap) <= 1 || std::abs(3 * dist - pause_gap) <= 1);
        const bool regular = shorter || (turns >= 1 && turns <= 3 && std::abs(dist - turns * pause_gap) <= 1);
        if (shorter) pause_gap = int(dist);
        const bool train = pause_seen >= first && dist >= 3 && dist <= 32;
        pause_seen = id;
        if (!regular) {
            pause_gap = train ? int(dist) : 0;
            pause_at = -1;
            return false;
        }
        const int a = int((id - 1) % slots), b = int(id % slots), c = int((id + 1) % slots);
        const int64_t span = pts[c] - pts[a];
        if (span < 3 * input / 2 || span > 5 * input / 2 || hidden[a] || hidden[b]) return false;
        pause_at = id;
        if (knots[b] <= played || knots[c] <= played) return false;
        // The held pose belongs halfway between its two observations. Only
        // the recurring pattern earns extra lookahead on integer-rate output.
        int64_t prev = id - 2;
        if (hidden[prev % slots]) --prev;
        if (prev < std::max(first, last - slots + 1)) return false;
        retime(int(prev % slots), a, std::max(knots[a], pts[a] + (pts[b] - pts[a]) / 2));
        hidden[b] = true;
        wide_at = -1;
        reset_stride();
        lead = 0;
        cycle = 0;
        for (int64_t i = id + 1; i <= last; ++i) place(i);
        return true;
    }

    int64_t next(int64_t frame) const {
        if (!has_next(frame)) return -1;
        const int64_t id = frame + 1;
        if (!hidden[id % slots]) return id;
        return id < last ? id + 1 : -1;
    }

    Sample at(int64_t now, bool mix_ok = true) {
        if (last < 0) return {-1, -1, 1.0f};
        if (now == last_tick) now += view_off;
        const int64_t step = std::max(scan, output);
        const bool repeats = pause_at >= first && last - pause_at <= 2 * pause_gap + 2;
        const int64_t snap = use_pts || repeats ? 1000 : std::min<int64_t>(1000000, step / 6);
        const int64_t elapsed = now - play_at;
        play_at = now;
        if (!mix_ok || !can_mix() || (!repeats && step >= period * 0.98 && span <= step + snap)) {
            played = pts[last % slots];
            prime = use_pts;
            return {last, last, 1.0f};
        }
        // Cover recent misses with at most two estimated source intervals.
        const int64_t delay = std::max(period, std::min(2 * period, span));
        int64_t lag;
        if (use_pts) {
            // Keep a second source interval for late buffers and preparing the next motion field.
            lag = std::max(2 * input, delay + output / 2);
            if (look_lag > 0)
                lag = std::max(input, std::min({look_lag, lag + input, 3 * input + output}));
        } else {
            const int scans = std::max(1, int(std::ceil(double(delay) / step - 0.025)));
            lag = scans * step;
        }
        if (repeats) lag = std::max(lag, 2 * input + step);
        const int64_t want = now - lag;
        if (!played || elapsed > pause_ns || prime) {
            played = std::max(played, want);
            prime = use_pts && played > want;
        } else if (elapsed > 0) {
            // Grow or drain the buffer over several scans without freezing or rewinding motion.
            const int64_t slew = elapsed / (use_pts ? 64 : (repeats ? 5 : 2));
            played += std::max(elapsed - slew, std::min(want - played, elapsed + slew));
        }
        const int keep = use_pts ? slots : slots - 1;
        int64_t head = std::max(first, last - keep + 1);
        while (head < last && hidden[head % slots]) ++head;
        if (played <= knots[head % slots] + snap) return {head, head, 1.0f};
        int64_t prev = head;
        for (int64_t i = head + 1; i <= last; ++i) {
            int slot = int(i % slots);
            if (hidden[slot]) continue;
            const int64_t b = knots[slot];
            if (played >= b - snap) {
                if (played <= b + snap) return {i, i, 1.0f};
                prev = i;
                continue;
            }
            if (pts[slot] - pts[prev % slots] > pause_ns) return {prev, prev, 1.0f};
            const float phase = phase_at(int(prev % slots), slot, played);
            if (phase >= 1.0f) return {i, i, 1.0f};
            return {prev, i, phase};
        }
        // A sustained stop still ends on the most recent real image.
        if (hidden[last % slots] && played >= pts[last % slots]) return {last, last, 1.0f};
        return {prev, prev, 1.0f};
    }

private:
    static constexpr int spread = 8;
    int cycle = 0;
    int pause_gap = 0;
    int64_t pause_seen = -1, pause_at = -1;
    int64_t held = -1, lead = 0;
    int64_t hint = 0, unit = 0, tail = 0, wide_at = -1, seen_wide = -1;
    int64_t stride_at = -1;
    static constexpr int window = 24;
    uint8_t extras[window] = {};
    bool aligned = false;
    int64_t knots[slots] = {}, bend[slots] = {};
    float phase0[slots] = {};
    bool hidden[slots] = {};

    bool one_step(int64_t gap) const { return gap >= 3 * input / 4 && gap <= 5 * input / 4; }

    void reset_pause() {
        pause_seen = pause_at = -1;
        pause_gap = 0;
    }

    void reset_stride() {
        stride_at = -1;
        std::fill_n(extras, window, 0);
    }

    bool fits(int64_t step) const {
        if (!step) return false;
        int single = 0, twice = 0;
        for (int64_t gap : gaps) {
            if (std::abs(gap - step) < step / 9) {
                ++single;
            } else if (std::abs(gap - 2 * step) < step / 9) {
                ++twice;
            }
        }
        return single >= window / 3 && twice >= 2 && single + twice >= (aligned ? 17 : 20);
    }

    void fit_grid() {
        aligned = fits(unit);
        if (!aligned) {
            // A mirror can keep its own cadence when the physical panel changes.
            // Look for short captures and their doubles in producer time.
            int count = 0, twice = 0;
            int64_t sum = 0;
            for (int64_t gap : gaps) {
                if (gap >= 3 * input / 4 && gap <= 19 * input / 20) {
                    sum += gap;
                    ++count;
                } else if (gap >= 3 * input / 2 && gap <= 19 * input / 10) {
                    ++twice;
                }
            }
            if (count >= window / 3 && twice >= 2 && fits(sum / count)) {
                unit = sum / count;
                aligned = true;
            } else {
                unit = hint;
            }
        }
        if ((aligned || (stride_at >= first && last - stride_at <= window)) && last >= first + window) {
            // The GPU checks A→B after C arrives. Measure when that answer
            // can be polled relative to A, including the next display callback.
            int64_t age[window];
            std::copy_n(ready, window, age);
            int64_t* q = age + 3 * window / 4;
            std::nth_element(age, q, age + window);
            look_lag = *q;
        } else {
            look_lag = 0;
        }
    }

    float phase_at(int a, int b, int64_t t) const {
        if (t >= knots[b]) return 1.0f;
        const int64_t at = bend[b];
        if (at && t >= at)
            return phase0[b] + (1.0f - phase0[b]) * float(t - at) / float(knots[b] - at);
        return float(t - knots[a]) / float(knots[b] - knots[a]);
    }

    void retime(int a, int b, int64_t end) {
        // Preserve the displayed phase when the same segment is adjusted again.
        const int64_t at = std::max(knots[a], std::min(knots[b], played));
        phase0[b] = phase_at(a, b, at);
        bend[b] = at;
        knots[b] = end;
    }

    void place(int64_t id) {
        const int slot = int(id % slots);
        const int64_t raw = pts[slot];
        const int64_t age = id - pause_at;
        if (pause_at >= first && age > 0 && age < pause_gap + 4) {
            // Distribute a repeat across the observed cycle. Without another
            // confirmed repeat, taper the remaining offset over four captures.
            const int64_t offset = age < pause_gap ?
                    input * (2 * age - (pause_gap - 1)) / (2 * (pause_gap - 1)) :
                    input * (pause_gap + 3 - age) / 8;
            knots[slot] = std::max(knots[(id - 1) % slots] + 1, raw + offset);
            return;
        }
        if (wide_at >= first && id > wide_at) {
            const int64_t end = knots[(id - 1) % slots] + tail;
            if (end > raw) {
                knots[slot] = end;
                return;
            }
            wide_at = -1;
        }
        const int64_t dist = id - held;
        if (cycle && dist >= 1 && dist <= 2 * cycle - 2) {
            if (one_step(raw - pts[(id - 1) % slots])) {
                // Delay the poses leading into a recurring hold. Leave at least
                // 1.5 source intervals for the move across it, which can include catch-up.
                const int weight = std::min({int(dist) - 1, cycle - 2, 2 * cycle - 2 - int(dist)});
                knots[slot] = raw + input * weight / (2 * (cycle - 2));
                lead = 0;
                return;
            }
            cycle = 0;
        }
        if (held >= first && id == held + 1) {
            const int h = int(held % slots);
            const int64_t gap = raw - pts[h];
            if (one_step(gap)) {
                // Remove the repeated pose from the playback clock. Recent capture
                // ages limit how far the following move can advance using buffered images.
                const int64_t want = knots[(held - 1) % slots] + gap + input / spread;
                const int64_t room = std::max<int64_t>(0, 2 * input - span);
                lead = std::max<int64_t>(0, std::min(raw - want, std::min(input - input / spread, room)));
            } else {
                hidden[h] = false;
                lead = 0;
            }
        } else {
            lead = std::max<int64_t>(0, lead - input / spread);
        }
        knots[slot] = raw - lead;
    }

    static constexpr int64_t pause_ns = 100000000;
    int64_t input;
    const bool low_fps;
    int64_t output = 0;
    bool use_pts = false, follow, prime, steady = true;
    int64_t last_tick = 0, next_out = 0, next_src = 0, seen = 0, scan = 16666667;
    int64_t prev_gap = 16666667, last_gap = 16666667;
    int64_t gaps[window] = {}, ages[window] = {}, span = 0, period;
    int64_t ready[window] = {}, look_lag = 0;
    int64_t prev_tick = 0;
    static constexpr int mix_len = 64;
    int mix_idx = 0;
    int64_t mode_ns = 0, panel_ns = 0, gated_at = 0, view_off = 0, offsets[mix_len] = {};
    int64_t stamp_at = 0, media = 0, latched = 0;
    int64_t pts[slots] = {}, last = -1, first = 0, played = 0, play_at = 0;

    int64_t jitter() const { return low_fps ? std::max(output, input / 2) : output; }

    void reset_mix() {
        std::fill_n(offsets, mix_len, 0);
        mix_idx = 0;
        view_off = gated_at = next_out = 0;
    }

    int64_t map_pts(int64_t now, int64_t gap, bool cut) {
        if (!use_pts || cut) {
            // SurfaceTexture timestamp epochs are producer-specific.
            media = now;
            return now;
        }
        // Anchor producer time to acquisition. A delayed vsync callback can be
        // older than the buffer it just latched, especially after a rate change.
        media = std::min(media + gap, now + input);
        const int64_t prev = pts[last % slots];
        const int64_t skew = media - (prev + input);
        if (aligned && gap <= 2 * unit + unit / 5 && std::abs(skew) <= 2 * input)
            return prev + input + skew / 16;
        // Below two callbacks per game frame, a single latch can skip a pose
        // even during normal play. Count elapsed source slots across that latch.
        const bool sparse = low_fps && scan > input / 2 + input / 100;
        const int64_t band = sparse ? input / 3 : jitter();
        const int64_t elapsed = media - prev;
        int64_t stride = input;
        if (sparse) {
            stride = std::max<int64_t>(1, (elapsed + input / 2) / input) * input;
        } else if (steady) {
            // Judge a missing game frame against the stream clock, including prior delivery skew.
            // At 30 FPS a late pose can be followed by an early one. Use its phase
            // on the producer clock to distinguish the delay from a missing pose.
            const int64_t late = std::max(low_fps ? 3 * input / 4 : input / 2, band);
            if ((!low_fps && gap > input + input / 2) || elapsed > input + late)
                stride = std::max<int64_t>(1, (elapsed + input / 2) / input) * input;
        } else {
            const int64_t count = std::max<int64_t>(1, (gap + input / 2) / input);
            stride = count * input;
            if (std::abs(gap - stride) > band || (count > 1 && std::abs(elapsed - stride) > band))
                stride = gap;
        }
        const int64_t next = prev + stride;
        const int64_t error = media - next;
        const int gain = sparse ? 8 : (steady ? 16 : 4);
        return next + (error - std::max(-band, std::min(error, band))) / gain;
    }
};
