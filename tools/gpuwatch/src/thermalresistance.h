// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <deque>

// The temperature rise of a part (CPU package, GPU) over the intake air,
// ΔT = T - T_intake, and its thermal resistance to that air,
// R = mean(ΔT) / mean(P) over the last kWindow, in K/W, both means
// weighted by the time each sample stands for, so a stretch sampled more
// densely (a late timer catching up) does not count more.
//
// R is only given for a full window whose mean power reaches kShowShare
// of the part's limit, and kept until that mean falls below kHideShare:
// at low power the idle floor, fans that stand and the sensors'
// resolution swamp the quotient, and a load near one threshold would
// cut the line into pieces. The mean, not every sample: a game's CPU
// power drops for a moment now and then, which would keep R from ever
// showing. Fan curves and
// the heat capacity of cooler and loop still shift it, so it compares
// one setup with itself under similar load, not one cooler with another.
// Without a known limit there is no R; ΔT needs no load.
class ThermalResistance
{
public:
    static constexpr int64_t kWindow = 60'000'000'000LL;
    static constexpr double kShowShare = 0.20, kHideShare = 0.15;
    // Samples further apart (a suspend, a stall) start the window anew.
    static constexpr int64_t kMaxGap = 5'000'000'000LL;

    struct Result
    {
        double rise = NAN;          // K
        double resistance = NAN;    // K/W
    };

    // A sample taken at t_ns: the part's temperature and the intake's in
    // °C, its power and power limit in W; NaN where unknown.
    Result add(int64_t t_ns, double temp, double intake, double power, double limit);
    // Forgets the window, e.g. for another intake sensor.
    void reset();

private:
    struct Sample
    {
        int64_t t;
        double rise, power;
        double weight;  // s since the sample before; 0 for the first of a run
    };
    std::deque<Sample> m_window;
    int64_t m_since = -1;   // first sample of the window's run of readings
    bool m_shown = false;   // R given at the last sample
};
