// SPDX-License-Identifier: MIT
#include "wallclock.h"

#include <ctime>

namespace {

int64_t readNs(clockid_t clock)
{
    timespec ts;
    clock_gettime(clock, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

int64_t floorDiv(int64_t a, int64_t b)
{
    const int64_t q = a / b;
    return (a % b != 0 && (a < 0) != (b < 0)) ? q - 1 : q;
}

} // namespace

void WallClock::sync()
{
    // Monotonic between two realtime readings: their mean is the realtime
    // of the monotonic reading.
    const int64_t r0 = readNs(CLOCK_REALTIME);
    const int64_t m = readNs(CLOCK_MONOTONIC);
    const int64_t r1 = readNs(CLOCK_REALTIME);
    sync(r0 + (r1 - r0) / 2, m);
}

void WallClock::sync(int64_t realtime_ns, int64_t monotonic_ns)
{
    const int64_t offset = realtime_ns - monotonic_ns;
    const int64_t moved = offset - m_offset;
    if (!m_synced || moved > kStepNs || moved < -kStepNs)
        m_offset = offset;
    m_synced = true;
}

int64_t WallClock::msecsSinceEpoch(int64_t monotonic_ns) const
{
    return floorDiv(monotonic_ns + m_offset, 1'000'000);
}
