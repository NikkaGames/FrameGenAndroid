#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

class Cadence {
public:
    int observe(int64_t stamp, uint32_t queued = 0) {
        if (stamp <= 0 || stamp == last) return active;
        if (!last || stamp < last || stamp - last > 120000000) {
            blocks = index = frames = pending = 0;
            start = last = stamp;
            first = queued;
            return active;
        }
        last = stamp;
        ++frames;
        const int64_t span = stamp - start;
        // Individual capture intervals are quantized to display scans. Average several scans in each block.
        if (span < 320000000) return active;
        // The producer can enqueue several frames between output callbacks. A single notification
        // can cross a block boundary while its buffer is being latched.
        const uint32_t arrivals = queued - first;
        rates[index] = (arrivals > unsigned(frames + 1) ? arrivals : unsigned(frames)) * 1.0e9 / span;
        first = queued;
        index = (index + 1) % 4;
        frames = 0;
        start = stamp;
        if (blocks < 4 && ++blocks < 4) return active;
        double sorted[4];
        std::copy(rates, rates + 4, sorted);
        std::sort(sorted, sorted + 4);
        const double hz = 0.5 * (sorted[1] + sorted[2]);
        if (hz < 11.5 || hz > 245 || sorted[3] - sorted[0] > std::max(3.5, 0.13 * hz)) {
            pending = 0;
            return active;
        }
        constexpr int common[] = {12, 15, 18, 20, 24, 25, 30, 36, 40, 45, 48, 50, 60, 72, 75, 80,
                                  90, 96, 100, 120, 144, 165, 180, 185, 200, 240};
        int near = common[0];
        for (int fps : common)
            if (std::abs(fps - hz) < std::abs(near - hz)) near = fps;
        const int pick = std::abs(near - hz) <= hz * 0.045 ? near : int(std::lround(hz));
        if (active == pick || (active && std::abs(active - hz) < std::max(1.8, active * 0.065) &&
                (pick != near || std::abs(pick - hz) + std::max(0.25, 0.005 * hz) >= std::abs(active - hz)))) {
            pending = 0;
            return active;
        }
        if (pending && std::abs(pending - pick) <= std::max(1, pick / 40)) {
            active = pending;
            pending = 0;
        } else {
            pending = pick;
        }
        return active;
    }

private:
    int64_t last = 0, start = 0;
    uint32_t first = 0;
    int frames = 0, blocks = 0, index = 0, pending = 0, active = 0;
    double rates[4] = {};
};
