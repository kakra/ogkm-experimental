// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>

#include "efficiency.h"
#include "seriesstore.h"

class TestEfficiency : public QObject
{
    Q_OBJECT

    static constexpr int64_t kSecond = 1'000'000'000;
    static constexpr int64_t kQuarter = kSecond / 4;
    static constexpr int64_t t0 = 100 * kSecond;

    // Samples i = 1..count, four per second, from t0 on.
    template<typename P, typename F>
    static void fill(SeriesStore &power, SeriesStore &fps, int count, P watts, F rate)
    {
        for (int i = 1; i <= count; ++i) {
            const int64_t t = t0 + i * kQuarter;
            power.add(t, watts(i), kQuarter);
            fps.add(t, rate(i), kQuarter);
        }
    }

private slots:
    // 300 W at 60 fps: 5 J per frame, over all of it or a part.
    void constantRate()
    {
        SeriesStore power, fps;
        fill(power, fps, 80, [](int) { return 300.0; }, [](int) { return 60.0; });
        const int64_t now = t0 + 20 * kSecond;
        auto e = energyPerFrame(power, fps, now, 20 * kSecond, 0);
        QCOMPARE(e.seconds, 20.0);
        QCOMPARE(e.frames, 1200.0);
        QCOMPARE(e.joules, 6000.0);
        QCOMPARE(e.perFrame(), 5.0);
        QCOMPARE(e.framesPerJoule(), 0.2);
        // A range across bucket borders: its part of each.
        e = energyPerFrame(power, fps, now, 10 * kSecond + kQuarter / 2, 5 * kSecond);
        QCOMPARE(e.seconds, 5.125);
        QCOMPARE(e.perFrame(), 5.0);
    }

    // The integral over the frames, not the mean of the momentary
    // values: 10 s at 150 W and 30 fps (5 J per frame), 10 s at 300 W
    // and 120 fps (2.5 J per frame) take 4500 J for 1500 frames, 3 J
    // per frame, where the mean of the momentary values is 3.75 J.
    void integratesNotMeans()
    {
        SeriesStore power, fps;
        fill(power, fps, 80, [](int i) { return i <= 40 ? 150.0 : 300.0; },
             [](int i) { return i <= 40 ? 30.0 : 120.0; });
        const auto e = energyPerFrame(power, fps, t0 + 20 * kSecond, 20 * kSecond, 0);
        QCOMPARE(e.frames, 1500.0);
        QCOMPARE(e.joules, 4500.0);
        QCOMPARE(e.perFrame(), 3.0);
        QVERIFY(std::abs(e.perFrame() - (5.0 + 2.5) / 2) > 0.5);
    }

    // A gap in the frames (no game) adds no energy; one in power no
    // frames.
    void gapsCountForNeither()
    {
        SeriesStore power, fps;
        // Frames missing for samples 21..40 (5 s), power for 61..80.
        fill(power, fps, 80, [](int i) { return i > 60 ? std::nan("") : 200.0; },
             [](int i) { return i > 20 && i <= 40 ? std::nan("") : 50.0; });
        const auto e = energyPerFrame(power, fps, t0 + 20 * kSecond, 20 * kSecond, 0);
        QCOMPARE(e.seconds, 10.0);
        QCOMPARE(e.frames, 500.0);
        QCOMPARE(e.joules, 2000.0);
        QCOMPARE(e.perFrame(), 4.0);
    }

    // In merged buckets a gap is part of a bucket: only the share with
    // data counts.
    void gapsInMergedBuckets()
    {
        SeriesStore::Config c;
        c.tier0 = 4;
        c.perTier = 4;
        c.tiers = 4;
        SeriesStore power(c), fps(c);
        // 40 samples: frames in every other one, so every merged bucket
        // is half gap; power throughout.
        fill(power, fps, 40, [](int) { return 100.0; },
             [](int i) { return i % 2 ? 40.0 : std::nan(""); });
        const auto e = energyPerFrame(power, fps, t0 + 10 * kSecond, 10 * kSecond, 0);
        QVERIFY(e.seconds > 0);
        QVERIFY(e.seconds <= 5.0 + 1e-9);
        QVERIFY(std::abs(e.perFrame() - 2.5) < 1e-9);
    }

    void formats()
    {
        QCOMPARE(formatJoules(2.4149), std::string("2.41 J"));
        QCOMPARE(formatJoules(38.46), std::string("38.5 J"));
        QCOMPARE(formatJoules(412.4), std::string("412 J"));
        QCOMPARE(formatJoules(9.997), std::string("10.0 J"));
        QCOMPARE(formatJoules(0.85), std::string("850 mJ"));
        QCOMPARE(formatJoules(0.042), std::string("42.0 mJ"));
        QCOMPARE(formatJoules(0.9999), std::string("1.00 J"));
        QCOMPARE(formatJoules(std::nan("")), std::string("\u2013"));
        QCOMPARE(formatFramesPerJoule(0.4149), std::string("0.415"));
        QCOMPARE(formatFramesPerJoule(2.5), std::string("2.50"));
        QCOMPARE(formatFramesPerJoule(12.34), std::string("12.3"));
        QCOMPARE(formatFramesPerJoule(std::nan("")), std::string("\u2013"));
    }

    // The running series: the energy per frame over the window before
    // each sample, a gap while no frames come.
    void series()
    {
        SeriesStore power, cpuPower, fps;
        EnergyPerFrameSeries e(10 * kSecond);
        // 20 s of 60 fps at 300 W GPU and 60 W CPU, then 10 s without
        // frames, then 10 s at 120 fps.
        for (int i = 1; i <= 160; ++i) {
            const int64_t t = t0 + i * kQuarter;
            power.add(t, 300, kQuarter);
            cpuPower.add(t, 60, kQuarter);
            fps.add(t, i <= 80 ? 60.0 : i <= 120 ? std::nan("") : 120.0, kQuarter);
            e.sample(t, kQuarter, fps, &power, i <= 140 ? &cpuPower : nullptr);
        }
        auto at = [](const SeriesStore &s, int i) {
            const auto &t = s.tier(0);
            const Bucket &b = t[t.size() - size_t(160 - i) - 1];
            return b.empty() ? std::nan("") : b.last;
        };
        QCOMPARE(at(e.gpu(), 80), 5.0);
        QCOMPARE(at(e.cpu(), 80), 1.0);
        QCOMPARE(at(e.sum(), 80), 6.0);
        // No frames: gaps.
        QVERIFY(std::isnan(at(e.gpu(), 100)));
        QVERIFY(std::isnan(at(e.sum(), 100)));
        // Frames again: the window holds only the new ones, 2.5 J.
        QCOMPARE(at(e.gpu(), 140), 2.5);
        QCOMPARE(at(e.sum(), 140), 3.0);
        // Without the CPU's power: the GPU alone, no sum.
        QCOMPARE(at(e.gpu(), 160), 2.5);
        QVERIFY(std::isnan(at(e.cpu(), 160)));
        QVERIFY(std::isnan(at(e.sum(), 160)));
    }

    // The energy since the start: each sample once, gaps left out, and
    // samples missed between two calls caught up.
    void counter()
    {
        SeriesStore power;
        EnergyCounter e;
        QVERIFY(std::isnan(e.meanWatts()));
        for (int i = 1; i <= 8; ++i) {
            power.add(t0 + i * kQuarter, i == 4 ? std::nan("") : 100.0, kQuarter);
            if (i % 3 != 0)     // calls miss some samples
                e.sample(power);
        }
        e.sample(power);
        e.sample(power);    // nothing new
        QCOMPARE(e.seconds(), 1.75);
        QCOMPARE(e.joules(), 175.0);
        QCOMPARE(e.meanWatts(), 100.0);
        // 2 s from the first sample's start to the last, 1.75 s of them
        // with data.
        QCOMPARE(e.coverage(), 1.75 / 2);
        QCOMPARE(formatEnergy(850.4), std::string("850 J"));
        QCOMPARE(formatEnergy(2400), std::string("2400 J"));
        QCOMPARE(formatEnergy(3600), std::string("1.00 Wh"));
        QCOMPARE(formatEnergy(3600 * 12.34), std::string("12.3 Wh"));
        QCOMPARE(formatEnergy(3600 * 1234.0), std::string("1.23 kWh"));
        QCOMPARE(formatEnergy(std::nan("")), std::string("\u2013"));
    }

    // No frames in the range, or no range: no value.
    void withoutFrames()
    {
        SeriesStore power, fps;
        fill(power, fps, 40, [](int) { return 100.0; }, [](int) { return std::nan(""); });
        auto e = energyPerFrame(power, fps, t0 + 10 * kSecond, 10 * kSecond, 0);
        QCOMPARE(e.frames, 0.0);
        QVERIFY(std::isnan(e.perFrame()));
        QVERIFY(std::isnan(e.framesPerJoule()));
        SeriesStore empty;
        e = energyPerFrame(empty, fps, t0 + 10 * kSecond, 10 * kSecond, 0);
        QVERIFY(std::isnan(e.perFrame()));
        // Before the data.
        SeriesStore p2, f2;
        fill(p2, f2, 40, [](int) { return 100.0; }, [](int) { return 60.0; });
        e = energyPerFrame(p2, f2, t0 + 10 * kSecond, 500 * kSecond, 400 * kSecond);
        QVERIFY(std::isnan(e.perFrame()));
    }
};

QTEST_MAIN(TestEfficiency)
#include "test_efficiency.moc"
