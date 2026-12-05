// SPDX-License-Identifier: MIT
#pragma once

#include "amdgpumetrics.h"
#include "gpusensors.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The sensors of an AMD GPU on the amdgpu driver: its hwmon device, the
// busy and VRAM files of its PCI device and its gpu_metrics table, under
// the names the cards look for (see GpuQuantity):
//
// - temp "edge" as the GPU's temperature ("gpu"); "junction" (hotspot)
//   and "mem" keep their labels.
// - freq "sclk" and "mclk" as the GPU's and the memory's clock ("gpu",
//   "mem"); an APU's hwmon device has no mclk, there the memory clock
//   (uclk) comes from gpu_metrics.
// - power on a discrete GPU: power1_input where the kernel has it, else
//   power1_average (the PPT, averaged by the firmware), as "input";
//   power1_cap.
// - power on an APU (gpu_metrics format 2): hwmon's power1 is the whole
//   chip's PPT, CPU included, so the GPU's power is the GFX block's from
//   gpu_metrics and the chip's is "socket"; power1_cap stays the cap,
//   which holds for the chip.
// - gpu_busy_percent, mem_busy_percent and mem_info_vram_used/total from
//   the PCI device directory. An APU's VRAM is a carveout of the RAM
//   (the Steam Deck's 1 GiB) that games fill and then spill into GTT,
//   RAM the GPU maps: there "vram" is the sum of both (mem_info_gtt_*),
//   so a full carveout does not look like full memory. gpu_busy_percent is the firmware's share of
//   the moment on some GPUs (the Steam Deck's jumps between 34 and 100 %
//   from one read to the next under a steady load): it is averaged over
//   the last second (kBusyWindowNs).
// - the engines' busy time for the user's processes, from their fdinfo
//   (DrmClients): busy/render the busier of gfx and compute, busy/video
//   the busiest of the video codec's dec, enc and jpeg (VCN 4 and later
//   do all on enc), busy/copy the DMA engines (SDMA). amdgpu has no
//   drm-engine-capacity: 100 % is one ring's time.
// - busy/video: vcn_busy_percent where the kernel has it, the codec's
//   share of time for all processes (the compositor's too), averaged as
//   gpu_busy_percent; else from fdinfo as above.
// - freq/gpu with attr "max": the highest GPU clock of pp_dpm_sclk, read
//   once.
// - why the firmware holds the clocks back, from gpu_metrics, as the NVML
//   reasons (amdThrottleReasons()).
class AmdGpu : public GpuSensors
{
public:
    // hwmon: the GPU's hwmon directory; pciDir: its PCI device directory.
    // pdev: its PCI address for the clients in procfs below proc; empty
    // leaves them out.
    bool open(const std::string &hwmon, const std::string &pciDir, std::string &error,
              const std::string &pdev = std::string(), const std::string &proc = "/proc");

    const std::vector<HwmonSensor> &sensors() const override { return m_sensors; }
    void read(std::vector<double> &values) override;
    // As read(), at a given time and without the clients' thread: for the
    // tests.
    void readAt(std::vector<double> &values, int64_t now_ns);
    static constexpr int64_t kBusyWindowNs = 1000000000LL;
    std::string source() const override { return "amdgpu"; }
    std::string dir() const override { return m_hwmon.dir(); }
    const DrmClients::Totals *clients() const override { return m_totals; }

    // From gpu_metrics where its layout has the throttle status.
    uint64_t reasonMask() const override { return m_reasonMask; }
    bool reasons(uint64_t &bits) const override;

    // gpu_metrics as of the last read(); format 0 if there is none.
    const AmdGpuMetrics &metrics() const { return m_metrics; }

private:
    enum class Metric {
        GfxPower, SocketPower, MemClock, ClockMax, EngineRender, EngineVideo, EngineCopy, ApuMemUsed, ApuMemTotal
    };

    // The mean of the reads of the last kBusyWindowNs; a failed read is a
    // gap.
    struct Window
    {
        std::deque<std::pair<int64_t, double>> reads;   // oldest first
        double add(int64_t now_ns, double value);
    };

    void addMetric(Metric metric, const char *type, const char *label, const char *unit);
    // An APU's carveout (index in m_values) and its GTT file together, GiB.
    double apuMemory(int carveout, const std::string &gtt) const;

    HwmonDevice m_hwmon, m_device;
    std::vector<HwmonSensor> m_sensors;
    std::vector<double> m_values;
    std::string m_metricsPath;
    bool m_readMetrics = false;     // in every read(): the table is there
    uint64_t m_reasonMask = 0;
    AmdGpuMetrics m_metrics;
    std::vector<Metric> m_metricSensors;    // after the hwmon and device sensors
    std::unique_ptr<DrmClients> m_clients;
    const DrmClients::Totals *m_totals = nullptr;
    int m_busy = -1;
    // An APU's carveout in m_values, -1 elsewhere, and its GTT files.
    int m_carveoutUsed = -1, m_carveoutTotal = -1;
    std::string m_gttUsed, m_gttTotal;                        // gpu_busy_percent in sensors()
    Window m_busyWindow, m_vcnWindow;
    std::string m_vcnPath;      // vcn_busy_percent, empty without
    double m_clockMax = NAN;    // MHz
};
