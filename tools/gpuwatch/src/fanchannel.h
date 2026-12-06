// SPDX-License-Identifier: MIT
#pragma once

#include "activity.h"
#include "systemfans.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class SeriesStore;

// The system's fans and the board's temperatures as gpuwatch records
// them, apart from what a window shows: a store per fan (rpm) and per
// temperature (°C), read once a second, and whether a fan stands while
// the CPU is warm.
class FanChannel
{
public:
    // root: the hwmon class directory; config: gpuwatch-sensors.conf.
    explicit FanChannel(const std::string &root = "/sys/class/hwmon", const std::string &config = std::string());
    ~FanChannel();
    FanChannel(const FanChannel &) = delete;
    FanChannel &operator=(const FanChannel &) = delete;

    const SystemFans &fans() const { return m_fans; }
    const SystemTemps &temps() const { return m_temps; }
    // A changed configuration, as SystemFans::applyConfig().
    void applyConfig(const std::string &config) { m_fans.applyConfig(config); }

    // Called at every sample of gpuwatch, interval_ns apart; reads every
    // fourth time, the Super I/O drivers refresh about once a second.
    // cpuTemp is the CPU package's, for a fan that stands. True when it
    // read; nothing is read without fans and temperatures.
    bool sample(int64_t now_ns, int64_t interval_ns, double cpuTemp);

    // The latest readings, NaN where unreadable, in the order of fans()
    // and temps().sensors().
    const std::vector<double> &rpm() const { return m_rpm; }
    // When the latest reading was taken, 0 before the first.
    int64_t readNs() const { return m_readNs; }
    const std::vector<double> &celsius() const { return m_celsius; }
    SeriesStore *fanStore(size_t fan) const { return m_fanStores[fan].get(); }
    SeriesStore *tempStore(size_t sensor) const { return m_tempStores[sensor].get(); }
    // A fan shown that turned stands at 0 rpm while the CPU package is at
    // 70 °C or more.
    const Activity &stopped() const { return m_stopped; }

private:
    SystemFans m_fans;
    SystemTemps m_temps;
    std::vector<double> m_rpm, m_celsius;
    std::vector<std::unique_ptr<SeriesStore>> m_fanStores, m_tempStores;
    Activity m_stopped{5'000'000'000LL};
    int m_tick = 0;
    int64_t m_readNs = 0;
};
