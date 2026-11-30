// SPDX-License-Identifier: MIT
#pragma once

#include "activity.h"
#include "cpusensors.h"
#include "pressure.h"

#include <cstdint>
#include <memory>
#include <string>

class SeriesStore;

// The CPU as gpuwatch records it, apart from what a window shows: the
// package and core temperatures, clocks, package power and throttling
// from CpuSensors, and the busy share of all cores from /proc/stat.
class CpuChannel
{
public:
    // sys is the root of sysfs, stat the path of /proc/stat.
    explicit CpuChannel(const std::string &sys = "/sys", const std::string &stat = "/proc/stat");
    ~CpuChannel();
    CpuChannel(const CpuChannel &) = delete;
    CpuChannel &operator=(const CpuChannel &) = delete;

    const CpuSensors &sensors() const { return m_sensors; }
    // The latest reading, NaN before the first.
    const CpuSensors::Sample &last() const { return m_last; }
    // Busy share of all cores in %, NaN before the second sample.
    double busy() const { return m_busy; }

    // Reads everything and adds the values taken at now_ns to the stores;
    // interval_ns as for SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);

    // °C
    SeriesStore *packageTemp() const { return m_packageTemp.get(); }
    SeriesStore *maxCoreTemp() const { return m_maxCoreTemp.get(); }
    // Mean and highest clock in MHz, the mean also in GHz.
    SeriesStore *clockMean() const { return m_clockMean.get(); }
    SeriesStore *clockMax() const { return m_clockMax.get(); }
    SeriesStore *clockGhz() const { return m_clockGhz.get(); }
    // W
    SeriesStore *power() const { return m_power.get(); }
    // Share of the time throttled for temperature, 0..1.
    SeriesStore *packageThrottle() const { return m_packageThrottle.get(); }
    SeriesStore *coreThrottle() const { return m_coreThrottle.get(); }
    // %
    SeriesStore *busyStore() const { return m_busyStore.get(); }

    // The package or a core throttled for temperature (where the CPU
    // tells), and the package at its power limit (where it is known).
    const Activity &thermal() const { return m_thermal; }
    const Activity &powerLimited() const { return m_powerLimited; }

private:
    CpuSensors m_sensors;
    SystemCpu m_stat;
    CpuSensors::Sample m_last;
    double m_busy = NAN;
    std::unique_ptr<SeriesStore> m_packageTemp, m_maxCoreTemp, m_clockMean, m_clockMax, m_clockGhz, m_power,
        m_packageThrottle, m_coreThrottle, m_busyStore;
    Activity m_thermal, m_powerLimited;
};
