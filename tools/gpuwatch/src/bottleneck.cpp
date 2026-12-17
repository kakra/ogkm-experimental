// SPDX-License-Identifier: MIT
#include "bottleneck.h"

#include <algorithm>

namespace bottleneck {

namespace {

Result rules(const Input &in)
{
    Result r;
    if (!(in.frameMs > 0))
        return r;
    const bool haveGpu = !std::isnan(in.gpuMs);
    const double gpuShare = !haveGpu                 ? NAN
                            : !std::isnan(in.gpuShare) ? in.gpuShare
                                                       : in.gpuMs / in.frameMs;
    const double waitShare = std::isnan(in.blockedMs) ? 0 : in.blockedMs / in.frameMs;
    const bool threadBusy = !std::isnan(in.busiest) && in.busiest >= kThreadBusy;

    // The GPU first: when it works through the frame, waits of the CPU
    // side are waits for it, not for a cap.
    if (haveGpu && gpuShare >= kGpuLimited) {
        // Busy at a low clock, nothing holding it back: it could go
        // faster, the frames wait for a cap.
        if (in.gpuClockShare < kGpuClockHeadroom && !in.gpuClockLimited) {
            r.verdict = Verdict::Cap;
            r.gpuUnattributed = !in.gpuAttributed;
            r.rule = "GPU busy for at least 90 % of the frame time, but below 80 % of its highest clock and "
                     "not held back: it clocks down to a frame cap";
            return r;
        }
        r.verdict = Verdict::Gpu;
        r.rule = "GPU busy for at least 90 % of the frame time";
        return r;
    }
    if (!std::isnan(in.gpuUtilization) && in.gpuUtilization >= kGpuUtilBusy) {
        r.verdict = Verdict::Gpu;
        r.gpuUnattributed = !in.gpuAttributed;
        r.rule = "GPU at least 95 % utilised (driver), part of its work outside the measured submissions";
        return r;
    }
    // Stalls on I/O or memory that hit the frames: before the cap rules, as
    // they explain bad frames a cap does not; the GPU first, as long GPU
    // frames would also make the spikes.
    {
        const bool cgroup = !std::isnan(in.ioStall) || !std::isnan(in.memoryStall);
        const double io = cgroup ? in.ioStall : in.systemIoStall;
        const double memory = cgroup ? in.memoryStall : in.systemMemoryStall;
        const double stall = std::max(std::isnan(io) ? 0.0 : io, std::isnan(memory) ? 0.0 : memory);
        const bool hit = (!std::isnan(in.spike) && in.spike >= kSpike)
                         || (!std::isnan(in.majorFaults) && in.majorFaults >= kFaultBurst)
                         || in.frameMs >= kSlowFrameMs;
        if (stall >= kStallShare && hit) {
            r.verdict = Verdict::Io;
            r.systemWide = !cgroup;
            r.certain = cgroup;
            r.rule = cgroup ? "the application's tasks stall on I/O or memory for at least 10 % of the "
                              "time, with frames twice the median, frames of 100 ms or more, or major page faults"
                            : "the system stalls on I/O or memory for at least 10 % of the time, with "
                              "frames twice the median, frames of 100 ms or more, or major page faults";
            return r;
        }
    }
    // Frames that keep their cap steadily are not held back by the CPU
    // load beside them: that is a note, not the verdict.
    const bool capped = in.vsync && waitShare >= kCapWaitShare;
    const bool unsteady = (!std::isnan(in.spike) && in.spike >= kSpike)
                          || (!std::isnan(in.jitter) && in.jitter > kUnsteady);
    const bool background = in.busyThreads >= kBackgroundThreads
                            || (!std::isnan(in.cpuPressure) && in.cpuPressure >= kCpuPressure);
    if (capped && !unsteady) {
        r.verdict = Verdict::Cap;
        r.certain = haveGpu;
        r.backgroundThreads = background ? std::max(in.busyThreads, 1) : 0;
        r.rule = "vsync: the presenting thread waits for at least 30 % of the frame time "
                 "(acquire, present, fences), and the frames are steady";
        return r;
    }
    // The CPU saturated: tasks of the application wait for cores. By its
    // own threads, when they used most of the busy core time (all cores,
    // e.g. shader compilation), else by other load.
    {
        const bool cgroup = !std::isnan(in.cpuPressure);
        const double pressure = cgroup ? in.cpuPressure : in.systemCpuPressure;
        if (!std::isnan(pressure) && pressure >= kCpuPressure && (unsteady || !capped)) {
            const bool own = !std::isnan(in.processCores) && !std::isnan(in.systemBusyCores)
                             && in.systemBusyCores > 0
                             && in.processCores >= kOwnShare * in.systemBusyCores;
            r.verdict = own ? Verdict::CpuAll : Verdict::Contention;
            r.certain = cgroup && haveGpu;
            r.rule = own ? "the application's threads wait for a core for at least 20 % of the time, "
                           "and the application itself keeps the cores busy"
                         : "the application's threads wait for a core for at least 20 % of the time, "
                           "mostly behind other load";
            return r;
        }
    }
    // The GPU held at its power or a thermal limit, busy for most of the
    // frame time: it limits, at the clocks it is allowed.
    if (haveGpu && gpuShare >= kGpuNotBusy && (in.gpuPowerLimited || in.gpuThermalLimited)) {
        r.verdict = Verdict::Gpu;
        r.gpuUnattributed = !in.gpuAttributed;
        r.rule = "GPU busy for at least 75 % of the frame time, its clocks held at a power or thermal limit";
        return r;
    }
    if (threadBusy && (!haveGpu || gpuShare < kGpuNotBusy)) {
        r.verdict = Verdict::Cpu;
        r.certain = haveGpu;
        r.thread = in.busiestName;
        r.rule = "a thread of the application at 90 % of a core or more, the GPU below 75 %";
        return r;
    }
    if (capped) {
        r.verdict = Verdict::Cap;
        r.certain = haveGpu;
        r.backgroundThreads = background ? std::max(in.busyThreads, 1) : 0;
        r.rule = "vsync: the presenting thread waits for at least 30 % of the frame time "
                 "(acquire, present, fences)";
        return r;
    }
    if (haveGpu && gpuShare < kGpuNotBusy && !std::isnan(in.jitter) && in.jitter <= kSteadyJitter
        && !std::isnan(in.busiest) && in.busiest < kNotBusy
        && (std::isnan(in.gpuUtilization) || in.gpuUtilization < kGpuUtilCapMax)) {
        r.verdict = Verdict::Cap;
        r.gpuUnattributed = !in.gpuAttributed && !std::isnan(in.gpuUtilization);
        r.rule = "steady frame times with neither the GPU nor a thread busy";
        return r;
    }
    if (!std::isnan(in.busiestDelay) && in.busiestDelay >= kContentionDelay) {
        r.verdict = Verdict::Contention;
        r.thread = in.busiestName;
        r.rule = "the busiest thread waits for a core for at least 20 % of the time";
        return r;
    }
    r.verdict = Verdict::Unclear;
    r.certain = haveGpu;
    r.rule = "no rule applies: sync stalls, shader compilation, I/O or a limiter in the game";
    return r;
}

} // namespace

Result classify(const Input &in)
{
    Result r = rules(in);
    if (r.gpuUnattributed)
        r.certain = false;
    const bool cpu = r.verdict == Verdict::Cpu || r.verdict == Verdict::CpuAll || r.verdict == Verdict::Contention;
    r.throttled = cpu && in.cpuThrottled;
    r.powerLimited = cpu && in.cpuPowerLimited;
    r.gpuPowerLimited = r.verdict == Verdict::Gpu && in.gpuPowerLimited;
    r.gpuThermalLimited = r.verdict == Verdict::Gpu && in.gpuThermalLimited;
    r.vramFull = r.verdict != Verdict::None
                 && (in.vramRefused > 0 || (in.vramRefused < 0 && in.vramShare >= kVramFull));
    return r;
}

std::string label(const Result &r)
{
    std::string s;
    switch (r.verdict) {
    case Verdict::None:
        return {};
    case Verdict::Cap:
        s = "VSync / cap";
        if (r.backgroundThreads)
            s += " · CPU busy in background";
        break;
    case Verdict::Gpu:
        s = "GPU";
        if (r.gpuPowerLimited || r.gpuThermalLimited)
            s += std::string(" · ") + (r.gpuPowerLimited ? "power" : "")
                 + (r.gpuPowerLimited && r.gpuThermalLimited ? " and " : "")
                 + (r.gpuThermalLimited ? "thermal" : "") + " limit";
        break;
    case Verdict::Cpu:
        s = r.thread.empty() ? "CPU" : "CPU · " + r.thread;
        break;
    case Verdict::Contention:
        s = "CPU · other load";
        break;
    case Verdict::Unclear:
        s = "Unclear";
        break;
    case Verdict::Io:
        s = "I/O / memory stalls";
        break;
    case Verdict::CpuAll:
        s = "CPU · all cores";
        break;
    }
    if (!r.certain)
        s += "?";
    if (r.vramFull)
        s += " · VRAM full";
    if (r.throttled || r.powerLimited)
        s += std::string(" · CPU throttled (") + (r.throttled ? "thermal" : "")
             + (r.throttled && r.powerLimited ? ", " : "") + (r.powerLimited ? "power limit" : "") + ")";
    return s;
}

} // namespace bottleneck
