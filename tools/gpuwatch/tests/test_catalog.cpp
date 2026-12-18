// SPDX-License-Identifier: MIT
#include "catalog.h"
#include "optimize.h"

#include <QtTest>

using namespace catalog;

namespace {

Catalog fromFile()
{
    QFile f(QStringLiteral(CATALOG_FILE));
    Catalog c;
    std::string error;
    if (!f.open(QIODevice::ReadOnly) || !parse(f.readAll(), c, error))
        qWarning("%s", error.c_str());
    return c;
}

Catalog fromJson(const char *json)
{
    Catalog c;
    std::string error;
    if (!parse(QByteArray(json), c, error))
        qWarning("%s", error.c_str());
    return c;
}

std::vector<std::string> ids(const std::vector<const Option *> &v)
{
    std::vector<std::string> out;
    for (const Option *o : v)
        out.push_back(o->id);
    return out;
}

bool has(const std::vector<const Option *> &v, const std::string &id)
{
    const auto i = ids(v);
    return std::find(i.begin(), i.end(), id) != i.end();
}

Context rtx4k()
{
    Context c;
    c.vendor = "nvidia";
    c.gpuName = "NVIDIA GeForce RTX 3080 Ti";
    c.width = 3840;
    c.height = 2160;
    c.lowFps = 48;
    c.medianFps = 55;
    c.findings = {"gpu-bound"};
    return c;
}

} // namespace

class TestCatalog : public QObject
{
    Q_OBJECT

private slots:
    void theBuiltInFileIsValid()
    {
        const Catalog c = fromFile();
        QVERIFY(c.options.size() > 20);
        QCOMPARE(c.format, kFormat);
        // Every finding an option names exists (gpu-power and gpu-thermal
        // as parts of gpu-bound).
        const std::set<std::string> known = {
            optimize::id::VramFull,    optimize::id::VramTight,    optimize::id::GpuBound,
            optimize::id::GpuPower,    optimize::id::GpuThermal,   optimize::id::CpuThread,
            optimize::id::CpuAll,      optimize::id::CpuOther,     optimize::id::CpuThrottled,
            optimize::id::RamStalls,   optimize::id::IoStalls,     optimize::id::Stutter,
            optimize::id::HeadroomGpu, optimize::id::HeadroomVram, optimize::id::UnsteadyCap,
            optimize::id::VrrCeiling};
        std::set<std::string> seen;
        for (const Option &o : c.options) {
            QVERIFY2(seen.insert(o.id).second, o.id.c_str());
            for (const std::string &f : o.findings)
                QVERIFY2(known.count(f), (o.id + ": " + f).c_str());
            for (const std::string &a : o.affects)
                QVERIFY2(a == "GPU" || a == "VRAM" || a == "CPU", o.id.c_str());
        }
    }

    void refusesAnotherFormat()
    {
        Catalog c;
        std::string error;
        QVERIFY(!parse(QByteArray(R"({"format": 2, "options": []})"), c, error));
        QVERIFY(!error.empty());
        QVERIFY(!parse(QByteArray("{"), c, error));
        QVERIFY(!parse(QByteArray(R"({"format": 1, "options": [{"id": "x"}]})"), c, error));
    }

    void anOverlayReplacesAndAdds()
    {
        const Catalog base = fromFile();
        const Catalog game = fromJson(R"({"format": 1, "name": "Some Game", "options": [
            {"id": "shadows", "text": "Shadows: Medium is enough here", "affects": ["GPU"], "gain": 3, "visual": 1,
             "verified": true, "source": "wiki", "findings": ["gpu-bound"]},
            {"id": "some-game-crowds", "text": "Pedestrians: low", "affects": ["CPU"], "gain": 3, "visual": 1,
             "findings": ["cpu-thread"]}]})");
        const Catalog c = overlay(base, game);
        QCOMPARE(c.options.size(), base.options.size() + 1);
        QCOMPARE(c.find("shadows")->text, std::string("Shadows: Medium is enough here"));
        QCOMPARE(c.find("shadows")->source, std::string("wiki"));
        QVERIFY(c.find("some-game-crowds"));
        QCOMPARE(c.name, std::string("gpuwatch default + Some Game"));
        // In the place of the one it replaced.
        QCOMPARE(c.options[size_t(c.find("shadows") - c.options.data())].id, std::string("shadows"));
    }

    void sortsByGainAgainstVisualCost()
    {
        const Catalog c = fromJson(R"({"format": 1, "options": [
            {"id": "a", "text": "a", "affects": ["GPU"], "gain": 3, "visual": 3, "verified": true, "findings": ["gpu-bound"]},
            {"id": "b", "text": "b", "affects": ["GPU"], "gain": 2, "visual": 1, "verified": true, "findings": ["gpu-bound"]},
            {"id": "c", "text": "c", "affects": ["GPU"], "gain": 3, "visual": 1, "verified": true, "findings": ["gpu-bound"]},
            {"id": "d", "text": "d", "affects": ["GPU"], "gain": 3, "visual": 1, "verified": false, "findings": ["gpu-bound"]},
            {"id": "e", "text": "e", "note": true, "findings": ["gpu-bound"]},
            {"id": "f", "text": "f", "affects": ["CPU"], "gain": 3, "visual": 1, "verified": true, "findings": ["cpu-thread"]}]})");
        const auto v = forFinding(c, "gpu-bound", Context());
        QCOMPARE(ids(v), (std::vector<std::string>{"c", "b", "a", "d", "e"}));
    }

    void sortsByTheFindingsResourceFirst()
    {
        const Catalog c = fromJson(R"({"format": 1, "options": [
            {"id": "both", "text": "both", "affects": ["GPU", "VRAM"], "gain": 3, "visual": 1, "verified": true,
             "findings": ["gpu-bound", "vram-full"]},
            {"id": "gpu", "text": "gpu", "affects": ["GPU"], "gain": 2, "visual": 1, "verified": true,
             "findings": ["gpu-bound", "vram-full"]},
            {"id": "vram", "text": "vram", "affects": ["VRAM"], "gain": 2, "visual": 2, "verified": true,
             "findings": ["gpu-bound", "vram-full"]}]})");
        // Alone on the resource first, though of less value; then shared;
        // then what takes load elsewhere.
        QCOMPARE(ids(forFinding(c, "vram-full", Context())), (std::vector<std::string>{"vram", "both", "gpu"}));
        QCOMPARE(ids(forFinding(c, "gpu-bound", Context())), (std::vector<std::string>{"gpu", "both", "vram"}));
        // Without a resource by value alone.
        QCOMPARE(resourceOf("stutter"), std::string());
    }

    void upscalerByVendor()
    {
        const Catalog c = fromFile();
        Context ctx = rtx4k();
        auto v = forFinding(c, "gpu-bound", ctx);
        QVERIFY(has(v, "upscaler-dlss"));
        QVERIFY(!has(v, "upscaler-fsr"));
        QVERIFY(!has(v, "upscaler-fsr-xess-nvidia"));
        // The upscaler before lowering the render resolution.
        const auto i = ids(v);
        QVERIFY(std::find(i.begin(), i.end(), "upscaler-dlss") < std::find(i.begin(), i.end(), "render-scale"));
        ctx.gpuName = "NVIDIA GeForce GTX 1080";
        v = forFinding(c, "gpu-bound", ctx);
        QVERIFY(!has(v, "upscaler-dlss"));
        QVERIFY(has(v, "upscaler-fsr-xess-nvidia"));
        ctx.vendor = "amd";
        ctx.gpuName = "AMD Radeon RX 7900 XTX";
        QVERIFY(has(forFinding(c, "gpu-bound", ctx), "upscaler-fsr"));
        ctx.vendor = "intel";
        ctx.gpuName = "Intel Arc A770";
        v = forFinding(c, "gpu-bound", ctx);
        QVERIFY(has(v, "upscaler-xess"));
        QVERIFY(!has(v, "upscaler-fsr-intel"));
        // Below 1440p an upscaler is hardly worth it.
        ctx = rtx4k();
        ctx.width = 1920;
        ctx.height = 1080;
        QVERIFY(!has(forFinding(c, "gpu-bound", ctx), "upscaler-dlss"));
    }

    void frameGenerationOnlyUnderStrictConditions()
    {
        const Catalog c = fromFile();
        Context ctx = rtx4k();
        QVERIFY(!has(forFinding(c, "gpu-bound", ctx), "frame-generation-on"));   // 48 fps low
        ctx.lowFps = 62;
        auto v = forFinding(c, "gpu-bound", ctx);
        QVERIFY(has(v, "frame-generation-on"));
        QVERIFY(!c.find("frame-generation-on")->verified);
        // Unverified after the verified ones.
        std::vector<const Option *> settings;
        std::copy_if(v.begin(), v.end(), std::back_inserter(settings), [](const Option *o) { return !o->note; });
        QCOMPARE(settings.back()->id, std::string("frame-generation-on"));
        ctx.findings.insert("vram-tight");
        QVERIFY(!has(forFinding(c, "gpu-bound", ctx), "frame-generation-on"));
        // Advised against while the VRAM is full.
        QVERIFY(has(forFinding(c, "vram-full", ctx), "frame-generation-off"));
    }

    void raisesWhatOnlyTakesWhereThereIsRoom()
    {
        const Catalog c = fromFile();
        // VRAM has room, the GPU is busy: textures up, nothing for the GPU.
        auto v = toRaise(c, {"VRAM"}, rtx4k());
        QCOMPARE(ids(v), std::vector<std::string>{"textures"});
        // The GPU too: anisotropic filtering first, it shows the most for
        // the least.
        v = toRaise(c, {"VRAM", "GPU"}, rtx4k());
        QVERIFY(v.size() > 5);
        QCOMPARE(v.front()->id, std::string("anisotropic"));
        QVERIFY(!has(v, "view-distance"));
        // Nothing to lower anisotropic filtering.
        QVERIFY(c.find("anisotropic")->text.empty());
        for (const auto &f : {"gpu-bound", "vram-full"})
            QVERIFY(!has(forFinding(c, f, rtx4k()), "anisotropic"));
    }

    void reflexTwoOnlyAsANote()
    {
        const Catalog c = fromFile();
        Context ctx = rtx4k();
        QVERIFY(!has(notes(c, ctx), "reflex-2"));
        ctx.medianFps = 90;
        QVERIFY(has(notes(c, ctx), "reflex-2"));
        ctx.capActive = true;
        QVERIFY(!has(notes(c, ctx), "reflex-2"));
        for (const Option &o : c.options)
            QVERIFY(std::find(o.findings.begin(), o.findings.end(), "gpu-bound") == o.findings.end()
                    || o.id != "reflex-2");
    }

    void capsAtDivisorsWithoutVrr()
    {
        // 144 Hz, holds 80 nearly always: 72.
        Cap cap = frameCap(80, 144, 0);
        QCOMPARE(cap.fps, 72.0);
        QVERIFY(cap.divisor);
        QVERIFY(!cap.belowFloor);
        // 120 Hz, holds 55: 40, below the floor of 60.
        cap = frameCap(55, 120, 0);
        QCOMPARE(cap.fps, 40.0);
        QVERIFY(cap.belowFloor);
        // 60 Hz, 45 nearly always: 30, never 45 without VRR.
        QCOMPARE(frameCap(45, 60, 0).fps, 30.0);
        // 59.94 Hz halves to 29.97: still allowed.
        QVERIFY(std::abs(frameCap(40, 59.94, 0).fps - 29.97) < 1e-9);
        // Below 30: none.
        QVERIFY(std::isnan(frameCap(25, 60, 0).fps));
        // Holds the refresh rate: vsync is the cap.
        QVERIFY(std::isnan(frameCap(59.5, 60, 0).fps));
        // Unknown refresh rate: as for 60 Hz.
        QCOMPARE(frameCap(50, NAN, -1).fps, 30.0);
    }

    void capsFreelyWithVrr()
    {
        // 165 Hz with VRR, holds 97: 95.
        QCOMPARE(frameCap(97, 165, 1).fps, 95.0);
        // Close below the refresh rate: a multiple of 5; holding it: none.
        QCOMPARE(frameCap(136, 144, 1).fps, 135.0);
        QVERIFY(std::isnan(frameCap(150, 144, 1).fps));
        // 47: 45, allowed with VRR, below the floor.
        const Cap cap = frameCap(47, 144, 1);
        QCOMPARE(cap.fps, 45.0);
        QVERIFY(cap.belowFloor);
        QVERIFY(!cap.divisor);
    }

    void aCapBelowTheVrrCeiling()
    {
        QCOMPARE(ceilingCap(60).fps, 57.0);
        QCOMPARE(ceilingCap(59.997).fps, 57.0);
        QCOMPARE(ceilingCap(164.97).fps, 162.0);
        QVERIFY(!ceilingCap(60).belowFloor);
        QVERIFY(std::isnan(ceilingCap(NAN).fps));
    }

    void aCapThatDoesNotHoldGoesOneStepLower()
    {
        QCOMPARE(frameCap(NAN, 144, 0, 72).fps, 48.0);
        QCOMPARE(frameCap(NAN, 165, 1, 60).fps, 55.0);
        QVERIFY(std::isnan(frameCap(NAN, 60, 0, 30).fps));
    }
};

QTEST_GUILESS_MAIN(TestCatalog)
#include "test_catalog.moc"
