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
    // The clock where the application's work is: of the CPU its busiest
    // thread ran on (-1 for none), else the highest; adds it at now_ns,
    // after sample(), with the band of the busy CPUs around it.
    void sampleFocus(int64_t now_ns, int64_t interval_ns, int processor);
    // The CPU of the last focus clock, -1 when it fell back to the highest.
    int focusCpu() const { return m_focusCpu; }
    // MHz: the last focus clock, the mean weighted by each CPU's load,
    // and the range of the CPUs at kBusyCpu or more; NaN where unknown.
    double focusClock() const { return m_focusClock; }
    double loadMeanClock() const { return m_loadMean; }
    double busyClockMin() const { return m_busyMin; }
    double busyClockMax() const { return m_busyMax; }
    // A CPU counts as busy at this share of its time, 0..1: below, its
    // cpufreq value is a stale or estimated one of a sleeping core.
    static constexpr double kBusyCpu = 0.2;

    // °C
    SeriesStore *packageTemp() const { return m_packageTemp.get(); }
    SeriesStore *maxCoreTemp() const { return m_maxCoreTemp.get(); }
    // Clocks in MHz: the mean weighted by load (the plain mean before
    // there are loads), the highest, and the focus clock (see
    // sampleFocus()); the focus clock also in GHz, as a band over the
    // busy CPUs.
    SeriesStore *clockMean() const { return m_clockMean.get(); }
    SeriesStore *clockMax() const { return m_clockMax.get(); }
    SeriesStore *clockFocus() const { return m_clockFocus.get(); }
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
    double m_loadMean = NAN, m_busyMin = NAN, m_busyMax = NAN, m_focusClock = NAN;
    int m_focusCpu = -1;
    std::unique_ptr<SeriesStore> m_packageTemp, m_maxCoreTemp, m_clockMean, m_clockMax, m_clockFocus, m_clockGhz,
        m_power,
        m_packageThrottle, m_coreThrottle, m_busyStore;
    Activity m_thermal, m_powerLimited;
};
