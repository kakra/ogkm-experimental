// SPDX-License-Identifier: MIT
#pragma once

#include "audiochannel.h"
#include "coolingchannel.h"
#include "cpuchannel.h"
#include "displayoutputs.h"
#include "drivercounters.h"
#include "fanchannel.h"
#include "framerecorder.h"
#include "gpuchannel.h"
#include "memorychannel.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Everything gpuwatch records, apart from what is shown: a channel for
// each GPU, the CPU, the system memory, the system's fans with the
// board's temperatures, the cooling figures, the driver's counters,
// the applications' frames and the audio graph. One sample() reads them
// all at once, so every GPU has its history whichever one a window
// shows.
class Recorder
{
public:
    // fanConfig: the text of gpuwatch-sensors.conf. sys and proc are the
    // roots of sysfs and procfs, shm where the layer's files are.
    explicit Recorder(const std::string &fanConfig = std::string(), const std::string &sys = "/sys",
                      const std::string &proc = "/proc", const std::string &shm = "/dev/shm");
    ~Recorder();
    Recorder(const Recorder &) = delete;
    Recorder &operator=(const Recorder &) = delete;

    // Records the GPU from now on.
    GpuChannel &addGpu(const GpuDevice &device);
    const std::vector<std::unique_ptr<GpuChannel>> &gpus() const { return m_gpus; }
    // The channel of the GPU at the PCI address, null if there is none.
    GpuChannel *gpu(const std::string &pci) const;
    // The channel of the GPU a frame client's device runs on: by PCI
    // address, else the only GPU of its vendor and model; null if none
    // fits or the layer did not say.
    const GpuChannel *renderGpu(const FrameClient::Device &device) const;
    // The refresh rate and VRR state of the output an application presents
    // on (display::match()); unknown where that output is not known.
    optimize::Display displayFor(const FrameClient &client) const;

    CpuChannel &cpu() { return m_cpu; }
    const CpuChannel &cpu() const { return m_cpu; }
    MemoryChannel &memory() { return m_memory; }
    const MemoryChannel &memory() const { return m_memory; }
    FanChannel &fans() { return m_fans; }
    const FanChannel &fans() const { return m_fans; }
    const CoolingChannel &cooling() const { return m_cooling; }
    // A changed gpuwatch-sensors.conf: the fans' names and visibility and
    // the intake sensor of the cooling figures.
    void applyConfig(const std::string &config);
    FrameRecorder &frames() { return m_frames; }
    // The driver's counters; none until opened.
    DriverCounters &counters() { return m_counters; }
    const DriverCounters &counters() const { return m_counters; }
    // The video memory maps of the GPUs and the failed contiguous VRAM
    // allocations (ogkm series) in procDir, normally /proc/driver/nvidia;
    // none until opened.
    void openVidmem(const std::string &procDir);
    const ContigFail &contigFail() const { return m_contigFail; }
    const PmaLatency &pmaLatency() const { return m_pmaLatency; }
    const FrameRecorder &frames() const { return m_frames; }
    // The display outputs' modes and VRR state; read once start() was
    // called on it.
    display::Outputs &display() { return m_display; }
    const display::Outputs &display() const { return m_display; }
    // PipeWire's audio graph; empty until a source posts to it.
    AudioChannel &audio() { return m_audio; }
    const AudioChannel &audio() const { return m_audio; }

    // Reads the CPU, the fans (every fourth time), the memory, every GPU,
    // the driver's counters, the frames and what came of the audio graph,
    // taken at now_ns; interval_ns as for SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);
    // The PCIe links of all GPUs, which change rarely, their video
    // memory maps, and the applications that came or went; about once a
    // second.
    void sampleSlow(int64_t now_ns, int64_t interval_ns);
    // An NVML sample to the channel of its GPU, which it returns; null if
    // no GPU has its address.
    GpuChannel *addNvml(const NvmlSample &sample, int64_t interval_ns);

private:
    std::string m_sys, m_proc;
    CpuChannel m_cpu;
    MemoryChannel m_memory;
    FanChannel m_fans;
    CoolingChannel m_cooling;
    FrameRecorder m_frames;
    DriverCounters m_counters;
    ContigFail m_contigFail;
    PmaLatency m_pmaLatency;
    // The driver's refused VRAM allocations (vram_pressure,
    // vidmem_alloc_fail) at the last sample, for the verdict.
    uint64_t m_vidmemFails = 0;
    bool m_haveVidmemFails = false;
    AudioChannel m_audio;
    display::Outputs m_display;
    std::vector<std::unique_ptr<GpuChannel>> m_gpus;
};
