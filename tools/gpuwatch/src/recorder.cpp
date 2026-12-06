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
    m_audio.sample(now, interval);
    // The GPU that renders: the busiest one.
    FrameRecorder::GpuClock clock;
    double busiest = -1;
    for (const auto &g : m_gpus) {
        const double busy = g->value(GpuQuantity::Busy);
        if (busy > busiest) {
            busiest = busy;
            clock = {g->clockShare(), g->clockLimited(), busy / 100};
        }
    }
    m_frames.sample(now, interval, m_cpu.last(), clock);
    // The CPU clock where the application's busiest thread runs.
    m_cpu.sampleFocus(now, interval, m_frames.endedAt() ? -1 : m_frames.cpu().busiestProcessor);
}

void Recorder::sampleSlow(int64_t now, int64_t interval)
{
    for (const auto &g : m_gpus)
        g->sampleLink(now, interval);
    m_frames.scan(now);
}

GpuChannel *Recorder::addNvml(const NvmlSample &sample, int64_t interval)
{
    GpuChannel *channel = gpu(sample.pci);
    if (channel)
        channel->addNvml(sample, interval);
    return channel;
}
