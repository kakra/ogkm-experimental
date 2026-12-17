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

    // A mean below a fifth of the limit: ΔT, but no R.
    void needsAFifthOfTheLimit()
    {
        ThermalResistance r;
        ThermalResistance::Result last;
        for (int64_t t = 0; t <= 2 * ThermalResistance::kWindow; t += kStep)
            last = r.add(t, 40, 25, 39, 200);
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
        for (int64_t end = t + 55 * kSecond; t < end; t += kStep)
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

    // Shown from 20 % of the limit, kept down to 15 %: a load between
    // them keeps what it had.
    void holdsWithHysteresis()
    {
        ThermalResistance r;
        int64_t t = 0;
        // Two windows at the power given, the result of the last sample.
        auto run = [&](double watts) {
            ThermalResistance::Result last;
            for (int64_t end = t + 2 * ThermalResistance::kWindow; t < end; t += kStep)
                last = r.add(t, 60, 25, watts, 200);
            return !std::isnan(last.resistance);
        };
        QVERIFY(!run(38));      // 19 %: not yet
        QVERIFY(run(40));       // 20 %
        QVERIFY(run(32));       // 16 %: kept
        QVERIFY(!run(29));      // 14.5 %: gone
        QVERIFY(!run(38));      // 19 %: not again
        QVERIFY(run(40));
        QVERIFY(run(32));

        // A pause in the samples forgets it: 16 % alone is not enough.
        t += ThermalResistance::kMaxGap + kStep;
        QVERIFY(!run(32));
        QVERIFY(run(40));
        r.add(t, 60, NAN, 32, 200);     // a missing reading
        t += kStep;
        QVERIFY(!run(32));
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

    // Half the window sampled four times a second, half every 2 s: both
    // halves count the same, by their time, not by their samples.
    void weightsSamplesByTheirTime()
    {
        ThermalResistance r;
        ThermalResistance::Result last;
        int64_t t = 0;
        for (; t < ThermalResistance::kWindow; t += kStep)
            r.add(t, 70, 25, 150, 200);
        const int64_t end = t + ThermalResistance::kWindow / 2;
        for (; t < end; t += kStep)
            last = r.add(t, 70, 25, 150, 200);
        const int64_t sparse = end + ThermalResistance::kWindow / 2;
        for (t = end + 2 * kSecond; t <= sparse; t += 2 * kSecond)
            last = r.add(t, 50, 25, 100, 200);
        // ΔT 45 and 25 K, 150 and 100 W, half the time each: 35 / 125.
        QVERIFY(std::abs(last.resistance - 35.0 / 125) < 0.002);
    }
};

QTEST_GUILESS_MAIN(TestThermalResistance)
#include "test_thermalresistance.moc"
