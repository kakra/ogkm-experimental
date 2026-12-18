// SPDX-License-Identifier: MIT
#include "optimize.h"

#include <algorithm>
#include <cstring>

namespace optimize {

namespace {

using bottleneck::Verdict;

double median(std::vector<double> v)
{
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return std::isnan(x); }), v.end());
    if (v.empty())
        return NAN;
    const size_t k = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
    return v[k];
}

double percentile(std::vector<double> v, double p)
{
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return std::isnan(x); }), v.end());
    if (v.empty())
        return NAN;
    const size_t k = std::min(v.size() - 1, size_t(p * double(v.size() - 1) + 0.5));
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
    return v[k];
}

double peak(const std::vector<double> &v)
{
    double m = NAN;
    for (double x : v)
        if (!std::isnan(x) && (std::isnan(m) || x > m))
            m = x;
    return m;
}

bool counted(const Sample &s)
{
    return s.result.verdict != Verdict::None && s.interval_ns > 0;
}

bool cpuVerdict(Verdict v)
{
    return v == Verdict::Cpu || v == Verdict::CpuAll || v == Verdict::Contention;
}

// The frame time of the capped samples, NaN where too few are capped to
// call it a cap.
double capFrameMs(const std::vector<const Sample *> &samples, int64_t total)
{
    std::vector<double> capped;
    int64_t ns = 0;
    for (const Sample *s : samples) {
        if (s->result.verdict == Verdict::Cap) {
            capped.push_back(s->frameMs);
            ns += s->interval_ns;
        }
    }
    if (!total || double(ns) / double(total) < kCapShare)
        return NAN;
    return median(capped);
}

bool has(const std::vector<const char *> &ids, const char *id)
{
    return std::find_if(ids.begin(), ids.end(), [&](const char *x) { return std::strcmp(x, id) == 0; })
           != ids.end();
}

const std::vector<const char *> &sampleIds()
{
    static const std::vector<const char *> ids = {id::VramFull,  id::VramTight,    id::GpuBound,  id::CpuThread,
                                                  id::CpuAll,    id::CpuOther,     id::CpuThrottled, id::RamStalls,
                                                  id::IoStalls,  id::UnsteadyCap};
    return ids;
}

// The finding a spike is put down to: the most specific of its sample.
// Nearly full VRAM comes before the GPU: a spike while the GPU is busy
// and its memory nearly full is more likely an upload or an eviction
// than the load (a guess, not measured).
std::string causeOf(const std::vector<const char *> &ids)
{
    static const char *const order[] = {id::VramFull,  id::RamStalls,   id::IoStalls,  id::CpuAll,
                                        id::CpuOther,  id::CpuThread,   id::UnsteadyCap, id::VramTight,
                                        id::GpuBound};
    for (const char *o : order)
        if (has(ids, o))
            return o;
    return "unclear";
}

Figures figuresOf(const std::string &fid, const std::vector<const Sample *> &held, int64_t heldNs)
{
    Figures f;
    std::vector<double> vram, gpuShare, util, busiest, stall, faults, jitter, swapIns;
    double refused = 0;
    bool refusals = false;
    int power = 0, thermal = 0;
    std::map<std::string, int> threads;
    for (const Sample *s : held) {
        vram.push_back(s->vramShare);
        if (!std::isnan(s->vramShare) && (std::isnan(f.vramPeak) || s->vramShare >= f.vramPeak)) {
            f.vramPeak = s->vramShare;
            f.vramPeakBytes = s->vramUsed;
            f.vramTotal = s->vramTotal;
        }
        gpuShare.push_back(s->gpuShare);
        util.push_back(s->gpuUtilization);
        busiest.push_back(s->busiest);
        const double st = std::max(std::isnan(s->ioStall) ? 0.0 : s->ioStall,
                                   std::isnan(s->memoryStall) ? 0.0 : s->memoryStall);
        stall.push_back(std::isnan(s->ioStall) && std::isnan(s->memoryStall) ? NAN : st);
        faults.push_back(s->majorFaults);
        swapIns.push_back(s->swapIns);
        jitter.push_back(s->jitter);
        if (!std::isnan(s->vramRefused)) {
            refused += s->vramRefused;
            refusals = true;
        }
        if (!s->result.thread.empty())
            ++threads[s->result.thread];
        power += s->result.gpuPowerLimited;
        thermal += s->result.gpuThermalLimited;
    }
    f.vramMedian = median(vram);
    if (refusals && heldNs > 0)
        f.refusedPerSecond = refused * 1e9 / double(heldNs);
    f.gpuShareMedian = median(gpuShare);
    f.gpuSharePeak = peak(gpuShare);
    f.gpuUtilizationMedian = median(util);
    f.busiestMedian = median(busiest);
    f.stallMedian = median(stall);
    f.faultsMedian = median(faults);
    f.swapInsMedian = median(swapIns);
    f.jitterMedian = median(jitter);
    if ((fid == id::GpuBound || fid.empty()) && !held.empty()) {
        f.powerShare = double(power) / double(held.size());
        f.thermalShare = double(thermal) / double(held.size());
    }
    if (fid == id::CpuThread && !threads.empty()) {
        const auto top = std::max_element(threads.begin(), threads.end(),
                                          [](const auto &a, const auto &b) { return a.second < b.second; });
        f.thread = top->first;
        f.threadShare = double(top->second) / double(held.size());
    }
    return f;
}

} // namespace

Kind kindOf(const std::string &fid)
{
    if (fid == id::HeadroomGpu || fid == id::HeadroomVram)
        return Kind::Headroom;
    if (fid == id::VramTight || fid == id::CpuThrottled || fid == id::CpuOther || fid == id::VrrCeiling)
        return Kind::Note;
    return Kind::Problem;
}

Impact impactOf(double timeShare, double spikeShare)
{
    const double sp = std::isnan(spikeShare) ? 0 : spikeShare;
    if (timeShare >= kHighTime || sp >= kHighSpikes)
        return Impact::High;
    if (timeShare >= kMediumTime || sp >= kMediumSpikes)
        return Impact::Medium;
    if (timeShare >= kLowTime || sp >= kLowSpikes)
        return Impact::Low;
    return Impact::None;
}

std::vector<const char *> sampleFindings(const Sample &s, double capMs)
{
    std::vector<const char *> ids;
    if (!counted(s))
        return ids;
    const bottleneck::Result &r = s.result;
    const Verdict v = r.verdict;
    if (r.vramFull)
        ids.push_back(id::VramFull);
    else if (s.vramShare >= kVramTight)
        ids.push_back(id::VramTight);
    if (v == Verdict::Gpu)
        ids.push_back(id::GpuBound);
    if (v == Verdict::Cpu)
        ids.push_back(id::CpuThread);
    if (v == Verdict::CpuAll)
        ids.push_back(id::CpuAll);
    if (v == Verdict::Contention)
        ids.push_back(id::CpuOther);
    if (cpuVerdict(v) && (r.throttled || r.powerLimited))
        ids.push_back(id::CpuThrottled);
    if (v == Verdict::Io) {
        // Pages read back from swap: the memory runs short, not the disk
        // is slow. Without the rate, memory stalls (reclaim, refaults) at
        // least as long as the I/O stalls say the same.
        const bool memory = !std::isnan(s.swapIns)
                                ? s.swapIns >= kSwapInRam
                                : !std::isnan(s.memoryStall) && (std::isnan(s.ioStall) || s.memoryStall >= s.ioStall);
        ids.push_back(memory ? id::RamStalls : id::IoStalls);
    }
    if (v == Verdict::Unclear && s.jitter > kUnsteadyJitter && !std::isnan(capMs)
        && std::abs(s.frameMs / capMs - 1) <= kCapMatch)
        ids.push_back(id::UnsteadyCap);
    return ids;
}

bool atTarget(const Sample &s, double targetFps)
{
    return targetFps > 0 && s.frameMs > 0 && s.frameMs <= 1000.0 / targetFps * (1 + kAtTarget)
           && !(s.jitter > kUnsteadyJitter);
}

const Finding *Summary::find(const std::string &fid) const
{
    for (const Finding &f : findings)
        if (f.id == fid)
            return &f;
    return nullptr;
}

Summary analyze(const std::vector<Sample> &samples, const Display &display)
{
    Summary sum;
    sum.display = display;
    std::vector<const Sample *> used;
    for (const Sample &s : samples) {
        if (!counted(s))
            continue;
        used.push_back(&s);
        sum.ns += s.interval_ns;
        sum.frames += s.frames;
        sum.spikes += s.spikes;
    }
    if (used.empty())
        return sum;

    std::vector<double> fps;
    for (const Sample *s : used)
        fps.push_back(s->frameMs > 0 ? 1000.0 / s->frameMs : NAN);
    sum.medianFps = median(fps);
    std::vector<double> busiest;
    for (const Sample *s : used)
        busiest.push_back(s->busiest);
    sum.busiestP95 = percentile(busiest, 0.95);
    sum.lowFps = percentile(fps, 0.05);
    const double capMs = capFrameMs(used, sum.ns);
    if (capMs > 0)
        sum.capFps = 1000.0 / capMs;
    sum.targetFps = display.refreshHz;
    if (!std::isnan(sum.capFps)
        && (std::isnan(sum.targetFps) || sum.capFps < sum.targetFps * (1 - kCapBelowRefresh))) {
        sum.targetFps = sum.capFps;
        sum.targetIsCap = true;
    }
    sum.targetHeld = !std::isnan(sum.targetFps) && sum.medianFps >= kTargetHeld * sum.targetFps;
    sum.overall = figuresOf(std::string(), used, sum.ns);

    // Per sample what held, and the spikes by cause: each spike counts
    // for one finding only, else every finding of a sample with spikes
    // would explain all of them.
    std::map<std::string, std::vector<const Sample *>> held;
    std::map<std::string, int64_t> heldNs, missedNs, heldSpikes;
    std::map<std::string, int> causes;
    for (const Sample *s : used) {
        const auto ids = sampleFindings(*s, capMs);
        const bool met = atTarget(*s, sum.targetFps);
        for (const char *i : ids) {
            held[i].push_back(s);
            heldNs[i] += s->interval_ns;
            if (!met || kindOf(i) != Kind::Problem)
                missedNs[i] += s->interval_ns;
        }
        if (s->spikes) {
            const std::string cause = causeOf(ids);
            causes[cause] += s->spikes;
            heldSpikes[cause] += s->spikes;
        }
    }

    const bool enoughSpikes = sum.spikes >= kMinSpikes;
    std::vector<Finding> all;
    for (const char *i : sampleIds()) {
        if (!heldNs.count(i))
            continue;
        Finding f;
        f.id = i;
        f.kind = kindOf(i);
        f.ns = heldNs[i];
        f.timeShare = double(missedNs[i]) / double(sum.ns);
        if (enoughSpikes)
            f.spikeShare = double(heldSpikes[i]) / double(sum.spikes);
        f.impact = impactOf(f.timeShare, f.spikeShare);
        f.figures = figuresOf(i, held[i], f.ns);
        if (f.id == id::UnsteadyCap)
            f.figures.capFps = sum.capFps;
        all.push_back(std::move(f));
    }

    // Stutter: by its rate, as every spike is in its time.
    const double minutes = double(sum.ns) / 60e9;
    const double rate = minutes > 0 ? double(sum.spikes) / minutes : 0;
    if (rate >= kStutterLow && enoughSpikes) {
        Finding f;
        f.id = id::Stutter;
        f.kind = Kind::Problem;
        f.impact = rate >= kStutterHigh ? Impact::High : rate >= kStutterMedium ? Impact::Medium : Impact::Low;
        for (const Sample *s : used)
            if (s->spikes)
                f.ns += s->interval_ns;
        f.timeShare = double(f.ns) / double(sum.ns);
        f.spikeShare = 1;
        f.figures.spikesPerMinute = rate;
        for (const auto &c : causes)
            f.figures.causes.push_back(c);
        std::stable_sort(f.figures.causes.begin(), f.figures.causes.end(),
                         [](const auto &a, const auto &b) { return a.second > b.second; });
        all.push_back(std::move(f));
    }

    // VRR at its ceiling with FIFO.
    if (display.vrr == 1 && display.fifo && display.refreshHz > 0) {
        int64_t ns = 0;
        for (const Sample *s : used)
            if (s->frameMs > 0 && 1000.0 / s->frameMs >= display.refreshHz - kVrrCeilingFps)
                ns += s->interval_ns;
        const double share = double(ns) / double(sum.ns);
        if (share >= kVrrCeilingShare) {
            Finding f;
            f.id = id::VrrCeiling;
            f.kind = Kind::Note;
            f.ns = ns;
            f.timeShare = share;
            f.impact = impactOf(share, NAN);
            all.push_back(std::move(f));
        }
    }

    // Headroom, over a long enough stretch only.
    if (sum.ns >= kHeadroomMinNs) {
        std::vector<const Sample *> room;
        int64_t roomNs = 0;
        for (const Sample *s : used) {
            const Verdict v = s->result.verdict;
            if ((v == Verdict::Cap || v == Verdict::Cpu) && s->gpuShare < kHeadroomGpuShare
                && !(s->gpuUtilization >= kHeadroomGpuUtil)) {
                room.push_back(s);
                roomNs += s->interval_ns;
            }
        }
        const double gpuBound = heldNs.count(id::GpuBound) ? double(heldNs[id::GpuBound]) / double(sum.ns) : 0;
        if (double(roomNs) / double(sum.ns) >= kHeadroomShare && gpuBound < kLowTime) {
            Finding f;
            f.id = id::HeadroomGpu;
            f.kind = Kind::Headroom;
            f.ns = roomNs;
            f.timeShare = double(roomNs) / double(sum.ns);
            f.figures = figuresOf(f.id, used, sum.ns);
            all.push_back(std::move(f));
        }
        bool known = false, full = false;
        for (const Sample *s : used) {
            known = known || !std::isnan(s->vramShare);
            full = full || s->vramShare > kHeadroomVram || s->result.vramFull || s->vramRefused > 0;
        }
        if (known && !full) {
            Finding f;
            f.id = id::HeadroomVram;
            f.kind = Kind::Headroom;
            f.ns = sum.ns;
            f.timeShare = 1;
            f.figures = figuresOf(f.id, used, sum.ns);
            all.push_back(std::move(f));
        }
    }

    for (Finding &f : all) {
        if (f.kind != Kind::Headroom && f.impact == Impact::None) {
            ++sum.hidden;
            continue;
        }
        sum.findings.push_back(std::move(f));
    }
    std::stable_sort(sum.findings.begin(), sum.findings.end(), [](const Finding &a, const Finding &b) {
        if (a.kind != b.kind)
            return int(a.kind) < int(b.kind);
        if (a.impact != b.impact)
            return int(a.impact) > int(b.impact);
        return a.timeShare > b.timeShare;
    });

    Impact worst = Impact::None;
    for (const Finding &f : sum.findings)
        if (f.kind == Kind::Problem && int(f.impact) > int(worst))
            worst = f.impact;
    if (worst == Impact::High)
        sum.status = Status::NotSmooth;
    else if (worst == Impact::Medium || (!std::isnan(sum.targetFps) && !sum.targetHeld))
        sum.status = Status::Tight;
    else
        sum.status = Status::Smooth;
    return sum;
}

// --- live ------------------------------------------------------------------

void Live::clear()
{
    m_samples.clear();
    m_state.clear();
    m_entries.clear();
    m_summary = Summary();
}

double Live::share(const std::string &fid, int64_t span_ns) const
{
    if (m_samples.empty())
        return 0;
    const int64_t from = m_samples.back().sample.t_ns - span_ns;
    int64_t total = 0, held = 0;
    for (auto it = m_samples.rbegin(); it != m_samples.rend() && it->sample.t_ns > from; ++it) {
        if (!counted(it->sample))
            continue;
        total += it->sample.interval_ns;
        if (has(it->ids, fid.c_str()))
            held += it->sample.interval_ns;
    }
    return total ? double(held) / double(total) : 0;
}

void Live::add(const Sample &sample, const Display &display)
{
    const int64_t now = sample.t_ns;
    while (!m_samples.empty() && m_samples.front().sample.t_ns <= now - kLiveWindowNs)
        m_samples.pop_front();
    // The cap of the window so far, for unsteady-cap.
    std::vector<const Sample *> used;
    int64_t total = 0;
    for (const Held &h : m_samples) {
        if (counted(h.sample)) {
            used.push_back(&h.sample);
            total += h.sample.interval_ns;
        }
    }
    if (counted(sample)) {
        used.push_back(&sample);
        total += sample.interval_ns;
    }
    m_samples.push_back({sample, sampleFindings(sample, capFrameMs(used, total))});

    std::vector<Sample> window;
    for (const Held &h : m_samples)
        window.push_back(h.sample);
    m_summary = analyze(window, display);
    Held &last = m_samples.back();
    if (atTarget(last.sample, m_summary.targetFps) && !last.sample.spikes)
        last.ids.erase(std::remove_if(last.ids.begin(), last.ids.end(),
                                      [](const char *i) { return kindOf(i) == Kind::Problem; }),
                       last.ids.end());

    for (const char *i : sampleIds()) {
        State &st = m_state[i];
        if (!st.on && share(i, kLiveOnNs) >= kLiveOnShare)
            st.on = true;
        else if (st.on && share(i, kLiveOffNs) < kLiveOffShare) {
            st.on = false;
            st.offNs = now;
        }
    }
    // Over the window only: on while the window's analysis has them.
    for (const char *i : {id::Stutter, id::HeadroomGpu, id::HeadroomVram, id::VrrCeiling}) {
        State &st = m_state[i];
        const bool there = m_summary.find(i) != nullptr;
        if (there != st.on) {
            st.on = there;
            if (!there)
                st.offNs = now;
        }
    }

    m_entries.clear();
    std::vector<Entry> dimmed;
    for (auto &[fid, st] : m_state) {
        if (const Finding *f = m_summary.find(fid))
            st.last = *f;
        else if (st.last.id.empty()) {
            st.last.id = fid;
            st.last.kind = kindOf(fid);
        }
        if (st.on) {
            m_entries.push_back({st.last, false, 0});
        } else if (st.offNs && now - st.offNs < kLiveDimNs) {
            dimmed.push_back({st.last, true, st.offNs});
        }
    }
    auto order = [](const Entry &a, const Entry &b) {
        if (a.finding.kind != b.finding.kind)
            return int(a.finding.kind) < int(b.finding.kind);
        if (a.finding.impact != b.finding.impact)
            return int(a.finding.impact) > int(b.finding.impact);
        return a.finding.timeShare > b.finding.timeShare;
    };
    std::stable_sort(m_entries.begin(), m_entries.end(), order);
    std::stable_sort(dimmed.begin(), dimmed.end(), order);
    m_entries.insert(m_entries.end(), dimmed.begin(), dimmed.end());
}

} // namespace optimize
