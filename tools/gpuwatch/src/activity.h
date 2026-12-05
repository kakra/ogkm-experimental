// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <deque>

// How strongly a warning shows, 0..1, from whether it holds now and when
// it last held: 1 while it holds, half for kGlowHold after it ended, then
// fading to 0 over kGlowFade, easing out, so a short warning is seen and
// then goes gently, as the status LEDs do.
class Glow
{
public:
    static constexpr int64_t kGlowHold = 5'000'000'000LL;
    static constexpr int64_t kGlowFade = 2'000'000'000LL;

    double update(int64_t now_ns, bool on);
    // The strength at now_ns without a new state: to animate the fade
    // between two updates. 1 while it held at the last update.
    double level(int64_t now_ns) const;
    // Whether level() still changes after now_ns: held at the last update
    // or within the hold or the fade.
    bool fading(int64_t now_ns) const;
    void reset() { m_last = -1; m_on = false; }

private:
    int64_t m_last = -1;    // when it last held
    bool m_on = false;      // whether it held at the last update
};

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
