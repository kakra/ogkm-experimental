// SPDX-License-Identifier: MIT
#pragma once

#include "drmclients.h"
#include "gpusensors.h"

#include <cstdint>
#include <memory>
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
// - vram/used: the memory the GPU's clients hold, the resident pages of
//   their buffers summed over the clients (DrmClients, from fdinfo). The
//   GPU has no memory of its own: this is part of the system's RAM and
//   of what /proc/meminfo counts as used (Shmem), and there is no total.
//   Buffers shared between clients count for each, so it is an upper
//   bound; only the user's own processes are seen.
// - busy/render, busy/video, busy/video-enhance, busy/copy: the share of
//   time each of i915's engine classes worked for those clients, from the
//   same files (drm-engine-*). xe counts cycles under other keys and has
//   none of these yet.
class IntelGpu : public GpuSensors
{
public:
    // card: the DRM card directory ("/sys/class/drm/card0"); sys the root
    // of sysfs for the RAPL zone; integrated whether the uncore zone is
    // the GPU's; pdev its PCI address for the clients in procfs below
    // proc, empty to leave them out.
    bool open(const std::string &card, const std::string &driver, const std::string &sys, bool integrated,
              std::string &error, const std::string &pdev = std::string(), const std::string &proc = "/proc");

    const std::vector<HwmonSensor> &sensors() const override { return m_sensors; }
    // The clients are read in a thread of their own from the first
    // read() on.
    void read(std::vector<double> &values) override;
    // As read(), at a given time and without that thread: for the tests.
    void readAt(std::vector<double> &values, int64_t now_ns);
    std::string source() const override { return m_driver; }
    std::string dir() const override { return m_card; }
    // From open() on: what it found, then what the last read did.
    const DrmClients::Totals *clients() const override { return m_totals; }

    const std::string &powerProblem() const { return m_powerProblem; }

private:
    enum class Kind { Value, IdleMs, EnergyUj, ClientMemory, ClientEngine };
    struct Source
    {
        std::string path;       // for ClientEngine the engine's name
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
    std::unique_ptr<DrmClients> m_clients;   // null where fdinfo has nothing of them
    const DrmClients::Totals *m_totals = nullptr;
};
