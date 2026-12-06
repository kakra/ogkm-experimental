// SPDX-License-Identifier: MIT
#include "fanchannel.h"

#include "seriesstore.h"

FanChannel::FanChannel(const std::string &root, const std::string &config)
    : m_fans(root, config)
    , m_temps(root, config)
{
    for (size_t i = 0; i < m_fans.fans().size(); ++i)
        m_fanStores.push_back(std::make_unique<SeriesStore>());
    // Which temperatures show is decided by a first read.
    m_temps.read(m_celsius);
    for (size_t i = 0; i < m_temps.sensors().size(); ++i)
        m_tempStores.push_back(std::make_unique<SeriesStore>());
}

FanChannel::~FanChannel() = default;

bool FanChannel::sample(int64_t now, int64_t interval, double cpuTemp)
{
    if ((m_fanStores.empty() && m_tempStores.empty()) || m_tick++ % 4 != 0)
        return false;
    interval *= 4;
    m_readNs = now;
    m_fans.read(m_rpm);
    bool stopped = false;
    for (size_t i = 0; i < m_fanStores.size(); ++i) {
        if (m_fans.fans()[i].visible() && m_rpm[i] == 0 && cpuTemp >= 70)
            stopped = true;
        m_fanStores[i]->add(now, m_rpm[i], interval);
    }
    m_stopped.add(now, stopped, interval);
    m_temps.read(m_celsius);
    for (size_t i = 0; i < m_tempStores.size(); ++i)
        m_tempStores[i]->add(now, m_celsius[i], interval);
    return true;
}
