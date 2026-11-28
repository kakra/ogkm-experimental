// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>

// Exponential moving average for displayed numbers, with a time constant
// instead of a fixed factor, so it behaves the same at any sample rate:
// alpha = 1 - exp(-dt / tau). A missing value (NaN) resets it.
class Ema
{
public:
    explicit Ema(double tau_s = 1.0)
        : m_tau(tau_s)
    {
    }

    // Feeds a sample taken at t_ns and returns the smoothed value.
    double update(int64_t t_ns, double x);
    void reset() { m_haveValue = false; }

private:
    double m_tau;
    double m_value = 0;
    int64_t m_last = 0;
    bool m_haveValue = false;
};
