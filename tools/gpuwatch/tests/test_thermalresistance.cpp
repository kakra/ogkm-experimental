// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "thermalresistance.h"

namespace {

constexpr int64_t kStep = 250'000'000LL;    // 4 samples a second
constexpr int64_t kSecond = 1'000'000'000LL;

} // namespace

class TestThermalResistance : public QObject
{
    Q_OBJECT

private slots:
    // 70 °C at 25 °C intake, 150 W of 200: R once the window is full.
    void givesTheResistanceUnderSteadyLoad()
    {
        ThermalResistance r;
        ThermalResistance::Result last;
        int64_t t = 0;
        for (; t < ThermalResistance::kWindow; t += kStep) {
            last = r.add(t, 70, 25, 150, 200);
            QCOMPARE(last.rise, 45.0);
            QVERIFY(std::isnan(last.resistance));
        }
        last = r.add(t, 70, 25, 150, 200);
        QCOMPARE(last.resistance, 45.0 / 150);
    }

    // A mean below a quarter of the limit: ΔT, but no R.
    void needsAQuarterOfTheLimit()
    {
        ThermalResistance r;
        ThermalResistance::Result last;
        for (int64_t t = 0; t <= 2 * ThermalResistance::kWindow; t += kStep)
            last = r.add(t, 40, 25, 49, 200);
        QCOMPARE(last.rise, 15.0);
        QVERIFY(std::isnan(last.resistance));
    }

    // Short dips below the threshold keep R while the window's mean
    // power stays above it; a long idle stretch drops it.
    void judgesTheMeanPower()
    {
        ThermalResistance r;
        ThermalResistance::Result last;
        int64_t t = 0;
        for (; t <= ThermalResistance::kWindow; t += kStep) {
            const bool dip = (t / kStep) % 20 == 0;     // 250 ms of every 5 s
            last = r.add(t, 70, 25, dip ? 10 : 150, 200);
        }
        QVERIFY(!std::isnan(last.resistance));
        for (int64_t end = t + 50 * kSecond; t < end; t += kStep)
            last = r.add(t, 40, 25, 10, 200);
        QVERIFY(std::isnan(last.resistance));

        // Half the window at 100 W and ΔT 30 K, half at 200 W and 50 K.
        ThermalResistance s;
        for (t = 0; t < 30 * kSecond; t += kStep)
            s.add(t, 55, 25, 100, 200);
        ThermalResistance::Result step;
        for (; t <= 60 * kSecond; t += kStep)
            step = s.add(t, 75, 25, 200, 200);
        QVERIFY(std::abs(step.resistance - 40.0 / 150) < 0.01);
    }

    // An unreadable sample starts the window anew.
    void startsAnewWithoutAReading()
    {
        ThermalResistance r;
        int64_t t = 0;
        for (; t <= ThermalResistance::kWindow; t += kStep)
            r.add(t, 70, 25, 150, 200);
        QVERIFY(!std::isnan(r.add(t, 70, 25, 150, 200).resistance));
        t += kStep;
        QVERIFY(std::isnan(r.add(t, 70, NAN, 150, 200).resistance));
        t += kStep;
        QVERIFY(std::isnan(r.add(t, 70, 25, 150, 200).resistance));
    }

    void needsAKnownLimit()
    {
        ThermalResistance r;
        ThermalResistance::Result last;
        for (int64_t t = 0; t <= 2 * ThermalResistance::kWindow; t += kStep)
            last = r.add(t, 70, 25, 150, NAN);
        QCOMPARE(last.rise, 45.0);
        QVERIFY(std::isnan(last.resistance));
    }

    // A sensor warmer than the part: a negative ΔT is kept, it tells of a
    // wrong intake sensor.
    void keepsANegativeRise()
    {
        ThermalResistance r;
        QCOMPARE(r.add(0, 30, 35, 10, 200).rise, -5.0);
        QVERIFY(std::isnan(r.add(kStep, 30, NAN, 10, 200).rise));
    }

    // A pause in the samples (suspend) starts the window anew.
    void startsAnewAfterAGap()
    {
        ThermalResistance r;
        int64_t t = 0;
        for (; t <= ThermalResistance::kWindow; t += kStep)
            r.add(t, 70, 25, 150, 200);
        t += ThermalResistance::kMaxGap + kStep;
        QVERIFY(std::isnan(r.add(t, 70, 25, 150, 200).resistance));
    }
};

QTEST_GUILESS_MAIN(TestThermalResistance)
#include "test_thermalresistance.moc"
