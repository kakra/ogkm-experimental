// SPDX-License-Identifier: MIT
#include "framerecorder.h"

#include <algorithm>
#include <cmath>

#include <unistd.h>

FrameRecorder::FrameRecorder(const std::string &dir, const std::string &proc)
    : m_proc(proc)
    , m_clients(dir)
    , m_threadCpu(proc)
    , m_systemCpu(proc + "/stat")
    , m_processScan(proc)
{
    restart();
}

const FrameClient *FrameRecorder::selected() const
{
    for (const auto &c : m_clients.clients()) {
        if (c->pid == m_pid && c->startTime == m_start)
            return c.get();
    }
    return nullptr;
}

void FrameRecorder::scan(int64_t now)
{
    m_clients.scan(now);
    // The kept series of runs that left the list.
    const auto &clients = m_clients.clients();
    for (auto it = m_runs.begin(); it != m_runs.end();) {
        const bool listed = std::any_of(clients.begin(), clients.end(), [&](const auto &c) {
            return c->pid == it->first.first && c->startTime == it->first.second;
        });
        it = listed ? std::next(it) : m_runs.erase(it);
    }
    choose();
}

void FrameRecorder::follow(int pid, uint64_t start)
{
    // The run before keeps its series while it is in the list, and if it
    // ended the threads it had at its end; the one followed now gets its
    // own back.
    if (const FrameClient *c = selected()) {
        Run &run = m_runs[{m_pid, m_start}];
        if (c->ended)
            run.ranking = std::move(m_ranking);
        run.busiest = std::move(m_busiest);
        run.processCpu = std::move(m_processCpu);
        run.gpuShare = std::move(m_gpuShare);
        run.waitShare = std::move(m_waitShare);
        run.delay = std::move(m_delay);
        run.stall = std::move(m_stall);
        for (int v = 0; v < kVerdicts; ++v)
            run.verdicts[v] = std::move(m_verdicts[v]);
    }
    m_pid = pid;
    m_start = start;
    restart();
    if (const auto it = m_runs.find({pid, start}); it != m_runs.end()) {
        Run &run = it->second;
        m_busiest = std::move(run.busiest);
        m_processCpu = std::move(run.processCpu);
        m_gpuShare = std::move(run.gpuShare);
        m_waitShare = std::move(run.waitShare);
        m_delay = std::move(run.delay);
        m_stall = std::move(run.stall);
        for (int v = 0; v < kVerdicts; ++v)
            m_verdicts[v] = std::move(run.verdicts[v]);
        m_ranking = std::move(run.ranking);
        m_runs.erase(it);
    }
}

void FrameRecorder::choose()
{
    // The newest presenting client, unless the user picked one: a running
    // one holds while it runs; an ended one, a look back, until a client
    // starts that wasn't there when it was picked.
    const auto &clients = m_clients.clients();
    const FrameClient *chosen = selected();
    if (chosen && m_picked) {
        if (!chosen->ended)
            return;
        if (m_pickedEnded && std::none_of(clients.begin(), clients.end(), [&](const auto &c) {
                return !c->ended && c->startTime > m_pickedNewest;
            }))
            return;
        m_picked = false;
    }
    const FrameClient *newest = nullptr;
    for (const auto &c : clients) {
        // The most recently started process, not the one found last.
        if (!c->ended && (!newest || c->startTime > newest->startTime))
            newest = c.get();
    }
    if (newest || !chosen) {
        if (!chosen)
            m_picked = false;
        chosen = newest ? newest : (clients.empty() ? nullptr : clients.back().get());
    }
    if (chosen && (chosen->pid != m_pid || chosen->startTime != m_start))
        follow(chosen->pid, chosen->startTime);
}

void FrameRecorder::select(const FrameClient *client)
{
    m_picked = client != nullptr;
    m_pickedEnded = client && client->ended;
    m_pickedNewest = 0;
    for (const auto &c : m_clients.clients())
        m_pickedNewest = std::max(m_pickedNewest, c->startTime);
    const int pid = client ? client->pid : 0;
    const uint64_t start = client ? client->startTime : 0;
    if (pid != m_pid || start != m_start)
        follow(pid, start);
    if (!client)
        choose();
    // Its series at once, before the next sample.
    if (const FrameClient *c = selected()) {
        m_fps = c->fps;
        m_frameTime = c->frameTime;
        m_gpuTime = c->gpuTime;
    }
}

void FrameRecorder::restart()
{
    ++m_selection;
    m_threadCpu.reset(m_pid, m_start);
    m_cpu = ThreadCpu::Result();
    m_busiest = SeriesStore();
    m_processCpu = SeriesStore();
    m_ranking.clear();
    // The application's cgroup for its pressure, if this gpuwatch sees it.
    const std::string cgroup = m_pid ? cgroupDir(m_pid, m_proc) : std::string();
    m_ioCgroup.setPath(cgroup.empty() ? std::string() : cgroup + "/io.pressure");
    m_memoryCgroup.setPath(cgroup.empty() ? std::string() : cgroup + "/memory.pressure");
    m_cpuCgroup.setPath(cgroup.empty() ? std::string() : cgroup + "/cpu.pressure");
    m_ioSystem.setPath(m_proc + "/pressure/io");
    m_memorySystem.setPath(m_proc + "/pressure/memory");
    m_cpuSystem.setPath(m_proc + "/pressure/cpu");
    if (!cgroup.empty() && access((cgroup + "/memory.stat").c_str(), R_OK) == 0)
        m_swapIns.setPath(cgroup + "/memory.stat", true);
    else
        m_swapIns.setPath(m_proc + "/vmstat", false);
    for (SeriesStore *store : {&m_gpuShare, &m_waitShare, &m_delay, &m_stall})
        *store = SeriesStore();
    for (SeriesStore &store : m_verdicts)
        store = SeriesStore();
    m_recent.clear();
    m_shown = bottleneck::Result();
    m_inputs = Inputs();
    m_history.clear();
    m_live.clear();
    m_endedAt = 0;
}

void FrameRecorder::sample(int64_t now, int64_t interval, const CpuSensors::Sample &cpu, const GpuClock &gpu)
{
    m_clients.sample(now, interval);
    const FrameClient *c = selected();
    // A client that ended: its series hold their last picture, at the
    // time of its last frame, and take no more samples.
    m_endedAt = c && c->ended ? std::max<int64_t>(c->lastFrameNs(), 1) : 0;
    if (c) {
        // Copies of the chosen client's series: the charts keep their
        // stores whichever client is shown.
        m_fps = c->fps;
        m_frameTime = c->frameTime;
        m_gpuTime = c->gpuTime;
        m_gaps = c->gaps;
    } else {
        m_fps.add(now, NAN, interval);
        m_frameTime.add(now, NAN, interval);
        m_gpuTime.add(now, NAN, interval);
        m_gaps.add(now, NAN, interval);
    }
    if (m_endedAt)
        return;
    // CPU time of the chosen client's threads, only of that one.
    m_cpu = c ? m_threadCpu.sample() : ThreadCpu::Result();
    m_busiest.add(now, m_cpu.busiest, interval);
    m_processCpu.add(now, m_cpu.process, interval);
    judge(c, now, interval, cpu, gpu);
}

void FrameRecorder::judge(const FrameClient *c, int64_t now, int64_t interval, const CpuSensors::Sample &cpu,
                          const GpuClock &gpu)
{
    using namespace bottleneck;
    Result result;
    Inputs &in = m_inputs;
    in.window = FrameClient::Window();
    in.ioCgroup = m_ioCgroup.sample(now);
    in.memoryCgroup = m_memoryCgroup.sample(now);
    in.ioSystem = m_ioSystem.sample(now);
    in.memorySystem = m_memorySystem.sample(now);
    in.cpuCgroup = m_cpuCgroup.sample(now);
    in.cpuSystem = m_cpuSystem.sample(now);
    in.systemCores = m_systemCpu.sample();
    in.swapIns = m_swapIns.sample(now);
    in.cores = m_systemCpu.cores();
    in.majorFaults = m_cpu.ok ? m_cpu.majorFaults : 0;
    in.cgroupSeen = !m_ioCgroup.path().empty();
    in.presenting = c && c->presenting(now);
    in.gapNs = c && c->gapSince(now) ? now - c->gapSince(now) : 0;
    in.gpuUtilization = gpu.utilization;
    in.vramShare = gpu.vramShare;
    if (std::isnan(gpu.vramRefused)) {
        m_vramRefusals.clear();
        in.vramRefused = -1;
    } else {
        if (gpu.vramRefused > 0)
            m_vramRefusals.emplace_back(now, gpu.vramRefused);
        while (!m_vramRefusals.empty() && now - m_vramRefusals.front().first > kVramRefusedNs)
            m_vramRefusals.pop_front();
        double refused = 0;
        for (const auto &r : m_vramRefusals)
            refused += r.second;
        in.vramRefused = int(std::min(refused, 1e9));
    }
    if (in.presenting && !in.gapNs) {
        in.window = c->window(now, 1'000'000'000LL);
        const FrameClient::Window &w = in.window;
        Input i;
        i.frameMs = w.frameMs;
        i.jitter = w.jitter;
        i.blockedMs = w.blockedMs;
        i.gpuMs = w.gpuMs;
        i.gpuShare = w.gpuShare;
        i.vsync = FrameClient::vsyncMode(c->presentMode);
        i.spike = w.spike;
        i.ioStall = in.ioCgroup.some;
        i.memoryStall = in.memoryCgroup.some;
        i.systemIoStall = in.ioSystem.some;
        i.systemMemoryStall = in.memorySystem.some;
        i.majorFaults = m_cpu.ok ? in.majorFaults : NAN;
        i.cpuPressure = in.cpuCgroup.some;
        i.systemCpuPressure = in.cpuSystem.some;
        i.processCores = m_cpu.ok ? m_cpu.process : NAN;
        i.systemBusyCores = in.systemCores;
        i.busyThreads = m_cpu.ok ? m_cpu.busyThreads : 0;
        i.cpuThrottled = cpu.packageThrottled || cpu.coreThrottled;
        i.cpuPowerLimited = cpu.powerLimited;
        i.gpuClockShare = gpu.share;
        i.gpuClockLimited = gpu.limited;
        i.gpuPowerLimited = gpu.powerLimited;
        i.gpuThermalLimited = gpu.thermalLimited;
        i.gpuUtilization = gpu.utilization;
        i.gpuAttributed = gpu.attributed;
        i.vramShare = in.vramShare;
        i.vramRefused = in.vramRefused < 0 ? -1 : in.vramRefused > 0 ? 1 : 0;
        if (m_cpu.ok) {
            i.busiest = m_cpu.busiest;
            i.busiestName = m_cpu.busiestName;
            i.busiestDelay = m_cpu.busiestDelay;
        }
        result = classify(i);
    }
    const FrameClient::Window &w = in.window;
    m_gpuShare.add(now, 100 * w.gpuShare, interval);
    m_waitShare.add(now, 100 * w.blockedMs / w.frameMs, interval);
    m_delay.add(now, m_cpu.ok ? m_cpu.busiestDelay : NAN, interval);
    const double io = in.cgroupSeen ? in.ioCgroup.some : in.ioSystem.some;
    const double memory = in.cgroupSeen ? in.memoryCgroup.some : in.memorySystem.some;
    in.stall = std::isnan(io) && std::isnan(memory)
                   ? NAN
                   : 100 * std::max(std::isnan(io) ? 0.0 : io, std::isnan(memory) ? 0.0 : memory);
    m_stall.add(now, c && !c->ended ? in.stall : NAN, interval);
    for (int v = 0; v < kVerdicts; ++v)
        m_verdicts[v].add(now, result.verdict == Verdict::None ? NAN : double(int(result.verdict) == v + 1),
                          interval);
    if (c && !c->ended)
        keep(c, result, now, interval, gpu);

    // Who the other load is: a scan of all processes, once a second and
    // only while the verdict is (or just turned) other load.
    if (in.presenting) {
        if (result.verdict == Verdict::Contention || m_shown.verdict == Verdict::Contention) {
            if (now - m_processScan.lastNs() >= ::ProcessCpu::kInterval)
                m_otherLoad = m_processScan.sample(now, c->pid);
        } else if (m_processScan.lastNs()) {
            m_processScan.reset();
            m_otherLoad.clear();
        }
        m_ranking.update(now, m_cpu.top, !in.gapNs);
    }

    // Shown: the most frequent verdict of the last 2 s, so one odd sample
    // doesn't flip it. Without frames (the client paused, or ending) it
    // keeps the last one; in a gap it goes to none.
    // A gap ends what came before it: the frames after it start anew.
    if (in.gapNs)
        m_recent.clear();
    if (in.presenting || !c || in.gapNs)
        m_recent.push_back(result);
    while (m_recent.size() > 8)
        m_recent.pop_front();
    // One count per Verdict, CpuAll the last.
    constexpr int kCounts = int(Verdict::CpuAll) + 1;
    int counts[kCounts] = {};
    for (const Result &r : m_recent)
        ++counts[int(r.verdict)];
    int best = 0;
    for (int v = 1; v < kCounts; ++v) {
        if (counts[v] > counts[best] || (best == 0 && counts[v] > 0))
            best = v;
    }
    m_shown = Result();
    for (auto it = m_recent.rbegin(); it != m_recent.rend(); ++it) {
        if (int(it->verdict) == best) {
            m_shown = *it;
            break;
        }
    }
}

void FrameRecorder::keep(const FrameClient *c, const bottleneck::Result &result, int64_t now, int64_t interval,
                         const GpuClock &gpu)
{
    const FrameClient::Window &w = m_inputs.window;
    optimize::Sample s;
    s.t_ns = now;
    s.interval_ns = interval;
    s.result = result;
    s.frameMs = w.frameMs;
    s.jitter = w.jitter;
    s.gpuShare = w.gpuShare;
    s.gpuUtilization = gpu.utilization;
    s.busiest = m_cpu.ok ? m_cpu.busiest : NAN;
    s.vramShare = m_inputs.vramShare;
    s.vramUsed = gpu.vramUsed;
    s.vramTotal = gpu.vramTotal;
    s.vramRefused = gpu.vramRefused;
    const bool cgroup = m_inputs.cgroupSeen;
    s.ioStall = cgroup ? m_inputs.ioCgroup.some : m_inputs.ioSystem.some;
    s.memoryStall = cgroup ? m_inputs.memoryCgroup.some : m_inputs.memorySystem.some;
    s.majorFaults = m_cpu.ok ? m_inputs.majorFaults : NAN;
    s.swapIns = m_inputs.swapIns;
    if (result.verdict != bottleneck::Verdict::None && w.frameMs > 0) {
        const FrameClient::Counts n = c->counts(now, interval, optimize::kSpikeFactor * w.frameMs);
        s.frames = n.frames;
        s.spikes = n.spikes;
    }
    m_history.push_back(s);
    while (!m_history.empty() && m_history.front().t_ns <= now - kHistoryNs)
        m_history.pop_front();
    m_live.add(s, m_display);
}
