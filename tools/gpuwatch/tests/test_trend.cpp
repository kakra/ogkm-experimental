// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "trend.h"

using namespace trend;

class TestTrend : public QObject
{
    Q_OBJECT

private slots:
    void judgesTrendsThatHold()
    {
        // Temperature: up is worse, down is better.
        QCOMPARE(judge(80, 76, 70, Direction::LowerBetter, 2), Verdict::Worse);
        QCOMPARE(judge(60, 64, 70, Direction::LowerBetter, 2), Verdict::Better);
        // Frame rate: up is better.
        QCOMPARE(judge(60, 55, 45, Direction::HigherBetter, 2), Verdict::Better);
        // Neutral quantities never.
        QCOMPARE(judge(300, 250, 100, Direction::Neutral, 5), Verdict::Steady);
    }

    void staysSteadyOnNoiseAndSpikes()
    {
        // Within 10 % of the long mean.
        QCOMPARE(judge(73, 72, 70, Direction::LowerBetter, 2), Verdict::Steady);
        // Above 10 % but below the least change (near zero).
        QCOMPARE(judge(0.5, 0.4, 0.2, Direction::LowerBetter, 1), Verdict::Steady);
        // The minute on the other side: one odd 10 s, not a trend.
        QCOMPARE(judge(80, 68, 70, Direction::LowerBetter, 2), Verdict::Steady);
        QCOMPARE(judge(NAN, 76, 70, Direction::LowerBetter, 2), Verdict::Steady);
    }

    void knowsTheUnits()
    {
        QCOMPARE(minimumChange("°C"), 2.0);
        QCOMPARE(minimumChange("ms"), 1.0);
        QCOMPARE(minimumChange("unknown"), 0.0);
    }
};

QTEST_GUILESS_MAIN(TestTrend)
#include "test_trend.moc"
