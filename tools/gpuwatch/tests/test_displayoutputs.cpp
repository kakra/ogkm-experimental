// SPDX-License-Identifier: MIT
#include "displayoutputs.h"

#include <QtTest>

using namespace display;

namespace {

// 2560×1440 at 165 Hz (CVT reduced blanking v2) and 3840×2160 at 60 Hz
// (CEA), as monitors' EDIDs have them.
Mode qhd165()
{
    Mode m;
    m.clockKHz = 645000;
    m.hdisplay = 2560;
    m.htotal = 2640;
    m.vdisplay = 1440;
    m.vtotal = 1481;
    return m;
}

Mode uhd60()
{
    Mode m;
    m.clockKHz = 594000;
    m.hdisplay = 3840;
    m.htotal = 4400;
    m.vdisplay = 2160;
    m.vtotal = 2250;
    return m;
}

// A card with two monitors: DP-1 at 2560×1440 that can do VRR, HDMI-A-2
// at 3840×2160 that cannot, and a DP-2 with nothing connected.
Card twoMonitors(int vrrOn)
{
    Card card;
    card.name = "card1";
    card.crtcs.push_back({40, true, qhd165(), {{"ACTIVE", 1}, {"VRR_ENABLED", uint64_t(vrrOn)}}});
    card.crtcs.push_back({41, true, uhd60(), {{"ACTIVE", 1}, {"VRR_ENABLED", 0}}});
    card.crtcs.push_back({42, false, Mode{}, {{"VRR_ENABLED", 0}}});
    card.connectors.push_back({90, "DP-1", true, 40, {{"vrr_capable", 1}}});
    card.connectors.push_back({91, "HDMI-A-2", true, 41, {{"vrr_capable", 0}}});
    card.connectors.push_back({92, "DP-2", false, 0, {{"vrr_capable", 0}}});
    return card;
}

class FakeReader : public Reader
{
public:
    std::vector<Card> cards;
    int reads = 0;
    std::vector<Card> read() override
    {
        ++reads;
        return cards;
    }
};

} // namespace

class TestDisplayOutputs : public QObject
{
    Q_OBJECT

private slots:
    void computesTheRefreshRateFromTheMode()
    {
        QVERIFY(std::abs(refreshHz(qhd165()) - 164.97) < 0.01);
        QVERIFY(std::abs(refreshHz(uhd60()) - 60.0) < 1e-9);
        Mode m = uhd60();
        m.flags = 1u << 4;          // interlaced: two fields per frame
        QVERIFY(std::abs(refreshHz(m) - 120.0) < 1e-9);
        m.flags = 1u << 5;          // double scan
        QVERIFY(std::abs(refreshHz(m) - 30.0) < 1e-9);
        m.flags = 0;
        m.vscan = 2;
        QVERIFY(std::abs(refreshHz(m) - 30.0) < 1e-9);
        QVERIFY(std::isnan(refreshHz(Mode{})));
    }

    void listsTheActiveOutputs()
    {
        const Snapshot s = outputs({twoMonitors(0)});
        QVERIFY(s.read);
        QCOMPARE(int(s.outputs.size()), 2);
        const Output &dp = s.outputs[0];
        QCOMPARE(dp.card, std::string("card1"));
        QCOMPARE(dp.name, std::string("DP-1"));
        QCOMPARE(dp.width, 2560u);
        QCOMPARE(dp.height, 1440u);
        QCOMPARE(dp.vrrCapable, 1);
        QCOMPARE(dp.vrrEnabled, 0);
        QCOMPARE(s.outputs[1].vrrCapable, 0);
    }

    void aMissingPropertyIsUnknown()
    {
        Card card = twoMonitors(0);
        card.crtcs[0].props.clear();
        card.connectors[0].props.clear();
        const Snapshot s = outputs({card});
        QCOMPARE(s.outputs[0].vrrCapable, -1);
        QCOMPARE(s.outputs[0].vrrEnabled, -1);
    }

    void aCardThatCannotBeReadIsAProblem()
    {
        Card denied;
        denied.name = "card2";
        denied.error = "Permission denied (usually the group video)";
        const Snapshot s = outputs({denied});
        QVERIFY(s.outputs.empty());
        QCOMPARE(s.problems, std::vector<std::string>{"card2: Permission denied (usually the group video)"});
        const Match m = match(s, 2560, 1440);
        QCOMPARE(m.index, -1);
        QVERIFY(m.reason.find("Permission denied") != std::string::npos);
    }

    void theOutputWithVrrOnIsTheGames()
    {
        // VRR on wins over a size that matches another output.
        const Match m = match(outputs({twoMonitors(1)}), 3840, 2160);
        QCOMPARE(m.index, 0);
        QVERIFY(m.by == Match::By::Vrr);
    }

    void elseTheOutputOfTheSwapchainsSize()
    {
        const Snapshot s = outputs({twoMonitors(0)});
        Match m = match(s, 3840, 2160);
        QCOMPARE(m.index, 1);
        QVERIFY(m.by == Match::By::Size);
        // A window smaller than either output: no telling.
        m = match(s, 1920, 1080);
        QCOMPARE(m.index, -1);
        QVERIFY(m.by == Match::By::None);
        QVERIFY(!m.reason.empty());
    }

    void twoOutputsOfTheSameSizeLeaveAChoice()
    {
        Card card = twoMonitors(0);
        card.crtcs[1].mode = qhd165();
        const Match m = match(outputs({card}), 2560, 1440);
        QCOMPARE(m.index, -1);
    }

    void outputsThatRunAlikeGiveTheTarget()
    {
        // Two 4K outputs at 60.000 and 59.997 Hz, both VRR-capable with
        // VRR off: either way the target is 60 Hz.
        Card card = twoMonitors(0);
        card.crtcs[0].mode = uhd60();
        Mode slower = uhd60();
        slower.clockKHz = 593970;
        card.crtcs[1].mode = slower;
        card.connectors[1].props = {{"vrr_capable", 1}};
        const Snapshot s = outputs({card});
        Match m = match(s, 3840, 2160);
        QCOMPARE(m.index, 0);
        QVERIFY(m.by == Match::By::Alike);
        QCOMPARE(m.alike, (std::vector<int>{0, 1}));
        QCOMPARE(m.reason, std::string("DP-1 and HDMI-A-2 run at the swapchain's size alike: the target is the "
                                       "same on each"));
        QCOMPARE(describe(s, m), std::string("DP-1 or HDMI-A-2, 3840×2160 at 60.00 Hz, VRR off"));
        // A window of neither size: all outputs alike will do as well.
        m = match(s, 1920, 1080);
        QVERIFY(m.by == Match::By::Alike);
        // Not alike once one has VRR capability the other lacks.
        card.connectors[1].props = {{"vrr_capable", 0}};
        m = match(outputs({card}), 3840, 2160);
        QCOMPARE(m.index, -1);
        // Nor at another refresh rate.
        card.connectors[1].props = {{"vrr_capable", 1}};
        card.crtcs[1].mode.clockKHz = 297000;
        m = match(outputs({card}), 3840, 2160);
        QCOMPARE(m.index, -1);
    }

    void theCompositorTellsTheWindowsOutput()
    {
        // Two 4K outputs at different rates: the size leaves a choice,
        // KWin's report settles it.
        Card card = twoMonitors(0);
        card.crtcs[0].mode = uhd60();
        Snapshot s = outputs({card});
        Match m = match(s, 3840, 2160, 4242);
        QCOMPARE(m.index, -1);
        QVERIFY(undecided(s, m));
        s.windows = parseWindows("4242 0 480000 DP-1\n"
                                 "4242 1 8294400 HDMI-A-2\n"
                                 "4242 0 9000000 DP-1\n"
                                 "77 1 8294400 DP-1\n"
                                 "garbage\n");
        QCOMPARE(s.windows.size(), size_t(2));
        // The fullscreen window, though another is larger.
        QCOMPARE(s.windows[4242], std::string("HDMI-A-2"));
        m = match(s, 3840, 2160, 4242);
        QCOMPARE(m.index, 1);
        QVERIFY(m.by == Match::By::Window);
        QVERIFY(!undecided(s, m));
        // Another process, or an output that is gone: no help.
        QCOMPARE(match(s, 3840, 2160, 5).index, -1);
        s.windows[4242] = "DP-9";
        QCOMPARE(match(s, 3840, 2160, 4242).index, -1);
        // Of windows alike, the largest.
        QCOMPARE(parseWindows("1 0 10 DP-1\n1 0 20 DP-2\n1 0 5 DP-3")[1], std::string("DP-2"));
    }

    void anOutputsSetWindowsGoIntoItsSnapshot()
    {
        auto reader = std::make_unique<FakeReader>();
        reader->cards = {twoMonitors(0)};
        Outputs o(std::move(reader));
        o.readNow();
        o.setWindows({{4242, "DP-1"}});
        o.readNow();
        QCOMPARE(o.latest().windows.at(4242), std::string("DP-1"));
    }

    void aSingleOutputIsTheGames()
    {
        Card card = twoMonitors(0);
        card.connectors[1].connected = false;
        const Match m = match(outputs({card}), 1920, 1080);
        QCOMPARE(m.index, 0);
        QVERIFY(m.by == Match::By::Only);
    }

    void describesAnOutput()
    {
        const Snapshot s = outputs({twoMonitors(1)});
        QCOMPARE(describe(s.outputs[0]), std::string("DP-1, 2560×1440 at 164.97 Hz, VRR on"));
        QCOMPARE(describe(s.outputs[1]), std::string("HDMI-A-2, 3840×2160 at 60.00 Hz, no VRR"));
    }

    void readsThroughItsReader()
    {
        auto reader = std::make_unique<FakeReader>();
        reader->cards = {twoMonitors(1)};
        FakeReader *fake = reader.get();
        Outputs o(std::move(reader));
        QVERIFY(!o.latest().read);
        o.readNow();
        QCOMPARE(fake->reads, 1);
        QCOMPARE(int(o.latest().outputs.size()), 2);
    }
};

QTEST_GUILESS_MAIN(TestDisplayOutputs)
#include "test_displayoutputs.moc"
