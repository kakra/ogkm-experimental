// SPDX-License-Identifier: MIT
#include "bottleneck.h"

namespace bottleneck {

Result classify(const Input &in)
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
        r.verdict = Verdict::Gpu;
        r.rule = "GPU busy for at least 90 % of the frame time";
        return r;
    }
    if (in.vsync && waitShare >= kCapWaitShare) {
        r.verdict = Verdict::Cap;
        r.certain = haveGpu;
        r.rule = "vsync: the presenting thread waits for at least 30 % of the frame time "
                 "(acquire, present, fences)";
        return r;
    }
    if (haveGpu && gpuShare < kGpuNotBusy && !std::isnan(in.jitter) && in.jitter <= kSteadyJitter
        && !std::isnan(in.busiest) && in.busiest < kNotBusy) {
        r.verdict = Verdict::Cap;
        r.rule = "steady frame times with neither the GPU nor a thread busy";
        return r;
    }
    if (threadBusy && (!haveGpu || gpuShare < kGpuNotBusy)) {
        r.verdict = Verdict::Cpu;
        r.certain = haveGpu;
        r.thread = in.busiestName;
        r.rule = "a thread of the application at 90 % of a core or more, the GPU below 75 %";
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

std::string label(const Result &r)
{
    std::string s;
    switch (r.verdict) {
    case Verdict::None:
        return {};
    case Verdict::Cap:
        s = "VSync / cap";
        break;
    case Verdict::Gpu:
        s = "GPU";
        break;
    case Verdict::Cpu:
        s = r.thread.empty() ? "CPU" : "CPU · " + r.thread;
        break;
    case Verdict::Contention:
        s = "CPU contention";
        break;
    case Verdict::Unclear:
        s = "Unclear";
        break;
    }
    if (!r.certain)
        s += "?";
    return s;
}

} // namespace bottleneck
