// SPDX-License-Identifier: MIT
#include "optimizetext.h"

#include <QFile>
#include <QtTest>

using namespace optimize;
using bottleneck::Verdict;

namespace {

constexpr int64_t kQuarter = 250'000'000LL;

std::vector<Sample> run(int n, Verdict v, double vram = 0.5)
{
    std::vector<Sample> out;
    for (int i = 0; i < n; ++i) {
        Sample s;
        s.t_ns = (i + 1) * kQuarter;
        s.interval_ns = kQuarter;
        s.result.verdict = v;
        s.frameMs = v == Verdict::Cap ? 1000.0 / 60 : 1000.0 / 45;
        s.jitter = 1.05;
        s.gpuShare = v == Verdict::Gpu ? 0.97 : 0.4;
        s.gpuUtilization = s.gpuShare;
        s.busiest = 40;
        s.vramShare = vram;
        s.vramUsed = uint64_t(vram * 12) << 30;
        s.vramTotal = uint64_t(12) << 30;
        s.frames = 12;
        out.push_back(s);
    }
    return out;
}

catalog::Catalog fromFile()
{
    QFile f(QStringLiteral(CATALOG_FILE));
    catalog::Catalog c;
    std::string error;
    if (f.open(QIODevice::ReadOnly))
        catalog::parse(f.readAll(), c, error);
    return c;
}

} // namespace

class TestOptimizeText : public QObject
{
    Q_OBJECT

private slots:
    void namesTheScales()
    {
        QCOMPARE(optimizetext::dots(1), QStringLiteral("●○○"));
        QCOMPARE(optimizetext::dots(3), QStringLiteral("●●●"));
        QCOMPARE(optimizetext::title(id::VramFull), QStringLiteral("VRAM full"));
        QCOMPARE(optimizetext::statusText(Status::Tight), QStringLiteral("Tight"));
    }

    void aGpuBoundRunWithFullVram()
    {
        const catalog::Catalog cat = fromFile();
        std::vector<Sample> v = run(240, Verdict::Gpu, 0.98);
        for (Sample &s : v)
            s.result.vramFull = true;
        optimizetext::Input in;
        in.catalog = &cat;
        in.summary = analyze(v, Display{60, 0});
        in.context.vendor = "nvidia";
        in.context.gpuName = "GA102 [GeForce RTX 3080 Ti]";
        in.context.height = 2160;
        in.context.findings = {id::GpuBound, id::VramFull};
        in.output = "DP-2, 3840×2160 at 60.00 Hz, VRR off";
        in.outputKnown = true;
        in.holdersKnown = true;
        in.vramHolders = {{"chrome", uint64_t(1288490189)}};
        QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("Not smooth")));
        QVERIFY(html.contains(QStringLiteral("graphics preset one step lower")));
        QVERIFY(html.contains(QStringLiteral(">High<")));
        QVERIFY(html.contains(QStringLiteral("VRAM full")));
        QVERIFY(html.contains(QStringLiteral("VRAM up to 11.0 of 12.0 GiB")));
        QVERIFY(html.contains(QStringLiteral("DLSS Quality")));
        QVERIFY(html.contains(QStringLiteral("chrome 1.2 GiB")));
        QVERIFY(html.contains(QStringLiteral("target 60 fps")));
        // VRAM full comes first: what takes load from VRAM alone leads
        // its options, and those that help the GPU as well stay with it.
        const int vram = html.indexOf(QStringLiteral("[vram-full]"));
        const int gpu = html.indexOf(QStringLiteral("[gpu-bound]"));
        QVERIFY(vram >= 0 && vram < gpu);
        QVERIFY(html.indexOf(QStringLiteral("Texture quality")) < html.indexOf(QStringLiteral("DLSS Quality")));
        QVERIFY(html.indexOf(QStringLiteral("DLSS Quality")) < gpu);
        QCOMPARE(html.count(QStringLiteral("DLSS Quality")), 1);
        QVERIFY(html.contains(QStringLiteral("also helps: GPU-bound")));
        // The GPU finding shows options of its own instead, GPU ones first.
        QVERIFY(html.indexOf(QStringLiteral("Volumetric"), gpu) > gpu);
        // At most four each, the rest behind a link.
        QVERIFY(html.contains(QStringLiteral("href=\"more:gpu-bound\"")));
        // Expanded, all; the upscaler still before lowering the resolution.
        in.expanded = {id::VramFull, id::GpuBound};
        html = optimizetext::html(in);
        QVERIFY(!html.contains(QStringLiteral("href=\"more:")));
        QVERIFY(html.indexOf(QStringLiteral("DLSS Quality")) < html.indexOf(QStringLiteral("Render resolution")));
    }

    void theGpuLimitIsALineOfTheGpuFinding()
    {
        const catalog::Catalog cat = fromFile();
        std::vector<Sample> v = run(240, Verdict::Gpu);
        for (size_t i = 0; i < 80; ++i)
            v[i].result.gpuPowerLimited = true;
        optimizetext::Input in;
        in.catalog = &cat;
        in.summary = analyze(v, Display{60, 0});
        in.expanded = {id::GpuBound};
        const QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("held at its power limit for 33 % of it")));
        QVERIFY(!html.contains(QStringLiteral("[gpu-power]")));
        // Its options come with the GPU finding's, once.
        QVERIFY(html.contains(QStringLiteral("The GPU runs at its power limit")));
        QCOMPARE(html.count(QStringLiteral("Frame cap at")), 1);
    }

    void aGpuAtItsLimitThatHoldsTheTarget()
    {
        // The test system's run: vsync at 60 Hz held, the GPU busy for
        // 89 % of the frame time and at its power limit for 30 % of it.
        const catalog::Catalog cat = fromFile();
        std::vector<Sample> v = run(240, Verdict::Cap);
        for (size_t i = 0; i < v.size(); ++i) {
            Sample &s = v[i];
            s.gpuShare = 0.89;
            s.gpuUtilization = 0.98;
            s.vramUsed = uint64_t(10.9 * double(1ULL << 30));
            s.vramShare = 10.9 / 12;
            if (i % 10 < 3) {
                s.result.verdict = Verdict::Gpu;
                s.result.gpuPowerLimited = true;
            }
        }
        optimizetext::Input in;
        in.catalog = &cat;
        in.summary = analyze(v, Display{60, 0});
        const QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("Smooth · GPU at its limit")));
        // Held at the refresh rate, which FIFO waits for: vsync, not a
        // frame cap.
        QVERIFY(html.contains(QStringLiteral("target 60 fps (the refresh rate)")));
        in.presentMode = 2;     // VK_PRESENT_MODE_FIFO_KHR
        QVERIFY(optimizetext::html(in).contains(QStringLiteral("target 60 fps (vsync at 60 Hz)")));
        QVERIFY(!html.contains(QStringLiteral("GPU-bound")));
        QVERIFY(html.contains(QStringLiteral("No headroom: GPU busy for 89 % of the frame time (98 % by its "
                                             "driver), at its power limit 30 % of the time, VRAM up to 10.9 of "
                                             "12.0 GiB.")));
    }

    void vrrAtItsCeilingSuggestsACapBelowIt()
    {
        // The test system's Cyberpunk 2077 run: 60 fps on a 60 Hz output
        // with VRR on and FIFO.
        const catalog::Catalog cat = fromFile();
        optimizetext::Input in;
        in.catalog = &cat;
        in.summary = analyze(run(240, Verdict::Cap), Display{60, 1, true});
        in.presentMode = 2;
        const QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("VRR at its ceiling")));
        QVERIFY(html.indexOf(QStringLiteral(">Notes<")) < html.indexOf(QStringLiteral("[vrr-ceiling]")));
        QVERIFY(html.contains(QStringLiteral("Frame cap at 57 fps, 3 below the refresh rate")));
        QVERIFY(!html.contains(QStringLiteral("few for fast games")));
        QVERIFY(html.contains(QStringLiteral("(untried)")));
    }

    void aClockSourceOtherThanTheTscIsANote()
    {
        optimizetext::Input in;
        in.summary = analyze(run(240, Verdict::Cap), Display{60, 0});
        in.x86 = true;
        in.clock.read = true;
        in.clock.current = "tsc";
        in.clock.available = {"tsc", "hpet"};
        QVERIFY(!optimizetext::html(in).contains(QStringLiteral("clock-source")));
        in.clock.current = "hpet";
        QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("Clock source hpet, not tsc")));
        QVERIFY(html.contains(QStringLiteral("clocksource=tsc")));
        in.clock.available = {"hpet", "acpi_pm"};
        html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("marked it unstable")));
        QVERIFY(html.indexOf(QStringLiteral(">Notes<")) < html.indexOf(QStringLiteral("[clock-source]")));
    }

    void aSmoothRunShowsTheRoomFirst()
    {
        const catalog::Catalog cat = fromFile();
        optimizetext::Input in;
        in.catalog = &cat;
        in.summary = analyze(run(300, Verdict::Cap, 0.4), Display{60, 0});
        const QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("Smooth")));
        QVERIFY(html.contains(QStringLiteral(">Headroom<")));
        QVERIFY(html.contains(QStringLiteral("Texture quality one step higher")));
        QVERIFY(html.contains(QStringLiteral("Output unknown")));
    }

    void aFrameCapWithItsValue()
    {
        const catalog::Catalog cat = fromFile();
        // Unclear at 45 fps with spikes on a 144 Hz display without VRR.
        std::vector<Sample> v = run(240, Verdict::Unclear);
        for (size_t i = 0; i < v.size(); i += 10)
            v[i].spikes = 2;
        optimizetext::Input in;
        in.catalog = &cat;
        in.summary = analyze(v, Display{144, 0});
        const QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("Stutter")));
        QVERIFY(html.contains(QStringLiteral("Frame cap at 36 fps")));
        // A cap below the refresh rate is the frame cap.
        optimizetext::Input capped;
        capped.summary = analyze(run(240, Verdict::Cap), Display{144, 0});
        capped.presentMode = 2;
        QVERIFY(optimizetext::html(capped).contains(QStringLiteral("target 60 fps (the frame cap)")));
        QVERIFY(html.contains(QStringLiteral("few for fast games")));
    }

    void liveDimsWhatWent()
    {
        Live live;
        std::vector<Sample> v = run(80, Verdict::Gpu);
        std::vector<Sample> quiet = run(200, Verdict::Cap);
        for (Sample &s : quiet)
            s.t_ns += 80 * kQuarter;
        for (const Sample &s : v)
            live.add(s, Display{60, 0});
        for (const Sample &s : quiet)
            live.add(s, Display{60, 0});
        const catalog::Catalog cat = fromFile();
        optimizetext::Input in;
        in.live = true;
        in.catalog = &cat;
        in.summary = live.summary();
        in.entries = live.entries();
        in.now_ns = quiet.back().t_ns;
        const QString html = optimizetext::html(in);
        QVERIFY(html.contains(QStringLiteral("GPU-bound")));
        QVERIFY(html.contains(QStringLiteral("s ago")));
    }
};

QTEST_GUILESS_MAIN(TestOptimizeText)
#include "test_optimizetext.moc"
