// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// Parses a CPU list as sysfs writes it ("0-15,17,20-21").
std::vector<int> parseCpuList(const std::string &text);

// The CPU of the system as sysfs shows it: temperatures from the coretemp
// hwmon device (Intel: the package and each core) or from k10temp or
// zenpower (AMD: Tdie or Tctl as the package, the hottest CCD as the
// hottest core), thermal throttling from
// cpu*/thermal_throttle, clocks from cpufreq and the package power from
// RAPL (powercap intel-rapl). What is missing stays NaN, and why() says
// why.
class CpuSensors
{
public:
    explicit CpuSensors(std::string sys = "/sys");

    enum class CoreType { Unknown, Performance, Efficient };

    struct Sample
    {
        double packageTemp = NAN;   // °C, "Package id 0"
        double maxCoreTemp = NAN;   // °C, hottest core
        double clockMean = NAN;     // MHz, over all CPUs
        double clockMax = NAN;      // MHz
        // MHz per logical CPU, by its id; NaN where cpufreq has none.
        std::vector<double> cpuClock;
        double power = NAN;         // W, package, since the last sample
        // Share of the time since the last sample that the package, and
        // the most throttled core, were held back for temperature, 0..1.
        double packageThrottle = NAN, coreThrottle = NAN;
        // Throttle events since the last sample: the package, any core,
        // and per logical CPU whether its core was.
        bool packageThrottled = false, coreThrottled = false;
        std::vector<bool> cpuThrottled;
        // The package power at its long term (PL1) or short term (PL2)
        // limit, within 3 %: the firmware holds the clocks down for power.
        bool powerLimited = false;
        double powerLimit = NAN;    // W, the limit it is at
    };
    // Reads everything; deltas need two samples, so the first has NaN
    // power and throttle shares.
    Sample sample(int64_t now_ns);

    bool hasTemperature() const { return !m_package.empty() || !m_cores.empty(); }
    // The hwmon driver of the temperatures: "coretemp", "k10temp",
    // "zenpower"; empty without.
    const std::string &temperatureSource() const { return m_tempSource; }
    bool hasThrottle() const { return !m_cpus.empty() && m_haveThrottle; }
    bool hasPower() const { return m_powerReadable; }
    // A RAPL package zone exists, readable or not.
    bool hasPowerZone() const { return !m_energy.empty(); }
    // The package's power limits in W, NaN where unknown.
    double longTermLimit() const { return m_pl1; }
    double shortTermLimit() const { return m_pl2; }
    // Why the package power is missing, empty if it is not.
    const std::string &powerProblem() const { return m_powerProblem; }
    int cpuCount() const { return int(m_cpus.size()); }
    // P-core or E-core of a hybrid CPU (cpu_core / cpu_atom), Unknown
    // elsewhere.
    CoreType coreType(int cpu) const;
    bool hybrid() const { return !m_atom.empty(); }
    // Physical cores of each kind on a hybrid CPU (threads of a core
    // counted once).
    int performanceCores() const { return m_pCores; }
    int efficientCores() const { return m_eCores; }
    // "Intel Core i7-12700K" from the "model name" of /proc/cpuinfo,
    // without trademarks, generation and clock; empty if there is none.
    static std::string modelName(const std::string &cpuinfo);

private:
    struct Cpu
    {
        int id = 0;
        std::string dir;            // .../cpu<id>
        uint64_t coreCount = 0, coreMs = 0;
        bool have = false;
    };
    std::string m_sys;
    std::string m_tempSource;
    std::string m_package;          // tempN_input of the package
    std::vector<std::string> m_cores;   // tempN_input of the cores
    std::vector<Cpu> m_cpus;
    bool m_haveThrottle = false;
    uint64_t m_packageCount = 0, m_packageMs = 0;
    bool m_havePackage = false;
    std::string m_energy;           // energy_uj of the package
    uint64_t m_energyRange = 0, m_lastEnergy = 0;
    bool m_haveEnergy = false, m_powerReadable = false;
    std::string m_powerProblem;
    double m_pl1 = NAN, m_pl2 = NAN;
    int64_t m_lastNs = 0;
    std::vector<int> m_atom, m_core;
    int m_pCores = 0, m_eCores = 0;
};
