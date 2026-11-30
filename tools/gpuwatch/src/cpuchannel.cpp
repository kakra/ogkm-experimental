// SPDX-License-Identifier: MIT
#include "cpuchannel.h"

#include "seriesstore.h"

#include <cmath>

CpuChannel::CpuChannel(const std::string &sys, const std::string &stat)
    : m_sensors(sys)
    , m_stat(stat)
{
    for (auto *store : {&m_packageTemp, &m_maxCoreTemp, &m_clockMean, &m_clockMax, &m_clockGhz, &m_power,
                        &m_packageThrottle, &m_coreThrottle, &m_busyStore})
        *store = std::make_unique<SeriesStore>();
}

CpuChannel::~CpuChannel() = default;

void CpuChannel::sample(int64_t now_ns, int64_t interval_ns)
{
    m_last = m_sensors.sample(now_ns);
    const CpuSensors::Sample &s = m_last;
    m_packageTemp->add(now_ns, s.packageTemp, interval_ns);
    m_maxCoreTemp->add(now_ns, s.maxCoreTemp, interval_ns);
    m_clockMean->add(now_ns, s.clockMean, interval_ns);
    m_clockMax->add(now_ns, s.clockMax, interval_ns);
    m_clockGhz->add(now_ns, s.clockMean / 1000, interval_ns);
    m_power->add(now_ns, s.power, interval_ns);
    m_packageThrottle->add(now_ns, s.packageThrottle, interval_ns);
    m_coreThrottle->add(now_ns, s.coreThrottle, interval_ns);
    if (m_sensors.hasThrottle())
        m_thermal.add(now_ns, s.packageThrottled || s.coreThrottled, interval_ns);
    if (m_sensors.hasPower() && !std::isnan(m_sensors.longTermLimit()))
        m_powerLimited.add(now_ns, s.powerLimited, interval_ns);

    const double cores = m_stat.sample();
    m_busy = m_stat.cores() > 0 ? 100.0 * cores / m_stat.cores() : NAN;
    m_busyStore->add(now_ns, m_busy, interval_ns);
}
