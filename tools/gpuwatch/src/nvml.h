// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

// Clock event reasons of NVML (nvmlClocksEventReason*), the bits of
// NvmlSample::reasons.
namespace NvmlReason {
constexpr uint64_t GpuIdle = 0x1;
constexpr uint64_t ApplicationsClocks = 0x2;
constexpr uint64_t SwPowerCap = 0x4;
constexpr uint64_t HwSlowdown = 0x8;
constexpr uint64_t SyncBoost = 0x10;
constexpr uint64_t SwThermal = 0x20;
constexpr uint64_t HwThermal = 0x40;
constexpr uint64_t HwPowerBrake = 0x80;
constexpr uint64_t DisplayClocks = 0x100;
constexpr uint64_t BoardLimit = 0x200;
constexpr uint64_t Reliability = 0x400;
} // namespace NvmlReason

// One reading of the NVML values gpuwatch shows. Values that NVML doesn't
// provide stay at their "none" value (NaN, -1, haveReasons false).
struct NvmlSample
{
    int64_t t_ns = 0;               // CLOCK_MONOTONIC
    bool haveReasons = false;
    uint64_t reasons = 0;           // NvmlReason bits
    int pstate = -1;                // 0..15, -1 unknown
    double txBytesPerSec = std::numeric_limits<double>::quiet_NaN();
    double rxBytesPerSec = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> fanPercent; // empty: no fan readings this time
    int64_t replayCounter = -1;
};

// Rate of a 32-bit counter that may wrap between two readings dt_s apart.
double counterRate(uint32_t previous, uint32_t current, double dt_s);

// NVML of the installed driver, loaded at run time with dlopen, so gpuwatch
// neither needs nvml.h nor links against the driver. Only the few functions
// below are used; a missing library or symbol just disables the source.
//
// NVML calls can block (the PCIe throughput query samples for about 20 ms)
// and take locks in the driver, so read() belongs in a worker thread.
class Nvml
{
public:
    Nvml() = default;
    ~Nvml();
    Nvml(const Nvml &) = delete;
    Nvml &operator=(const Nvml &) = delete;

    // Loads the library and finds the GPU at the PCI address (as in sysfs,
    // "0000:01:00.0").
    bool open(const std::string &pciAddress, std::string &error,
              const char *library = "libnvidia-ml.so.1");
    void close();
    bool isOpen() const { return m_device != nullptr; }

    int fanCount() const { return m_fans; }
    // Product name, e.g. "NVIDIA GeForce RTX 3080 Ti"; empty if unknown.
    const std::string &name() const { return m_name; }
    // Whether the PCIe byte counters (field values) work; otherwise read()
    // falls back to the sampled throughput query.
    bool hasPcieCounters() const { return m_pcieCounters; }

    // Clock event reasons, performance state and PCIe rates every call;
    // fans and the replay counter only when slow is true.
    NvmlSample read(bool slow);

    // What each query returned when opening, e.g. "fan speed: OK".
    const std::vector<std::string> &report() const { return m_report; }

private:
    struct Api;
    Api *m_api = nullptr;
    void *m_lib = nullptr;
    void *m_device = nullptr;
    bool m_initialized = false;
    int m_fans = 0;
    std::string m_name;
    bool m_pcieCounters = false;
    bool m_haveLastCounters = false;
    uint32_t m_lastTx = 0, m_lastRx = 0;
    int64_t m_lastCounterNs = 0;
    std::vector<std::string> m_report;
};
