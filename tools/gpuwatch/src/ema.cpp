// SPDX-License-Identifier: MIT
#include "ema.h"

double Ema::update(int64_t t_ns, double x)
{
    if (std::isnan(x)) {
        m_haveValue = false;
        return x;
    }
    if (!m_haveValue || t_ns <= m_last) {
        m_value = x;
    } else {
        const double dt = double(t_ns - m_last) / 1e9;
        const double alpha = 1.0 - std::exp(-dt / m_tau);
        m_value += alpha * (x - m_value);
    }
    m_last = t_ns;
    m_haveValue = true;
    return m_value;
}
