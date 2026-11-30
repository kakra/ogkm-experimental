// SPDX-License-Identifier: MIT
#pragma once

#include "gpusensors.h"

#include <cstdint>
#include <string>
#include <vector>

// The sensors of an Intel GPU on the i915 or xe driver, from sysfs; an
// integrated GPU has no hwmon device of its own.
//
// - freq/gpu: the actual clock of the first GT (i915 gt_act_freq_mhz, xe
//   tile0/gt0/freq0/act_freq), and as freq/gpu with attr "max" its
//   highest clock (RP0).
// - busy/gpu: the share of time the GT was out of RC6 (not idle), from
//   the RC6 residency (i915 power/rc6_residency_ms, xe gtidle/
//   idle_residency_ms). Not the engines' busy time: a GT that waits on
//   memory or keeps the display fed is awake without work.
// - power/input: the RAPL zone "uncore" of the package (the iGPU, PP1) in
//   /sys/class/powercap, where the kernel has powercap and energy_uj is
//   readable; powerProblem() says why not.
class IntelGpu : public GpuSensors
{
public:
    // card: the DRM card directory ("/sys/class/drm/card0"); sys the root
    // of sysfs for the RAPL zone; integrated whether the uncore zone is
    // the GPU's.
    bool open(const std::string &card, const std::string &driver, const std::string &sys, bool integrated,
              std::string &error);

    const std::vector<HwmonSensor> &sensors() const override { return m_sensors; }
    void read(std::vector<double> &values) override;
    // As read(), at a given time: for the tests.
    void readAt(std::vector<double> &values, int64_t now_ns);
    std::string source() const override { return m_driver; }
    std::string dir() const override { return m_card; }

    const std::string &powerProblem() const { return m_powerProblem; }

private:
    enum class Kind { Value, IdleMs, EnergyUj };
    struct Source
    {
        std::string path;
        Kind kind = Kind::Value;
        double scale = 1.0;
        uint64_t last = 0;
        int64_t lastNs = 0;
        bool haveLast = false;
    };

    void add(const std::string &path, Kind kind, const char *type, const char *attr, const char *label,
             const char *unit, double scale = 1.0);

    std::string m_card, m_driver;
    std::vector<HwmonSensor> m_sensors;
    std::vector<Source> m_sources;
    uint64_t m_energyRange = 0;
    std::string m_powerProblem;
};
