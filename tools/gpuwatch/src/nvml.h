// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <deque>
#include <utility>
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

// The kinds of clock event reasons, one row each in the state strips:
// normal states of the GPU (idle, held clocks, the reliability voltage
// limit); the power limit or brake and the board's limit; the thermal
// ones; the hardware's own slowdown.
enum class ReasonGroup { Routine, Power, Thermal, Hardware };
ReasonGroup reasonGroup(uint64_t bit);
// How severe a reason is, against every other one: the higher, the more.
// Decides a group row's colour where several were active.
int reasonRank(uint64_t bit);

// The video engines NVML reports the utilization of, the bits of
// Nvml::engines().
namespace NvmlEngine {
constexpr unsigned Encoder = 0x1;   // NVENC
constexpr unsigned Decoder = 0x2;   // NVDEC
constexpr unsigned Jpeg = 0x4;      // NVJPG
constexpr unsigned Ofa = 0x8;       // optical flow accelerator
} // namespace NvmlEngine

// What one process used of the GPU in NVML's last sampling period, in %.
struct NvmlProcess
{
    unsigned pid = 0;
    unsigned sm = 0;        // 3D and compute
    unsigned mem = 0;       // memory controller
    unsigned encoder = 0, decoder = 0, jpeg = 0, ofa = 0;
    // Its comm, which NVML does not give: GpuChannel reads it from procfs;
    // empty where it is unreadable.
    std::string name;
};

// One reading of the NVML values gpuwatch shows, of the GPU at pci.
// Values that NVML doesn't provide stay at their "none" value (NaN, -1,
// haveReasons false).
struct NvmlSample
{
    std::string pci;                // as given to Nvml::addDevice()
    int64_t t_ns = 0;               // CLOCK_MONOTONIC
    bool haveReasons = false;
    uint64_t reasons = 0;           // NvmlReason bits
    int pstate = -1;                // 0..15, -1 unknown
    double txBytesPerSec = std::numeric_limits<double>::quiet_NaN();
    double rxBytesPerSec = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> fanPercent; // empty: no fan readings this time
    int64_t replayCounter = -1;
    // The video engines' utilization over NVML's sampling period, in %.
    double encoderPercent = std::numeric_limits<double>::quiet_NaN();
    double decoderPercent = std::numeric_limits<double>::quiet_NaN();
    double jpegPercent = std::numeric_limits<double>::quiet_NaN();
    double ofaPercent = std::numeric_limits<double>::quiet_NaN();
    // The processes that used the GPU since the last reading;
    // haveProcesses false where they could not be read.
    bool haveProcesses = false;
    std::vector<NvmlProcess> processes;
};

// Rate of a 32-bit counter that may wrap between two readings dt_s apart.
double counterRate(uint32_t previous, uint32_t current, double dt_s);

// NVML of the installed driver, loaded at run time with dlopen, so gpuwatch
// neither needs nvml.h nor links against the driver. Only the few functions
// below are used; a missing library or symbol just disables the source.
// The library is loaded and initialized once, with a handle for each GPU
// added.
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

    // Loads and initializes the library.
    bool load(std::string &error, const char *library = "libnvidia-ml.so.1");
    void close();
    bool isLoaded() const { return m_initialized; }

    // Finds the GPU at the PCI address (as in sysfs, "0000:01:00.0") and
    // tries each query once, so read() only calls what works. Returns the
    // GPU's index for the calls below, -1 with error if NVML does not have
    // it.
    int addDevice(const std::string &pciAddress, std::string &error);
    int deviceCount() const { return int(m_devices.size()); }

    const std::string &pciAddress(int device) const { return m_devices[size_t(device)].pci; }
    int fanCount(int device) const { return m_devices[size_t(device)].fans; }
    // Product name, e.g. "NVIDIA GeForce RTX 3080 Ti"; empty if unknown.
    const std::string &name(int device) const { return m_devices[size_t(device)].name; }
    // The video engines whose utilization NVML reports, NvmlEngine bits.
    unsigned engines(int device) const { return m_devices[size_t(device)].engines; }
    // Whether the PCIe byte counters (field values) work; otherwise read()
    // falls back to the sampled throughput query.
    bool hasPcieCounters(int device) const { return m_devices[size_t(device)].pcieCounters; }
    // What each query returned when adding the GPU, e.g. "fan speed: OK".
    const std::vector<std::string> &report(int device) const { return m_devices[size_t(device)].report; }

    // Clock event reasons, performance state, PCIe rates, the video
    // engines and the processes every call; fans and the replay counter
    // only when slow is true. A device that
    // was not added gives a sample without values.
    NvmlSample read(int device, bool slow);

private:
    struct Api;
    struct Device
    {
        void *handle = nullptr;
        std::string pci;
        std::string name;
        int fans = 0;
        bool reasons = false, pstate = false, replay = false;
        bool pcieCounters = false, pcieThroughput = false;
        unsigned engines = 0;
        // Per engine, in NvmlEngine bit order: whether the driver's samples
        // are read, the newest read (CPU time, µs) and those of the last
        // kEngineWindowUs, (time, %).
        bool engineSamples[4] = {};
        unsigned long long lastEngineSampleUs[4] = {};
        std::deque<std::pair<unsigned long long, unsigned>> engineWindow[4];
        // 2: nvmlDeviceGetProcessesUtilizationInfo, 1: the older
        // nvmlDeviceGetProcessUtilization, 0: neither works.
        int processQuery = 0;
        unsigned long long lastProcessUs = 0;
        bool haveLastCounters = false;
        uint32_t lastTx = 0, lastRx = 0;
        int64_t lastCounterNs = 0;
        std::vector<std::string> report;
    };

    std::string text(int result) const;
    bool readProcesses(Device &d, std::vector<NvmlProcess> &out);
    // The mean of the engine's samples of the last kEngineWindowUs; false
    // where the latest value has to be read instead.
    static constexpr unsigned long long kEngineWindowUs = 1'000'000;
    bool readEngineSamples(Device &d, int engine, double &out);

    Api *m_api = nullptr;
    void *m_lib = nullptr;
    bool m_initialized = false;
    std::vector<Device> m_devices;
};
