// SPDX-License-Identifier: MIT
#pragma once

#include "activity.h"
#include "gpudevices.h"
#include "gpuquantity.h"
#include "gpusensors.h"
#include "nvml.h"
#include "pcilink.h"
#include "videoranking.h"
#include "vidmemchannel.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class SeriesStore;

// The clock event reasons gpuwatch knows, NvmlReason bits 1 << 0 to 1 << 10.
constexpr int kNvmlReasons = 11;

// One GPU as gpuwatch records it: its sensors, whatever driver they come
// from, and a store per quantity it has; for an NVIDIA GPU what NVML
// reads, and the PCIe link. It records whether a window shows it or not,
// so a GPU can be shown with its history.
class GpuChannel
{
public:
    // Opens the device's sensors: hwmon for nvidia (the device of the ogkm
    // series), sysfs and RAPL for Intel, with its clients' memory from
    // procfs. sys is the root of sysfs, proc of procfs. Without
    // a source gpuwatch can read the channel has no sensors and problem()
    // says why.
    explicit GpuChannel(const GpuDevice &device, const std::string &sys = "/sys", const std::string &proc = "/proc");
    ~GpuChannel();
    GpuChannel(const GpuChannel &) = delete;
    GpuChannel &operator=(const GpuChannel &) = delete;

    const GpuDevice &device() const { return m_device; }
    // Null without sensors.
    const GpuSensors *sensors() const { return m_sensors.get(); }
    // Why there are no sensors, or why the power is missing (Intel without
    // a readable RAPL zone); empty otherwise.
    const std::string &problem() const { return m_problem; }
    const std::string &powerProblem() const { return m_powerProblem; }

    // The GPU's clients as of the last sample, null where they are not
    // read.
    const DrmClients::Totals *clients() const { return m_sensors ? m_sensors->clients() : nullptr; }

    bool has(GpuQuantity quantity) const { return m_sensor[int(quantity)] >= 0; }
    // The latest value in the unit of gpuQuantityInfo(), NaN if there is
    // none.
    double value(GpuQuantity quantity) const { return m_value[int(quantity)]; }
    // The quantity's series, null if the GPU does not have it.
    SeriesStore *store(GpuQuantity quantity) const { return m_stores[int(quantity)].get(); }

    // Reads all sensors and adds the values taken at now_ns to the stores;
    // interval_ns as for SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);

    // NVML is read elsewhere, in a thread of its own (NvmlWorker), and the
    // channel records what it is handed. Until then it is Starting.
    enum class NvmlStatus { Starting, Ok, Unavailable };
    // info: what each query returned when it is Ok, else why NVML is not
    // there. fans: how many fans NVML reads, engines: which video engines
    // (NvmlEngine bits).
    void setNvml(NvmlStatus status, const std::string &info, int fans = 0, unsigned engines = 0);
    NvmlStatus nvmlStatus() const { return m_nvmlStatus; }
    const std::string &nvmlInfo() const { return m_nvmlInfo; }
    // The GPU's own fans, in %: from NVML once it is Ok, from the pwm
    // duty of the hwmon device for amdgpu.
    int gpuFans() const { return int(m_fanStores.size()); }
    // Their latest values, empty before the first.
    const std::vector<double> &fanPercent() const { return m_fanPercent; }
    // Adds a sample of this GPU; fans come every fourth interval.
    void addNvml(const NvmlSample &sample, int64_t interval_ns);
    // The latest sample, with no values before the first.
    const NvmlSample &nvml() const { return m_nvml; }
    // P-state, -1 unknown; the reasons 0 or 1 by sample.
    SeriesStore *pstateStore() const { return m_pstateStore.get(); }
    SeriesStore *reasonStore(uint64_t bit) const;
    // The reasons this GPU reports, NvmlReason bits: all of them once NVML
    // is Ok, else those of the driver (amdgpu's gpu_metrics), sampled with
    // the sensors.
    uint64_t reasonMask() const;
    // The core clock over the highest, 0..1, NaN where either is unknown.
    double clockShare() const;
    // Whether the latest reasons hold the clocks back: a power, current,
    // temperature or reliability limit, or a slowdown from outside.
    bool clockLimited() const;
    // Whether the latest reasons include one of the group (the power or
    // the thermal limits).
    bool clockLimitedBy(ReasonGroup group) const;
    const Activity &reasonActivity(uint64_t bit) const;
    // PCIe traffic in MB/s, once NVML is Ok; the fans in %.
    SeriesStore *rxStore() const { return m_rxStore.get(); }
    SeriesStore *txStore() const { return m_txStore.get(); }
    SeriesStore *fanStore(int fan) const { return m_fanStores[size_t(fan)].get(); }
    // The video engines NVML reads (NvmlEngine bits), and each one's
    // utilization in %, null for one it does not read.
    unsigned nvmlEngines() const { return m_nvmlEngines; }
    SeriesStore *engineStore(unsigned engine) const;
    // The processes on the video engines, smoothed and in calm order.
    const VideoRanking &videoRanking() const { return m_videoRanking; }

    // Reads the PCIe link from the device's sysfs directory and adds it,
    // gen * 100 + width, to its store.
    void sampleLink(int64_t now_ns, int64_t interval_ns);
    bool hasLink() const { return m_hasLink; }
    const PciLink &link() const { return m_link; }
    SeriesStore *linkStore() const { return m_linkStore.get(); }

    // The video memory map of the ogkm series from the GPU's directory in
    // procDir (normally /proc/driver/nvidia); null without one.
    void openVidmem(const std::string &procDir);
    const VidmemChannel *vidmem() const { return m_vidmem.available() ? &m_vidmem : nullptr; }
    void sampleVidmem(int64_t now_ns, int64_t interval_ns) { m_vidmem.sample(now_ns, interval_ns); }

private:
    void bind();
    void addReasons(int64_t t_ns, bool have, uint64_t bits, int64_t interval_ns);
    void rankVideoProcesses(std::vector<NvmlProcess> processes, int64_t now_ns);

    GpuDevice m_device;
    std::string m_proc;
    std::unique_ptr<GpuSensors> m_sensors;
    std::string m_problem, m_powerProblem;
    std::vector<double> m_raw;
    int m_sensor[kGpuQuantities];
    double m_value[kGpuQuantities];
    std::unique_ptr<SeriesStore> m_stores[kGpuQuantities];

    NvmlStatus m_nvmlStatus = NvmlStatus::Starting;
    std::string m_nvmlInfo;
    NvmlSample m_nvml;
    std::unique_ptr<SeriesStore> m_pstateStore;
    std::unique_ptr<SeriesStore> m_reasonStores[kNvmlReasons];
    Activity m_reasonActivity[kNvmlReasons];
    uint64_t m_reasonsNow = 0;      // NvmlReason bits of the latest reasons
    std::unique_ptr<SeriesStore> m_rxStore, m_txStore;
    std::vector<std::unique_ptr<SeriesStore>> m_fanStores;
    std::vector<double> m_fanPercent;
    unsigned m_nvmlEngines = 0;
    std::unique_ptr<SeriesStore> m_engineStores[4];     // encoder, decoder, JPEG, OFA
    VideoRanking m_videoRanking;
    // amdgpu: pwmN of its hwmon device and its maximum.
    struct Pwm
    {
        std::string path;
        double max = 255;
    };
    std::vector<Pwm> m_pwms;

    VidmemChannel m_vidmem;

    bool m_hasLink = false;
    PciLink m_link;
    std::unique_ptr<SeriesStore> m_linkStore;
};
