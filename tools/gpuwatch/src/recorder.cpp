// SPDX-License-Identifier: MIT
#include "recorder.h"

#include "cooling.h"

Recorder::Recorder(const std::string &fanConfig, const std::string &sys, const std::string &proc,
                   const std::string &shm)
    : m_sys(sys)
    , m_proc(proc)
    , m_cpu(sys, proc + "/stat")
    , m_memory(proc)
    , m_fans(sys + "/class/hwmon", fanConfig)
    , m_frames(shm, proc)
{
    m_cooling.setIntake(cooling::findSensor(m_fans.temps().sensors(), cooling::intakeKey(fanConfig)));
}

Recorder::~Recorder() = default;

GpuChannel &Recorder::addGpu(const GpuDevice &device)
{
    m_gpus.push_back(std::make_unique<GpuChannel>(device, m_sys, m_proc));
    m_cooling.addGpu();
    return *m_gpus.back();
}

void Recorder::applyConfig(const std::string &config)
{
    m_fans.applyConfig(config);
    m_cooling.setIntake(cooling::findSensor(m_fans.temps().sensors(), cooling::intakeKey(config)));
}

GpuChannel *Recorder::gpu(const std::string &pci) const
{
    for (const auto &g : m_gpus) {
        if (g->device().pci == pci)
            return g.get();
    }
    return nullptr;
}

void Recorder::sample(int64_t now, int64_t interval)
{
    m_cpu.sample(now, interval);
    m_fans.sample(now, interval, m_cpu.last().packageTemp);
    m_memory.sample(now, interval);
    for (const auto &g : m_gpus)
        g->sample(now, interval);
    m_cooling.sample(now, interval, m_cpu, m_fans, m_gpus);
    m_counters.sample(now, interval);
    m_contigFail.sample(now, interval);
    m_audio.sample(now, interval);
    // The GPU the selected application renders on, as its layer reports;
    // else the busiest one, which is only sure to be it with one GPU.
    FrameRecorder::GpuClock clock;
    const FrameClient *client = m_frames.selected();
    const GpuChannel *render = client ? renderGpu(client->device) : nullptr;
    // A single GPU is the one, unless the layer names another (one
    // gpuwatch does not watch).
    const bool attributed = render || (m_gpus.size() == 1 && !(client && client->device.vendor));
    double busiest = -1;
    for (const auto &g : m_gpus) {
        const double busy = g->value(GpuQuantity::Busy);
        if (render ? g.get() == render : busy > busiest) {
            busiest = busy;
            clock = {g->clockShare(), g->clockLimited(), busy / 100, attributed};
            clock.powerLimited = g->clockLimitedBy(ReasonGroup::Power);
            clock.thermalLimited = g->clockLimitedBy(ReasonGroup::Thermal);
            const double used = g->value(GpuQuantity::VramUsed), total = g->value(GpuQuantity::VramTotal);
            if (total > 0) {
                clock.vramShare = used / total;
                clock.vramUsed = uint64_t(used * (1ULL << 30));
                clock.vramTotal = uint64_t(total * (1ULL << 30));
            }
        }
    }
    // The VRAM allocations the driver refused since the last sample, where
    // it counts them (the ogkm series; one count for all its GPUs). A
    // counter without a line for them has not seen one.
    const DriverCounters::Counter *pressure = nullptr;
    for (const auto &counter : m_counters.counters()) {
        if (counter->name == "vram_pressure" && counter->ok)
            pressure = counter.get();
    }
    if (pressure) {
        const DriverCounters::Entry *fails = pressure->entry("vidmem_alloc_fail");
        const uint64_t count = fails ? fails->count : 0;
        clock.vramRefused = m_haveVidmemFails && count >= m_vidmemFails ? double(count - m_vidmemFails) : 0;
        m_vidmemFails = count;
        m_haveVidmemFails = true;
    } else {
        m_haveVidmemFails = false;
    }
    m_frames.setDisplay(client ? displayFor(*client) : optimize::Display());
    m_frames.sample(now, interval, m_cpu.last(), clock);
    // The CPU clock where the application's busiest thread runs.
    m_cpu.sampleFocus(now, interval, m_frames.endedAt() ? -1 : m_frames.cpu().busiestProcessor);
}

optimize::Display Recorder::displayFor(const FrameClient &client) const
{
    optimize::Display d;
    const display::Snapshot outputs = m_display.latest();
    const display::Match m = display::match(outputs, client.width, client.height, client.pid);
    if (m.index >= 0) {
        const display::Output &o = outputs.outputs[size_t(m.index)];
        d.refreshHz = o.refreshHz;
        d.vrr = o.vrrEnabled;
    }
    d.fifo = FrameClient::vsyncMode(client.presentMode);
    return d;
}

const GpuChannel *Recorder::renderGpu(const FrameClient::Device &device) const
{
    if (!device.vendor)
        return nullptr;
    if (!device.pci.empty())
        return gpu(device.pci);
    // Without the PCI address: the only GPU of that vendor and model.
    const GpuChannel *found = nullptr;
    for (const auto &g : m_gpus) {
        if (g->device().vendor != device.vendor || g->device().device != device.device)
            continue;
        if (found)
            return nullptr;
        found = g.get();
    }
    return found;
}

void Recorder::openVidmem(const std::string &procDir)
{
    for (const auto &g : m_gpus)
        g->openVidmem(procDir);
    m_contigFail.open(procDir + "/pma_contig_fail");
    m_pmaLatency.open(procDir + "/pma_latency");
}

void Recorder::sampleSlow(int64_t now, int64_t interval)
{
    for (const auto &g : m_gpus) {
        g->sampleLink(now, interval);
        g->sampleVidmem(now, interval);
    }
    m_pmaLatency.sample(now);
    m_frames.scan(now);
}

GpuChannel *Recorder::addNvml(const NvmlSample &sample, int64_t interval)
{
    GpuChannel *channel = gpu(sample.pci);
    if (channel)
        channel->addNvml(sample, interval);
    return channel;
}
