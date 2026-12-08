// SPDX-License-Identifier: MIT
#include "thermalresistance.h"

ThermalResistance::Result ThermalResistance::add(int64_t t, double temp, double intake, double power, double limit)
{
    Result r;
    r.rise = temp - intake;
    const bool valid = !std::isnan(r.rise) && !std::isnan(power);
    const bool gap = !m_window.empty() && t - m_window.back().t > kMaxGap;
    if (!valid || gap)
        reset();
    if (!valid)
        return r;
    if (m_since < 0)
        m_since = t;
    m_window.push_back({t, r.rise, power});
    while (m_window.front().t <= t - kWindow)
        m_window.pop_front();
    if (!(limit > 0) || t - m_since < kWindow) {
        m_shown = false;
        return r;
    }
    double rise = 0, watts = 0;
    for (const Sample &s : m_window) {
        rise += s.rise;
        watts += s.power;
    }
    const double share = watts / double(m_window.size()) / limit;
    m_shown = share >= (m_shown ? kHideShare : kShowShare);
    if (m_shown)
        r.resistance = rise / watts;
    return r;
}

void ThermalResistance::reset()
{
    m_window.clear();
    m_since = -1;
    m_shown = false;
}
