// SPDX-License-Identifier: MIT
#include "optimize.h"

#include <QtTest>

using namespace optimize;
using bottleneck::Verdict;

namespace {

constexpr int64_t kQuarter = 250'000'000LL;     // gpuwatch's default sample interval
// Below the 60 fps target: a problem's time counts only there.
constexpr double kSlow = 1000.0 / 45;

// A sample at 4 Hz: the n-th of a run, with a verdict and 60 fps.
Sample at(int n, Verdict v)
{
    Sample s;
    s.t_ns = (n + 1) * kQuarter;
    s.interval_ns = kQuarter;
    s.result.verdict = v;
    s.frameMs = 1000.0 / 60;
    s.jitter = 1.05;
    s.gpuShare = 0.5;
    s.gpuUtilization = 0.5;
    s.busiest = 50;
    s.vramShare = 0.5;
    s.frames = 15;
    return s;
}

// n samples from first on, each set up by f.
template<typename F>
void append(std::vector<Sample> &v, int n, F f)
{
    const int first = int(v.size());
    for (int i = 0; i < n; ++i) {
        Sample s = at(first + i, Verdict::Cap);
        f(s);
        v.push_back(s);
    }
}

Display display60(int vrr = 0)
{
    Display d;
    d.refreshHz = 60;
    d.vrr = vrr;
    return d;
}

} // namespace

class TestOptimize : public QObject
{
    Q_OBJECT

private slots:
    void sortsImpactByTimeOrSpikes()
    {
        QVERIFY(impactOf(0.40, NAN) == Impact::High);
        QVERIFY(impactOf(0.39, NAN) == Impact::Medium);
        QVERIFY(impactOf(0.15, NAN) == Impact::Medium);
        QVERIFY(impactOf(0.05, NAN) == Impact::Low);
        QVERIFY(impactOf(0.04, NAN) == Impact::None);
        // Seldom, but most of the stutter: high.
        QVERIFY(impactOf(0.10, 0.70) == Impact::High);
        QVERIFY(impactOf(0.01, 0.25) == Impact::Medium);
        QVERIFY(impactOf(0.01, 0.10) == Impact::Low);
    }

    void noFramesNoFindings()
    {
        std::vector<Sample> v;
        append(v, 40, [](Sample &s) { s.result.verdict = Verdict::None; });
        const Summary sum = analyze(v, display60());
        QVERIFY(sum.status == Status::NoFrames);
        QCOMPARE(sum.ns, int64_t(0));
        QVERIFY(sum.findings.empty());
    }

    void aGameAtItsRefreshRateIsSmooth()
    {
        std::vector<Sample> v;
        append(v, 40, [](Sample &) {});
        const Summary sum = analyze(v, display60());
        QVERIFY(sum.status == Status::Smooth);
        QVERIFY(sum.targetHeld);
        QCOMPARE(sum.targetFps, 60.0);
        // Capped at the refresh rate: vsync, the refresh rate is the target.
        QVERIFY(!sum.targetIsCap);
        QCOMPARE(sum.frames, int64_t(600));
    }

    void gapsDoNotCount()
    {
        // 30 s GPU-bound, 30 s in a loading screen: GPU-bound all the time
        // with frames.
        std::vector<Sample> v;
        append(v, 120, [](Sample &s) { s.result.verdict = Verdict::Gpu; s.frameMs = kSlow; });
        append(v, 120, [](Sample &s) { s.result.verdict = Verdict::None; });
        const Summary sum = analyze(v, display60());
        QCOMPARE(sum.ns, 120 * kQuarter);
        const Finding *f = sum.find(id::GpuBound);
        QVERIFY(f);
        QCOMPARE(f->timeShare, 1.0);
        QVERIFY(f->impact == Impact::High);
        QVERIFY(sum.status == Status::NotSmooth);
    }

    void vramFullWithItsFigures()
    {
        std::vector<Sample> v;
        append(v, 60, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.frameMs = kSlow;
            s.result.vramFull = true;
            s.vramShare = 0.98;
            s.vramUsed = 11'800'000'000ULL;
            s.vramTotal = 12'000'000'000ULL;
            s.vramRefused = 50;     // 200 a second
        });
        append(v, 40, [](Sample &) {});
        const Summary sum = analyze(v, display60());
        const Finding *f = sum.find(id::VramFull);
        QVERIFY(f);
        QCOMPARE(f->timeShare, 0.6);
        QVERIFY(f->impact == Impact::High);
        QCOMPARE(f->figures.vramPeak, 0.98);
        QCOMPARE(f->figures.vramPeakBytes, 11'800'000'000ULL);
        QCOMPARE(f->figures.refusedPerSecond, 200.0);
        // Not also tight: full is the stronger of the two.
        QVERIFY(!sum.find(id::VramTight));
    }

    void tightVramIsANote()
    {
        std::vector<Sample> v;
        append(v, 40, [](Sample &s) { s.vramShare = 0.93; });
        const Summary sum = analyze(v, display60());
        const Finding *f = sum.find(id::VramTight);
        QVERIFY(f);
        QVERIFY(f->kind == Kind::Note);
        // A note does not spoil the run.
        QVERIFY(sum.status == Status::Smooth);
    }

    void groupsByImpactThenKind()
    {
        // 50 % GPU-bound, 20 % one thread, 6 % all cores, 2 % I/O.
        std::vector<Sample> v;
        append(v, 50, [](Sample &s) { s.result.verdict = Verdict::Gpu; s.frameMs = kSlow; });
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Cpu;
            s.frameMs = kSlow;
            s.result.thread = "dxvk-cs";
        });
        append(v, 6, [](Sample &s) { s.result.verdict = Verdict::CpuAll; s.frameMs = kSlow; });
        append(v, 2, [](Sample &s) { s.result.verdict = Verdict::Io; s.frameMs = kSlow; });
        append(v, 22, [](Sample &) {});
        const Summary sum = analyze(v, display60());
        QCOMPARE(int(sum.findings.size()), 3);
        QCOMPARE(sum.findings[0].id, std::string(id::GpuBound));
        QVERIFY(sum.findings[0].impact == Impact::High);
        QCOMPARE(sum.findings[1].id, std::string(id::CpuThread));
        QVERIFY(sum.findings[1].impact == Impact::Medium);
        QCOMPARE(sum.findings[1].figures.thread, std::string("dxvk-cs"));
        QCOMPARE(sum.findings[1].figures.threadShare, 1.0);
        QCOMPARE(sum.findings[2].id, std::string(id::CpuAll));
        QVERIFY(sum.findings[2].impact == Impact::Low);
        // Below 5 %: left out, counted.
        QCOMPARE(sum.hidden, 1);
    }

    void aThreadThatChangesIsSpread()
    {
        std::vector<Sample> v;
        for (const char *t : {"render", "logic", "render", "logic", "dxvk-cs"})
            append(v, 10, [&](Sample &s) {
                s.result.verdict = Verdict::Cpu;
                s.result.thread = t;
                s.frameMs = kSlow;
            });
        const Finding *f = analyze(v, display60()).find(id::CpuThread);
        QVERIFY(f);
        QVERIFY(f->figures.threadShare < kThreadConcentrated);
    }

    void stallsOfMemoryOrOfTheDisk()
    {
        std::vector<Sample> v;
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Io;
            s.frameMs = kSlow;
            s.memoryStall = 0.3;
            s.ioStall = 0.2;
        });
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Io;
            s.frameMs = kSlow;
            s.memoryStall = 0.01;
            s.ioStall = 0.2;
        });
        const Summary sum = analyze(v, display60());
        QVERIFY(sum.find(id::RamStalls));
        QVERIFY(sum.find(id::IoStalls));
        QCOMPARE(sum.find(id::RamStalls)->figures.stallMedian, 0.3);
    }

    void swapInsTellTheMemoryFromTheDisk()
    {
        // The rate decides over the stall shares where it is known.
        std::vector<Sample> v;
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Io;
            s.frameMs = kSlow;
            s.memoryStall = 0.01;
            s.ioStall = 0.3;
            s.swapIns = 5000;
        });
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Io;
            s.frameMs = kSlow;
            s.memoryStall = 0.3;
            s.ioStall = 0.1;
            s.swapIns = 10;
        });
        const Summary sum = analyze(v, display60());
        QVERIFY(sum.find(id::RamStalls));
        QCOMPARE(sum.find(id::RamStalls)->ns, 20 * kQuarter);
        QCOMPARE(sum.find(id::RamStalls)->figures.swapInsMedian, 5000.0);
        QCOMPARE(sum.find(id::IoStalls)->ns, 20 * kQuarter);
    }

    void notesOfTheHardware()
    {
        std::vector<Sample> v;
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.frameMs = kSlow;
            s.result.gpuPowerLimited = true;
        });
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Cpu;
            s.frameMs = kSlow;
            s.result.throttled = true;
        });
        append(v, 20, [](Sample &s) { s.result.verdict = Verdict::Contention; });
        const Summary sum = analyze(v, display60());
        for (const char *i : {id::CpuThrottled, id::CpuOther}) {
            const Finding *f = sum.find(i);
            QVERIFY2(f, i);
            QVERIFY(f->kind == Kind::Note);
        }
        // Notes come after the problems.
        QVERIFY(sum.findings.front().kind == Kind::Problem);
        QVERIFY(sum.findings.back().kind == Kind::Note);
    }

    void theGpuLimitsArePartOfTheGpuFinding()
    {
        // GPU-bound 40 % of the time, at its power limit for half of it:
        // one finding, not a note with the same figures beside it.
        std::vector<Sample> v;
        append(v, 20, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.frameMs = kSlow;
            s.result.gpuPowerLimited = true;
        });
        append(v, 20, [](Sample &s) { s.result.verdict = Verdict::Gpu; s.frameMs = kSlow; });
        append(v, 60, [](Sample &) {});
        const Summary sum = analyze(v, display60());
        QVERIFY(!sum.find(id::GpuPower));
        QVERIFY(!sum.find(id::GpuThermal));
        const Finding *f = sum.find(id::GpuBound);
        QVERIFY(f);
        QCOMPARE(f->figures.powerShare, 0.5);
        QCOMPARE(f->figures.thermalShare, 0.0);
        QCOMPARE(sum.hidden, 0);
    }

    void spikesMakeAFindingHigh()
    {
        // VRAM full in 10 % of the time, but 8 of the 10 spikes fall into it.
        std::vector<Sample> v;
        append(v, 10, [](Sample &s) {
            s.result.vramFull = true;
            s.frameMs = kSlow;
            s.result.verdict = Verdict::Unclear;
        });
        v[2].spikes = 4;
        v[5].spikes = 4;
        append(v, 90, [](Sample &) {});
        v[50].spikes = 2;
        const Summary sum = analyze(v, display60());
        const Finding *f = sum.find(id::VramFull);
        QVERIFY(f);
        QCOMPARE(f->timeShare, 0.1);
        QCOMPARE(f->spikeShare, 0.8);
        QVERIFY(f->impact == Impact::High);
    }

    void eachSpikeCountsForOneFinding()
    {
        // GPU-bound 30 % of the time, with VRAM nearly full in 2 % of it,
        // and all spikes in those 2 %: they are not also the GPU's.
        std::vector<Sample> v;
        append(v, 2, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.vramShare = 0.93;
            s.frameMs = 1000.0 / 45;
            s.spikes = 3;
        });
        append(v, 28, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.frameMs = 1000.0 / 45;
        });
        append(v, 70, [](Sample &) {});
        const Summary sum = analyze(v, display60());
        double total = 0;
        for (const Finding &f : sum.findings)
            if (f.id != id::Stutter && !std::isnan(f.spikeShare))
                total += f.spikeShare;
        QVERIFY(total <= 1.0);
        const Finding *tight = sum.find(id::VramTight);
        QVERIFY(tight);
        QCOMPARE(tight->spikeShare, 1.0);
        const Finding *gpu = sum.find(id::GpuBound);
        QVERIFY(gpu);
        QCOMPARE(gpu->spikeShare, 0.0);
    }

    void fewSpikesSayNothing()
    {
        std::vector<Sample> v;
        append(v, 100, [](Sample &) {});
        v[3].result.vramFull = true;
        v[3].spikes = 3;
        const Summary sum = analyze(v, display60());
        QVERIFY(!sum.find(id::VramFull));
        QVERIFY(!sum.find(id::Stutter));
    }

    void stutterByItsRateWithItsCauses()
    {
        // 1 min with 12 spikes: 6 while the memory stalled, 6 without cause.
        std::vector<Sample> v;
        append(v, 240, [](Sample &) {});
        for (int i = 0; i < 6; ++i) {
            v[size_t(i * 30)].result.verdict = Verdict::Io;
            v[size_t(i * 30)].memoryStall = 0.4;
            v[size_t(i * 30)].spikes = 1;
            v[size_t(i * 30 + 15)].spikes = 1;
        }
        const Summary sum = analyze(v, display60());
        const Finding *f = sum.find(id::Stutter);
        QVERIFY(f);
        QCOMPARE(f->figures.spikesPerMinute, 12.0);
        QVERIFY(f->impact == Impact::High);
        QCOMPARE(int(f->figures.causes.size()), 2);
        QCOMPARE(f->figures.causes[0].second, 6);
        QCOMPARE(f->figures.causes[1].second, 6);
    }

    void anActiveCapIsTheTarget()
    {
        // Capped at 50 fps on a 60 Hz display.
        std::vector<Sample> v;
        append(v, 40, [](Sample &s) { s.frameMs = 20; });
        const Summary sum = analyze(v, display60());
        QCOMPARE(sum.capFps, 50.0);
        QCOMPARE(sum.targetFps, 50.0);
        QVERIFY(sum.targetIsCap);
        QVERIFY(sum.targetHeld);
    }

    void aLimitThatHoldsTheTargetIsNoProblem()
    {
        // GPU-bound 30 % of the time, at its power limit, but at 60 fps
        // like the rest: smooth, the GPU at its limit.
        std::vector<Sample> v;
        append(v, 30, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.result.gpuPowerLimited = true;
            s.gpuShare = 0.89;
        });
        append(v, 70, [](Sample &s) { s.gpuShare = 0.89; });
        Summary sum = analyze(v, display60());
        QVERIFY(sum.status == Status::Smooth);
        QVERIFY(!sum.find(id::GpuBound));
        QCOMPARE(sum.hidden, 1);
        QCOMPARE(sum.overall.gpuShareMedian, 0.89);
        QCOMPARE(sum.overall.powerShare, 0.3);
        // Half of it at 45 fps: that half counts.
        for (int i = 0; i < 15; ++i)
            v[size_t(i)].frameMs = kSlow;
        sum = analyze(v, display60());
        const Finding *f = sum.find(id::GpuBound);
        QVERIFY(f);
        QCOMPARE(f->timeShare, 0.15);
        QCOMPARE(f->ns, 30 * kQuarter);
        QVERIFY(f->impact == Impact::Medium);
        // Within 5 % of the target's frame interval is at it.
        QVERIFY(atTarget(v[20], 60));
        Sample s = v[20];
        s.frameMs = 1000.0 / 60 * 1.06;
        QVERIFY(!atTarget(s, 60));
        QVERIFY(!atTarget(s, NAN));
    }

    void aLimitAtTheTargetKeepsItsSpikes()
    {
        // At 60 fps, but the spikes come while the GPU limits: they count.
        std::vector<Sample> v;
        append(v, 10, [](Sample &s) {
            s.result.verdict = Verdict::Gpu;
            s.spikes = 1;
        });
        append(v, 90, [](Sample &) {});
        const Summary sum = analyze(v, display60());
        const Finding *f = sum.find(id::GpuBound);
        QVERIFY(f);
        QCOMPARE(f->timeShare, 0.0);
        QCOMPARE(f->spikeShare, 1.0);
    }

    void vrrAtItsCeilingWithFifo()
    {
        // 60 fps on a 60 Hz output with VRR on and FIFO.
        std::vector<Sample> v;
        append(v, 60, [](Sample &) {});
        append(v, 40, [](Sample &s) { s.frameMs = 1000.0 / 50; });
        Display d = display60(1);
        d.fifo = true;
        Summary sum = analyze(v, d);
        const Finding *f = sum.find(id::VrrCeiling);
        QVERIFY(f);
        QVERIFY(f->kind == Kind::Note);
        QCOMPARE(f->timeShare, 0.6);
        QVERIFY(sum.status == Status::Smooth || sum.status == Status::Tight);
        // Not without VRR, not without FIFO, not below the ceiling.
        QVERIFY(!analyze(v, Display{60, 0, true}).find(id::VrrCeiling));
        QVERIFY(!analyze(v, Display{60, 1, false}).find(id::VrrCeiling));
        std::vector<Sample> slower;
        append(slower, 100, [](Sample &s) { s.frameMs = 1000.0 / 58.5; });
        QVERIFY(!analyze(slower, d).find(id::VrrCeiling));
        // Within 1 fps of it counts.
        std::vector<Sample> near;
        append(near, 100, [](Sample &s) { s.frameMs = 1000.0 / 59.2; });
        QVERIFY(analyze(near, d).find(id::VrrCeiling));
    }

    void missingTheTargetIsTight()
    {
        // Unclear at 45 fps on 60 Hz: no finding, but not smooth either.
        std::vector<Sample> v;
        append(v, 40, [](Sample &s) {
            s.result.verdict = Verdict::Unclear;
            s.frameMs = 1000.0 / 45;
        });
        const Summary sum = analyze(v, display60());
        QVERIFY(!sum.targetHeld);
        QVERIFY(sum.status == Status::Tight);
        // Without a refresh rate there is no target to miss.
        QVERIFY(analyze(v, Display()).status == Status::Smooth);
    }

    void aLimiterThatDoesNotHold()
    {
        // Capped at 50 fps half the time, the other half unsteady around it.
        std::vector<Sample> v;
        append(v, 40, [](Sample &s) { s.frameMs = 20; });
        append(v, 40, [](Sample &s) {
            s.result.verdict = Verdict::Unclear;
            s.frameMs = 20.5;
            s.jitter = 1.6;
        });
        // Unsteady far from the cap: not the limiter's.
        append(v, 10, [](Sample &s) {
            s.result.verdict = Verdict::Unclear;
            s.frameMs = 30;
            s.jitter = 1.6;
        });
        const Summary sum = analyze(v, display60());
        const Finding *f = sum.find(id::UnsteadyCap);
        QVERIFY(f);
        QCOMPARE(f->ns, 40 * kQuarter);
        QCOMPARE(f->figures.capFps, 50.0);
    }

    void headroomAfterAMinuteOnly()
    {
        // Capped at 60 with the GPU half busy and VRAM at most 60 %.
        std::vector<Sample> v;
        append(v, 200, [](Sample &s) { s.vramShare = 0.6; });
        Summary sum = analyze(v, display60());
        QVERIFY(!sum.find(id::HeadroomGpu));
        QVERIFY(!sum.find(id::HeadroomVram));
        append(v, 40, [](Sample &s) { s.vramShare = 0.6; });
        sum = analyze(v, display60());
        QVERIFY(sum.find(id::HeadroomGpu));
        QVERIFY(sum.find(id::HeadroomVram));
        QCOMPARE(sum.find(id::HeadroomVram)->figures.vramPeak, 0.6);
        QVERIFY(sum.find(id::HeadroomGpu)->kind == Kind::Headroom);
    }

    void noHeadroomWhereItWasNeeded()
    {
        std::vector<Sample> v;
        append(v, 240, [](Sample &s) { s.vramShare = 0.6; });
        v[100].vramShare = 0.85;
        // 10 % GPU-bound: the GPU had no room then.
        for (int i = 0; i < 24; ++i)
            v[size_t(i)].result.verdict = Verdict::Gpu;
        const Summary sum = analyze(v, display60());
        QVERIFY(!sum.find(id::HeadroomVram));
        QVERIFY(!sum.find(id::HeadroomGpu));
    }

    void liveTurnsOnAfterTenSeconds()
    {
        Live live;
        std::vector<Sample> v;
        append(v, 40, [](Sample &) {});
        // 4 s GPU-bound: not yet.
        append(v, 16, [](Sample &s) { s.result.verdict = Verdict::Gpu; s.frameMs = kSlow; });
        for (const Sample &s : v)
            live.add(s, display60());
        QVERIFY(live.entries().empty());
        // 6 s more: half of the last 10 s.
        append(v, 4, [](Sample &s) { s.result.verdict = Verdict::Gpu; s.frameMs = kSlow; });
        for (size_t i = 56; i < v.size(); ++i)
            live.add(v[i], display60());
        QCOMPARE(int(live.entries().size()), 1);
        QCOMPARE(live.entries().front().finding.id, std::string(id::GpuBound));
        QVERIFY(!live.entries().front().dimmed);
    }

    void liveTurnsOffLateAndStaysDimmed()
    {
        Live live;
        std::vector<Sample> v;
        append(v, 80, [](Sample &s) { s.result.verdict = Verdict::Gpu; s.frameMs = kSlow; });
        // 20 s without: still above 20 % of the last 30 s.
        append(v, 80, [](Sample &) {});
        for (const Sample &s : v)
            live.add(s, display60());
        QCOMPARE(int(live.entries().size()), 1);
        QVERIFY(!live.entries().front().dimmed);
        // 30 s without: off, dimmed.
        append(v, 40, [](Sample &) {});
        for (size_t i = 160; i < v.size(); ++i)
            live.add(v[i], display60());
        QCOMPARE(int(live.entries().size()), 1);
        QVERIFY(live.entries().front().dimmed);
        const int64_t off = live.entries().front().offNs;
        // Gone 60 s after it turned off.
        append(v, 240, [](Sample &) {});
        for (size_t i = 200; i < v.size(); ++i) {
            live.add(v[i], display60());
            if (v[i].t_ns - off < kLiveDimNs)
                continue;
            // The quiet minute may show headroom by now, not the GPU.
            for (const Live::Entry &e : live.entries())
                QVERIFY(e.finding.id != id::GpuBound);
        }
    }
};

QTEST_GUILESS_MAIN(TestOptimize)
#include "test_optimize.moc"
