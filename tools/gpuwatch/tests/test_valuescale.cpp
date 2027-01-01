// SPDX-License-Identifier: MIT
#include <QTest>

#include "valuescale.h"

using namespace valuescale;

class TestValueScale : public QObject
{
    Q_OBJECT

private slots:
    void mapsLogarithmically()
    {
        QCOMPARE(logFraction(1, 1, 1000), 0.0);
        QCOMPARE(logFraction(1000, 1, 1000), 1.0);
        QVERIFY(std::abs(logFraction(10, 1, 1000) - 1.0 / 3) < 1e-9);
        QVERIFY(std::abs(logFraction(100, 1, 1000) - 2.0 / 3) < 1e-9);
        // Below the floor, zero and beyond the top are clamped.
        QCOMPARE(logFraction(0.2, 1, 1000), 0.0);
        QCOMPARE(logFraction(0, 1, 1000), 0.0);
        QCOMPARE(logFraction(5000, 1, 1000), 1.0);
        // No valid range: the floor.
        QCOMPARE(logFraction(10, 0, 1000), 0.0);
        QCOMPARE(logFraction(10, 100, 100), 0.0);
    }

    void roundsTheTop()
    {
        QCOMPARE(logTop(970.7, 50), 1000.0);
        QCOMPARE(logTop(1000, 50), 1000.0);
        QCOMPARE(logTop(103.97, 50), 200.0);
        QCOMPARE(logTop(33, 50), 50.0);
        QCOMPARE(logTop(0, 50), 50.0);
        QCOMPARE(logTop(1200, 50), 2000.0);
        QCOMPARE(logTop(4000, 50), 5000.0);
    }
};

QTEST_GUILESS_MAIN(TestValueScale)
#include "test_valuescale.moc"
