// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

// Maps CLOCK_MONOTONIC times, such as the driver's "last hit" times, to the
// wall clock. The offset between the clocks comes from one pair of
// readings taken back to back, never from a monotonic time taken earlier
// in a refresh (the time between the two would end up in the offset and
// change with every refresh). It is kept while new pairs agree within
// kStepNs, so a time near a second boundary shows the same second on
// every refresh; a larger change (the clock was set, an NTP step, a
// suspend, which CLOCK_MONOTONIC does not count) is taken over at once.
class WallClock
{
public:
    static constexpr int64_t kStepNs = 100'000'000;

    // Takes a pair of readings of both clocks.
    void sync();
    // Takes a pair of readings, CLOCK_REALTIME and CLOCK_MONOTONIC in ns.
    void sync(int64_t realtime_ns, int64_t monotonic_ns);

    // The wall clock time of monotonic_ns in ms since the epoch; sync()
    // first.
    int64_t msecsSinceEpoch(int64_t monotonic_ns) const;
    int64_t offsetNs() const { return m_offset; }

private:
    int64_t m_offset = 0;           // CLOCK_REALTIME - CLOCK_MONOTONIC
    bool m_synced = false;
};
