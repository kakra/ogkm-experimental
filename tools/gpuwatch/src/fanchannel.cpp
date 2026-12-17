// SPDX-License-Identifier: MIT
#include "fanchannel.h"

#include "seriesstore.h"

#include <chrono>

#include <pthread.h>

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
    m_inputs = m_fans.inputs();
    for (const std::string &path : m_temps.inputs())
        m_inputs.push_back(path);
}

FanChannel::~FanChannel()
{
    if (!m_thread.joinable())
        return;
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void FanChannel::start()
{
    if (m_thread.joinable() || m_inputs.empty())
        return;
    m_thread = std::thread([this] { run(); });
    pthread_setname_np(m_thread.native_handle(), "hwmon-sensors");
}

void FanChannel::run()
{
    // Once a second on a fixed schedule, so the slow reads do not add up
    // to a drift against sample().
    std::vector<double> values(m_inputs.size());
    auto next = std::chrono::steady_clock::now();
    for (;;) {
        for (size_t i = 0; i < m_inputs.size(); ++i)
            values[i] = readSensorValue(m_inputs[i]);
        next += std::chrono::seconds(1);
        const auto now = std::chrono::steady_clock::now();
        if (next < now)
            next = now;
        std::unique_lock<std::mutex> lock(m_mutex);
        m_values = values;
        ++m_round;
        m_published.notify_all();
        if (m_wake.wait_until(lock, next, [this] { return m_stop; }))
            return;
    }
}

void FanChannel::waitForReading()
{
    std::unique_lock<std::mutex> lock(m_mutex);
    m_published.wait(lock, [this] { return m_round != m_taken; });
}

bool FanChannel::sample(int64_t now, int64_t interval, double cpuTemp)
{
    if (m_fanStores.empty() && m_tempStores.empty())
        return false;
    if (m_tick % 4 != 0) {
        ++m_tick;
        return false;
    }
    std::vector<double> values;
    if (m_thread.joinable()) {
        // Nothing new yet: the next sample tries again.
        const std::lock_guard<std::mutex> lock(m_mutex);
        if (m_round == m_taken)
            return false;
        m_taken = m_round;
        values = m_values;
    } else {
        for (const std::string &path : m_inputs)
            values.push_back(readSensorValue(path));
    }
    ++m_tick;
    store(now, interval * 4, cpuTemp, values);
    return true;
}

void FanChannel::store(int64_t now, int64_t interval, double cpuTemp, const std::vector<double> &values)
{
    const size_t fans = m_fanStores.size();
    m_readNs = now;
    m_rpm.assign(values.begin(), values.begin() + std::ptrdiff_t(fans));
    m_fans.update(m_rpm);
    bool stopped = false;
    for (size_t i = 0; i < fans; ++i) {
        if (m_fans.fans()[i].visible() && m_rpm[i] == 0 && cpuTemp >= 70)
            stopped = true;
        m_fanStores[i]->add(now, m_rpm[i], interval);
    }
    m_stopped.add(now, stopped, interval);
    m_celsius.clear();
    for (size_t i = fans; i < values.size(); ++i)
        m_celsius.push_back(values[i] / 1000.0);
    m_temps.update(m_celsius);
    for (size_t i = 0; i < m_tempStores.size(); ++i)
        m_tempStores[i]->add(now, m_celsius[i], interval);
}
