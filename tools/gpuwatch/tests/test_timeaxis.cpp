// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "timeaxis.h"

class TestTimeAxis : public QObject
{
    Q_OBJECT

private slots:
    void endsAtNowAndSpan()
    {
        TimeAxis a;
        QCOMPARE(a.xOf(0), 1.0);
        QCOMPARE(a.xOf(-5), 1.0);
        QCOMPARE(a.xOf(a.span), 0.0);
        QCOMPARE(a.xOf(2 * a.span), 0.0);
    }

    void isMonotonicAndCompressed()
    {
        TimeAxis a;
        double prev = 1.0;
        for (double age = 1; age <= a.span; age *= 1.5) {
            double x = a.xOf(age);
            QVERIFY(x < prev);
            prev = x;
        }
        // The last minute takes more than four times the width of the
        // four minutes from 10 to 14 minutes ago.
        double lastMinute = a.xOf(0) - a.xOf(60);
        double fourMinutes = a.xOf(600) - a.xOf(840);
        QVERIFY(fourMinutes > 0);
        QVERIFY(lastMinute > 4 * fourMinutes);
    }

    void gridLines()
    {
        TimeAxis a;
        auto g = a.gridAges();
        QCOMPARE(g.size(), size_t(5 + 9 + 2));
        QCOMPARE(g.front(), 10.0);
        QCOMPARE(g.back(), 900.0);
        QVERIFY(TimeAxis::isMajor(60));
        QVERIFY(TimeAxis::isMajor(900));
        QVERIFY(!TimeAxis::isMajor(120));

        TimeAxis shortAxis;
        shortAxis.span = 300;
        QCOMPARE(shortAxis.gridAges().back(), 300.0);
    }

    void ageOfInvertsXOf()
    {
        TimeAxis a;
        for (double age : {0.5, 10.0, 42.0, 300.0, 899.0})
            QVERIFY(std::abs(a.ageOf(a.xOf(age)) - age) < 1e-6 * age + 1e-9);
        QCOMPARE(a.ageOf(1.0), 0.0);
        QCOMPARE(a.ageOf(0.0), a.span);
    }

    void labelsNeverOverlap()
    {
        // "now" at the right end, the left edge, then two inner labels
        // that collide with each other and with the left edge.
        std::vector<TickLabel> labels{{500, 30}, {0, 40}, {50, 40}, {200, 40}, {215, 40}};
        auto x = placeTickLabels(labels, 500, 4);
        QCOMPARE(x[0], 470.0);  // clamped to the right end
        QCOMPARE(x[1], 0.0);    // clamped to the left end
        QVERIFY(std::isnan(x[2]));  // touches the left edge label
        QCOMPARE(x[3], 180.0);
        QVERIFY(std::isnan(x[4]));  // touches the label before
        for (size_t i = 0; i < x.size(); ++i)
            for (size_t j = 0; j < i; ++j)
                if (!std::isnan(x[i]) && !std::isnan(x[j]))
                    QVERIFY(x[i] + labels[i].width <= x[j] || x[j] + labels[j].width <= x[i]);
    }
};

QTEST_GUILESS_MAIN(TestTimeAxis)
#include "test_timeaxis.moc"
