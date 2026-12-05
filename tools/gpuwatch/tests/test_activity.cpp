// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "activity.h"

namespace {
constexpr int64_t kS = 1'000'000'000;
constexpr int64_t kTick = kS / 4;
} // namespace

class TestActivity : public QObject
{
    Q_OBJECT

private slots:
    void offWithoutSamples()
    {
        Activity a;
        QCOMPARE(a.level(10 * kS), Activity::Level::Off);
        QVERIFY(std::isnan(a.activeShare(10 * kS)));
        QCOMPARE(a.lastActiveNs(), int64_t(-1));
    }

    void pulseGlowsForFiveSeconds()
    {
        Activity a;
        a.add(10 * kS, true, kTick);
        QCOMPARE(a.level(10 * kS), Activity::Level::On);
        a.add(10 * kS + kTick, false, kTick);
        QCOMPARE(a.level(10 * kS + kTick), Activity::Level::Afterglow);
        QCOMPARE(a.level(15 * kS), Activity::Level::Afterglow);
        QCOMPARE(a.level(15 * kS + 1), Activity::Level::Off);
        QCOMPARE(a.lastActiveNs(), 10 * kS);
    }

    void shareOfTheLastMinute()
    {
        Activity a;
        // 100 s of samples, active during the last 15 s.
        for (int64_t t = kTick; t <= 100 * kS; t += kTick)
            a.add(t, t > 85 * kS, kTick);
        QVERIFY(std::abs(a.activeShare(100 * kS) - 0.25) < 0.01);
        // Older samples are dropped: a minute later nothing is in the window.
        QVERIFY(std::isnan(a.activeShare(200 * kS)));
    }

    void glowHoldsThenFades()
    {
        Glow g;
        QCOMPARE(g.update(0, false), 0.0);
        QCOMPARE(g.update(1'000'000'000, true), 1.0);
        QCOMPARE(g.update(2'000'000'000, false), 0.5);
        QCOMPARE(g.update(6'000'000'000, false), 0.5);
        QVERIFY(g.fading(6'000'000'000));
        // Half way through the fade: eased out to an eighth.
        QCOMPARE(g.update(7'000'000'000, false), 0.125);
        QCOMPARE(g.level(7'500'000'000), 0.5 * 0.25 * 0.25);
        QCOMPARE(g.update(8'000'000'000, false), 0.0);
        QVERIFY(!g.fading(8'000'000'000));
        QCOMPARE(g.update(9'000'000'000, true), 1.0);
        QCOMPARE(g.level(20'000'000'000), 1.0);
        QVERIFY(!g.fading(20'000'000'000));
    }
};

QTEST_GUILESS_MAIN(TestActivity)
#include "test_activity.moc"
