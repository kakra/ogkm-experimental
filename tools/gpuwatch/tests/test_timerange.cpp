// SPDX-License-Identifier: MIT
#include <QTest>

#include "timerange.h"

class TestTimeRange : public QObject
{
    Q_OBJECT

private slots:
    void formatsOffsets()
    {
        QCOMPARE(formatOffset(30), std::string("\u221230 s"));
        QCOMPARE(formatOffset(120), std::string("\u22122:00 min"));
        QCOMPARE(formatOffset(3723), std::string("\u22121:02:03 h"));
        QCOMPARE(formatOffset(0.2), std::string("0 s"));
        QCOMPARE(formatDuration(155), std::string("2:35 min"));
        QCOMPARE(formatDuration(45), std::string("45 s"));
    }

    void parsesOffsets()
    {
        QCOMPARE(parseOffset("\u22122:00 min"), std::optional<double>(120));
        QCOMPARE(parseOffset("-2:00"), std::optional<double>(120));
        QCOMPARE(parseOffset(" 1:30 "), std::optional<double>(90));
        QCOMPARE(parseOffset("-90"), std::optional<double>(90));
        QCOMPARE(parseOffset("90 s"), std::optional<double>(90));
        QCOMPARE(parseOffset("90s"), std::optional<double>(90));
        QCOMPARE(parseOffset("5 min"), std::optional<double>(300));
        QCOMPARE(parseOffset("2 h"), std::optional<double>(7200));
        QCOMPARE(parseOffset("1:30 h"), std::optional<double>(5400));
        QCOMPARE(parseOffset("-1:02:03"), std::optional<double>(3723));
        QCOMPARE(parseOffset("-1:02:03 h"), std::optional<double>(3723));
        QCOMPARE(parseOffset("0"), std::optional<double>(0));
        // What it writes, it reads back.
        for (double age : {0.0, 7.0, 754.0, 3723.0})
            QCOMPARE(parseOffset(formatOffset(age)), std::optional<double>(age));
        QVERIFY(!parseOffset(""));
        QVERIFY(!parseOffset("-"));
        QVERIFY(!parseOffset("min"));
        QVERIFY(!parseOffset("1:60"));
        QVERIFY(!parseOffset("1:2:3:4"));
        QVERIFY(!parseOffset("1:30 s"));
        QVERIFY(!parseOffset("1:02:03 min"));
        QVERIFY(!parseOffset("abc"));
        QVERIFY(!parseOffset("1::30"));
        QVERIFY(!parseOffset("--5"));
        QVERIFY(!parseOffset("5 d"));
    }

    void parsesClocks()
    {
        QCOMPARE(parseClock("12:31"), std::optional<int>(12 * 3600 + 31 * 60));
        QCOMPARE(parseClock("12:31:05"), std::optional<int>(12 * 3600 + 31 * 60 + 5));
        QCOMPARE(formatClock(12 * 3600 + 31 * 60 + 5), std::string("12:31:05"));
        QCOMPARE(formatClock(86400 + 5), std::string("0:00:05"));
        QVERIFY(!parseClock("24:00"));
        QVERIFY(!parseClock("12"));
        QVERIFY(!parseClock("12:61"));
        QVERIFY(!parseClock("x:10"));
    }

    void checksRanges()
    {
        QCOMPARE(checkRange(120, 30, 900), std::string());
        QVERIFY(!checkRange(30, 120, 900).empty());     // start after end
        QVERIFY(!checkRange(30, 30, 900).empty());      // empty
        QVERIFY(!checkRange(30, -1, 900).empty());      // in the future
        QVERIFY(!checkRange(1000, 30, 900).empty());    // before the history
        QCOMPARE(checkRange(900, 0, 900), std::string());
    }
};

QTEST_GUILESS_MAIN(TestTimeRange)
#include "test_timerange.moc"
