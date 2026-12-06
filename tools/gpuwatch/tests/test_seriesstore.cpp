// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>
#include <limits>

#include "seriesstore.h"

namespace {

constexpr int64_t kStep = 250'000'000;  // 250 ms

SeriesStore::Config smallConfig()
{
    SeriesStore::Config c;
    c.tier0 = 4;
    c.perTier = 2;
    c.tiers = 3;
    return c;
}

void addSamples(SeriesStore &s, const std::vector<double> &values, int64_t t0 = kStep)
{
    int64_t t = t0;
    for (double v : values) {
        s.add(t, v, kStep);
        t += kStep;
    }
}

} // namespace

class TestSeriesStore : public QObject
{
    Q_OBJECT

private slots:
    void fillsTierZeroWithoutMerging()
    {
        SeriesStore s(smallConfig());
        addSamples(s, {1, 2, 3, 4});
        QCOMPARE(s.tier(0).size(), size_t(4));
        QCOMPARE(s.tier(1).size(), size_t(0));
        QCOMPARE(s.tier(0).back().last, 4.0);
    }

    void mergesTwoOldestIntoNextTier()
    {
        SeriesStore s(smallConfig());
        addSamples(s, {1, 5, 3, 4, 2});
        QCOMPARE(s.tier(0).size(), size_t(3));
        QCOMPARE(s.tier(1).size(), size_t(1));

        const Bucket &b = s.tier(1).front();
        QCOMPARE(b.n, 2u);
        QCOMPARE(b.min, 1.0);
        QCOMPARE(b.max, 5.0);
        QCOMPARE(b.sum, 6.0);
        QCOMPARE(b.last, 5.0);              // newer of the two
        QCOMPARE(b.end_ns, 2 * kStep);      // time of the newer sample
        QCOMPARE(b.span_ns, 2 * kStep);
    }

    void bucketWidthDoublesPerTier()
    {
        SeriesStore s(smallConfig());
        std::vector<double> v(20, 1.0);
        addSamples(s, v);
        for (const Bucket &b : s.tier(1))
            QCOMPARE(b.samples, 2u);
        for (const Bucket &b : s.tier(2))
            QCOMPARE(b.samples, 4u);
    }

    void memoryIsBounded()
    {
        SeriesStore s(smallConfig());
        std::vector<double> v(1000, 1.0);
        addSamples(s, v);
        QVERIFY(s.bucketCount() <= size_t(4 + 2 + 2));
        // tier0 4 + tier1 2×2 + tier2 2×4 samples
        QCOMPARE(s.spanNs(), (4 + 4 + 8) * kStep);
    }

    void sumIsConservedUntilTheLastTierDrops()
    {
        SeriesStore s(smallConfig());
        addSamples(s, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10});
        double total = 0;
        uint32_t samples = 0;
        s.forEachNewestFirst([&](const Bucket &b, int) {
            total += b.sum;
            samples += b.samples;
        });
        QCOMPARE(samples, 10u);
        QCOMPARE(total, 55.0);
    }

    void singleCounterEventSurvivesMerging()
    {
        SeriesStore s(smallConfig());
        std::vector<double> v(12, 0.0);
        v[1] = 7.0;                         // one event early on
        addSamples(s, v);
        double max = 0, sum = 0;
        for (const Bucket &b : s.tier(2)) {
            max = std::max(max, b.max);
            sum += b.sum;
        }
        QCOMPARE(max, 7.0);
        QCOMPARE(sum, 7.0);
    }

    void gapsAreNotZero()
    {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        SeriesStore s(smallConfig());
        addSamples(s, {nan, nan, 10, 20, 30});
        const Bucket &gap = s.tier(1).front();
        QVERIFY(gap.empty());
        QCOMPARE(gap.samples, 2u);
        QCOMPARE(gap.span_ns, 2 * kStep);

        SeriesStore t(smallConfig());
        addSamples(t, {nan, 10, 1, 1, 1});
        const Bucket &half = t.tier(1).front();
        QCOMPARE(half.n, 1u);
        QCOMPARE(half.samples, 2u);
        QCOMPARE(half.min, 10.0);
        QCOMPARE(half.avg(), 10.0);
    }

    void stateBitAverageIsShareOfTime()
    {
        SeriesStore s(smallConfig());
        addSamples(s, {1, 1, 1, 0, 0, 0, 0, 0});  // first four land in tier 1
        double sum = 0;
        uint32_t n = 0;
        for (const Bucket &b : s.tier(1)) {
            sum += b.sum;
            n += b.n;
        }
        QCOMPARE(sum / n, 0.75);
    }

    void intervalFallsBackToSampleDistance()
    {
        SeriesStore s(smallConfig());
        s.add(1000, 1.0);
        s.add(1500, 1.0);
        QCOMPARE(s.tier(0).back().span_ns, int64_t(500));
        QCOMPARE(s.newestNs(), int64_t(1500));
    }

    void generationCountsNewBucketsPerTier()
    {
        SeriesStore s(smallConfig());
        addSamples(s, {1, 2, 3, 4, 5, 6});
        QCOMPARE(s.generation(0), uint64_t(6));
        QCOMPARE(s.generation(1), uint64_t(1));  // one merge at sample 5
        QCOMPARE(s.generation(2), uint64_t(0));
    }

    void recentMeanOfTheLastSeconds()
    {
        SeriesStore s;
        const int64_t tick = 250'000'000;
        // 20 s at 4 Hz: 1.0 for the first 10 s, then 3.0, one gap.
        for (int i = 1; i <= 80; ++i)
            s.add(i * tick, i == 70 ? NAN : (i <= 40 ? 1.0 : 3.0), tick);
        // Sample-and-hold over [now - 10 s, now]: samples 40..79 each hold
        // one tick, sample 70 is a gap, 40 still has the old value.
        QCOMPARE(s.recentMean(80 * tick, 10'000'000'000LL), (1 * 1.0 + 38 * 3.0) / 39);
        QCOMPARE(s.recentMean(80 * tick, 20'000'000'000LL), (40 * 1.0 + 38 * 3.0) / 78);
        // Long after the last sample its value still holds.
        QCOMPARE(s.recentMean(200 * tick, 10'000'000'000LL), 3.0);
        QVERIFY(std::isnan(SeriesStore().recentMean(200 * tick, 10'000'000'000LL)));
    }

    void recentMeanGlidesBetweenSlowSamples()
    {
        // 1 Hz samples, value = time in s: the mean moves as now advances,
        // not only when a sample arrives.
        SeriesStore s;
        const int64_t second = 1'000'000'000;
        for (int i = 1; i <= 20; ++i)
            s.add(i * second, double(i), second);
        const int64_t window = 10 * second;
        // [10, 20]: 10..19 held one second each.
        QCOMPARE(s.recentMean(20 * second, window), 14.5);
        // [10.5, 20.5]: 10 for 0.5 s, 11..19 one second each, 20 for 0.5 s.
        QCOMPARE(s.recentMean(20 * second + second / 2, window), 15.0);
        // [11, 21]: 11..19, and 20 held for a second.
        QCOMPARE(s.recentMean(21 * second, window), 15.5);
    }

    void rangeSamplesKeepTheirExtremesThroughMerges()
    {
        SeriesStore s(SeriesStore::Config{4, 2, 4});
        // Frame times: mean 16.7 ms, one sample with a 120 ms spike that
        // ends up in a merged bucket.
        for (int i = 0; i < 40; ++i)
            s.addRange(kStep * (i + 1), 16.0, i == 30 ? 120.0 : 17.5, 16.7, kStep);
        double hi = 0, lo = 1e9, sum = 0;
        uint32_t n = 0;
        s.forEachNewestFirst([&](const Bucket &b, int) {
            hi = std::max(hi, b.max);
            lo = std::min(lo, b.min);
            sum += b.sum;
            n += b.n;
        });
        QCOMPARE(hi, 120.0);
        QCOMPARE(lo, 16.0);
        QVERIFY(std::abs(sum / n - 16.7) < 1e-9);
        const auto stats = s.windowStats(kStep * 40, kStep * 2);
        QCOMPARE(stats.max, 17.5);
    }

    void rangeSampleWithoutDataIsAGap()
    {
        SeriesStore s;
        s.addRange(kStep, NAN, NAN, NAN, kStep);
        QVERIFY(s.tier(0).back().empty());
        s.addRange(2 * kStep, NAN, NAN, 5.0, kStep);
        QCOMPARE(s.tier(0).back().min, 5.0);
        QCOMPARE(s.tier(0).back().max, 5.0);
    }

    void stackSharesOfMergedBuckets()
    {
        // Two exclusive states sampled together, 0/1 each: of the first
        // four samples three GPU, one CPU; then samples without data until
        // the four are merged into one bucket.
        SeriesStore::Config c{2, 2, 4};
        SeriesStore gpu(c), cpu(c);
        for (int i = 0; i < 12; ++i) {
            const double g = i < 3 ? 1.0 : i == 3 ? 0.0 : NAN;
            const double u = i < 3 ? 0.0 : i == 3 ? 1.0 : NAN;
            gpu.add(kStep * (i + 1), g, kStep);
            cpu.add(kStep * (i + 1), u, kStep);
        }
        std::vector<const Bucket *> gb, ub;
        gpu.forEachNewestFirst([&](const Bucket &b, int) { gb.push_back(&b); });
        cpu.forEachNewestFirst([&](const Bucket &b, int) { ub.push_back(&b); });
        QCOMPARE(gb.size(), ub.size());
        // The oldest bucket holds the four samples with data.
        const Bucket *g = gb.back(), *u = ub.back();
        QCOMPARE(g->n, 4u);
        auto shares = stackShares({g, u});
        QCOMPARE(shares[0], 0.75);
        QCOMPARE(shares[1], 0.25);
        // Buckets without data: no shares.
        shares = stackShares({gb.front(), ub.front()});
        QCOMPARE(shares[0] + shares[1], 0.0);
        // A missing bucket counts as nothing.
        shares = stackShares({g, nullptr});
        QCOMPARE(shares[0], 1.0);
    }

    void eventStrengthOnALogScale()
    {
        // No events: nothing to mark, whatever the scale.
        QCOMPARE(eventStrength(0, 100), 0.0);
        QCOMPARE(eventStrength(NAN, 100), 0.0);
        // One event: the floor beside a burst, full where it is the most.
        QCOMPARE(eventStrength(1, 100), kEventFloor);
        QCOMPARE(eventStrength(1, 1), 1.0);
        QCOMPARE(eventStrength(1, 0), 1.0);
        // The most in view is full; between, it grows with the logarithm
        // of the events past the first, so 10 of 100 lies halfway.
        QCOMPARE(eventStrength(100, 100), 1.0);
        QVERIFY(qFuzzyCompare(eventStrength(10, 100), (kEventFloor + 1) / 2));
        QVERIFY(eventStrength(2, 100) > kEventFloor);
        // More than the scale (a bucket that came into view): full.
        QCOMPARE(eventStrength(500, 100), 1.0);
    }

    void mostSeverePartDecides()
    {
        // The highest rank with a value, whatever the values.
        QCOMPARE(mostSevere({50, 1, 0}, {1, 3, 2}), 1);
        QCOMPARE(mostSevere({50, 0, 2}, {1, 3, 2}), 2);
        QCOMPARE(mostSevere({50, 0, 0}, {1, 3, 2}), 0);
        // Equal ranks: the first; no values, or NaN: none.
        QCOMPARE(mostSevere({0, 4, 4}, {0, 2, 2}), 1);
        QCOMPARE(mostSevere({0, 0}, {1, 2}), -1);
        QCOMPARE(mostSevere({NAN}, {1}), -1);
        QCOMPARE(mostSevere({}, {}), -1);
    }

    void windowStatsAndBucketAt()
    {
        SeriesStore s;
        const int64_t tick = 250'000'000;
        // 20 s at 4 Hz: 1..80, one gap.
        for (int i = 1; i <= 80; ++i)
            s.add(i * tick, i == 79 ? NAN : double(i), tick);
        auto st = s.windowStats(80 * tick, 5'000'000'000LL);   // samples 61..80
        QCOMPARE(st.min, 61.0);
        QCOMPARE(st.max, 80.0);
        // Time-weighted over [60, 80] ticks: 60..78 hold one tick each, 79
        // is a gap.
        QCOMPARE(st.avg, 69.0);
        const Bucket *b = s.bucketAt(80 * tick, 2 * tick);  // sample 78
        QVERIFY(b);
        QCOMPARE(b->last, 78.0);
        QVERIFY(!s.bucketAt(80 * tick, 1000'000'000'000LL));
        auto none = s.windowStats(1000 * tick, tick);
        QVERIFY(std::isnan(none.avg));
    }
    void rangeStatsOfAPastRange()
    {
        SeriesStore s;
        const int64_t tick = 250'000'000;
        for (int i = 1; i <= 80; ++i)
            s.add(i * tick, double(i), tick);
        // From 20 to 10 ticks before the newest: samples 61..70.
        const auto r = s.rangeStats(80 * tick, 20 * tick, 10 * tick);
        QCOMPARE(r.min, 61.0);
        QCOMPARE(r.max, 70.0);
        QCOMPARE(r.avg, 65.5);
        QCOMPARE(r.sum, 655.0);
        QCOMPARE(r.covered_ns, 10 * tick);
        // Nothing that old.
        const auto none = s.rangeStats(80 * tick, 1000 * tick, 900 * tick);
        QVERIFY(std::isnan(none.min) && std::isnan(none.avg));
        QCOMPARE(none.sum, 0.0);
    }

    void rangeStatsSplitsMergedBuckets()
    {
        // One event per sample, merged into buckets of 2 and 4 samples: a
        // range counts the events in it, a partly covered bucket in
        // proportion.
        SeriesStore s(smallConfig());
        for (int i = 1; i <= 16; ++i)
            s.add(i * kStep, 1.0, kStep);
        QCOMPARE(s.rangeStats(16 * kStep, 12 * kStep, 2 * kStep).sum, 10.0);
        QCOMPARE(s.rangeStats(16 * kStep, 13 * kStep, 2 * kStep).sum, 11.0);
        // Half of a 4-sample bucket.
        QCOMPARE(s.rangeStats(16 * kStep, 14 * kStep, 12 * kStep).sum, 2.0);
        QCOMPARE(s.rangeStats(16 * kStep, 14 * kStep, 12 * kStep).avg, 1.0);
    }

    void extentOfTheWindowOnly()
    {
        // A burst older than the window (but still kept) neither raises
        // the counters' scale nor widens the gauges' range.
        SeriesStore s;
        const int64_t tick = 250'000'000;
        s.add(tick, 500.0, tick);
        for (int i = 2; i <= 100; ++i)
            s.add(i * tick, double(i % 5), tick);
        const auto e = s.extent(100 * tick, 50 * tick);
        QCOMPARE(e.max, 4.0);
        QCOMPARE(e.min, 0.0);
        QCOMPARE(e.maxSum, 4.0);
        QCOMPARE(s.extent(100 * tick, 200 * tick).maxSum, 500.0);
        QVERIFY(std::isnan(s.extent(1000 * tick, tick).min));
    }

    void lateTimerLeavesNoGaps()
    {
        // A 250 ms timer that fires 10 ms late each time: every moment
        // between the samples has its bucket; a pause of a second does not.
        SeriesStore s;
        const int64_t ms = 1'000'000;
        int64_t t = 1000 * ms;
        for (int i = 0; i < 10; ++i) {
            s.add(t, double(i), 250 * ms);
            t += 260 * ms;
        }
        const int64_t last = t - 260 * ms;
        for (int64_t age = 0; age < 2000 * ms; age += 5 * ms) {
            const Bucket *b = s.bucketAt(last, age);
            QVERIFY2(b, qPrintable(QStringLiteral("age %1 ms").arg(age / ms)));
        }
        s.add(last + 1250 * ms, 10.0, 250 * ms);
        QVERIFY(!s.bucketAt(last + 1250 * ms, 600 * ms));     // the pause
        // Right after the newest sample, until the next is due: the newest.
        const Bucket *now = s.bucketAt(last + 1250 * ms + 100 * ms, 0);
        QVERIFY(now);
        QCOMPARE(now->last, 10.0);
        QVERIFY(!s.bucketAt(last + 1250 * ms + 400 * ms, 0));
    }
};

QTEST_GUILESS_MAIN(TestSeriesStore)
#include "test_seriesstore.moc"
