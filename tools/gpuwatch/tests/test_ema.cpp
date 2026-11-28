// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "ema.h"

class TestEma : public QObject
{
    Q_OBJECT

private slots:
    void followsAStepWithTheTimeConstant()
    {
        Ema e(1.0);
        QCOMPARE(e.update(0, 0.0), 0.0);
        // After one time constant 63 % of a step, at any sample rate.
        for (int hz : {4, 60}) {
            Ema f(1.0);
            f.update(0, 0.0);
            double v = 0;
            for (int i = 1; i <= hz; ++i)
                v = f.update(int64_t(i) * 1'000'000'000 / hz, 100.0);
            QVERIFY(std::abs(v - 100 * (1 - std::exp(-1.0))) < 0.01);
        }
    }

    void gapsReset()
    {
        Ema e(1.0);
        e.update(0, 10.0);
        QVERIFY(std::isnan(e.update(250'000'000, NAN)));
        QCOMPARE(e.update(500'000'000, 50.0), 50.0);
        e.reset();
        QCOMPARE(e.update(750'000'000, 7.0), 7.0);
    }
};

QTEST_GUILESS_MAIN(TestEma)
#include "test_ema.moc"
