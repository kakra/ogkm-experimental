// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <deque>

// Whether something was active, sample by sample: drives an indicator LED
// that stays on while active and glows on for a while afterwards, so a
// short pulse between two redraws is not lost.
class Activity
{
public:
    enum class Level { Off, Afterglow, On };

    explicit Activity(int64_t afterglow_ns = 5'000'000'000LL, int64_t window_ns = 60'000'000'000LL);

    // A sample taken at t_ns that covers interval_ns before it.
    void add(int64_t t_ns, bool active, int64_t interval_ns);

    Level level(int64_t now_ns) const;
    // Share of the sampled time within the window before now that was
    // active, 0..1; NaN without samples in the window.
    double activeShare(int64_t now_ns) const;
    // Time of the last active sample, -1 if none.
    int64_t lastActiveNs() const { return m_lastActive; }

private:
    struct Sample
    {
        int64_t t_ns;
        int64_t interval_ns;
        bool active;
    };

    int64_t m_afterglow;
    int64_t m_window;
    std::deque<Sample> m_samples;
    int64_t m_lastActive = -1;
};
