// SPDX-License-Identifier: MIT
#include "audioprofile.h"

#include <algorithm>

namespace audio {

double quantumNs(const Point &p)
{
    if (p.rateDenom == 0 || p.duration <= 0)
        return 0;
    return double(p.duration) * p.rateNum * 1e9 / p.rateDenom;
}

uint32_t quantumFrames(const Point &p)
{
    return uint32_t(p.duration * p.rateNum);
}

uint32_t rateHz(const Point &p)
{
    return p.rateDenom;
}

int64_t waitNs(const Block &b)
{
    return b.signal > 0 && b.awake >= b.signal ? b.awake - b.signal : -1;
}

int64_t busyNs(const Block &b)
{
    return b.awake > 0 && b.finish >= b.awake ? b.finish - b.awake : -1;
}

int64_t graphNs(const Point &p)
{
    if (!p.hasDriver || busyNs(p.driver) < 0 || waitNs(p.driver) < 0)
        return -1;
    int64_t last = p.driver.finish;
    for (const Block &f : p.followers) {
        // An async follower's times are of the cycle before.
        if (!f.async && f.finish >= p.driver.signal && busyNs(f) >= 0)
            last = std::max(last, f.finish);
    }
    return last - p.driver.signal;
}

} // namespace audio
