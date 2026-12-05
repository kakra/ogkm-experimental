// SPDX-License-Identifier: MIT
#include "activity.h"

#include <algorithm>
#include <cmath>

Activity::Activity(int64_t afterglow_ns, int64_t window_ns)
    : m_afterglow(afterglow_ns)
    , m_window(window_ns)
{
}

void Activity::add(int64_t t_ns, bool active, int64_t interval_ns)
{
    m_samples.push_back({t_ns, std::max<int64_t>(interval_ns, 0), active});
    if (active)
        m_lastActive = t_ns;
    while (!m_samples.empty() && m_samples.front().t_ns < t_ns - m_window)
        m_samples.pop_front();
}

Activity::Level Activity::level(int64_t now_ns) const
{
    if (!m_samples.empty() && m_samples.back().active)
        return Level::On;
    if (m_lastActive >= 0 && now_ns - m_lastActive <= m_afterglow)
        return Level::Afterglow;
    return Level::Off;
}

double Activity::activeShare(int64_t now_ns) const
{
    int64_t total = 0, active = 0;
    for (const auto &s : m_samples) {
        if (s.t_ns < now_ns - m_window)
            continue;
        total += s.interval_ns;
        if (s.active)
            active += s.interval_ns;
    }
    return total > 0 ? double(active) / double(total) : std::nan("");
}

double Glow::update(int64_t now_ns, bool on)
{
    m_on = on;
    if (on)
        m_last = now_ns;
    return level(now_ns);
}

double Glow::level(int64_t now_ns) const
{
    if (m_on)
        return 1.0;
    if (m_last < 0)
        return 0.0;
    const int64_t since = now_ns - m_last;
    if (since <= kGlowHold)
        return 0.5;
    if (since >= kGlowHold + kGlowFade)
        return 0.0;
    // Eases out: quick at first, gently at the end.
    const double left = 1.0 - double(since - kGlowHold) / double(kGlowFade);
    return 0.5 * left * left;
}

bool Glow::fading(int64_t now_ns) const
{
    return m_last >= 0 && !m_on && now_ns - m_last < kGlowHold + kGlowFade;
}
