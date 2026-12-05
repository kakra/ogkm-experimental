// SPDX-License-Identifier: MIT
#include "cpuchannel.h"

#include "seriesstore.h"

#include <cmath>
#include <vector>

CpuChannel::CpuChannel(const std::string &sys, const std::string &stat)
    : m_sensors(sys)
    , m_stat(stat)
{
    for (auto *store : {&m_packageTemp, &m_maxCoreTemp, &m_clockMean, &m_clockMax, &m_clockFocus, &m_clockGhz, &m_power,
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

    // Clocks by load: a CPU that slept most of the interval adds little
    // to the mean and nothing to the band.
    const std::vector<double> &load = m_stat.perCpu();
    double weighted = 0, weight = 0;
    m_busyMin = m_busyMax = NAN;
    for (size_t i = 0; i < s.cpuClock.size() && i < load.size(); ++i) {
        const double mhz = s.cpuClock[i], share = load[i];
        if (std::isnan(mhz) || std::isnan(share))
            continue;
        weighted += mhz * share;
        weight += share;
        if (share >= kBusyCpu) {
            if (!(mhz >= m_busyMin))
                m_busyMin = mhz;
            if (!(mhz <= m_busyMax))
                m_busyMax = mhz;
        }
    }
    m_loadMean = weight > 0 ? weighted / weight : s.clockMean;
    m_clockMean->add(now_ns, m_loadMean, interval_ns);
    m_clockMax->add(now_ns, s.clockMax, interval_ns);
}

void CpuChannel::sampleFocus(int64_t now_ns, int64_t interval_ns, int processor)
{
    const std::vector<double> &clock = m_last.cpuClock;
    const bool known = processor >= 0 && size_t(processor) < clock.size() && !std::isnan(clock[size_t(processor)]);
    m_focusCpu = known ? processor : -1;
    m_focusClock = known ? clock[size_t(processor)] : m_last.clockMax;
    m_clockFocus->add(now_ns, m_focusClock, interval_ns);
    // The band of the busy CPUs; the focus clock widens it where its CPU
    // is not among them.
    m_clockGhz->addRange(now_ns, m_busyMin / 1000, m_busyMax / 1000, m_focusClock / 1000, interval_ns);
}
