// SPDX-License-Identifier: MIT
#include <QTest>

#include "videoranking.h"

namespace {

constexpr int64_t kSecond = 1'000'000'000;

NvmlProcess process(unsigned pid, unsigned decoder, unsigned encoder = 0, const char *name = "p")
{
    NvmlProcess p;
    p.pid = pid;
    p.decoder = decoder;
    p.encoder = encoder;
    p.sm = 2;
    p.name = name;
    return p;
}

} // namespace

class TestVideoRanking : public QObject
{
    Q_OBJECT

private slots:
    // Only processes that use a video engine join, at the bottom.
    void joinsOnVideo()
    {
        VideoRanking r;
        r.update(kSecond, {process(10, 0), process(20, 40, 0, "mpv"), process(30, 0, 20)});
        QCOMPARE(r.rows().size(), size_t(2));
        QCOMPARE(r.rows()[0].pid, 20u);
        QCOMPARE(r.rows()[0].name, std::string("mpv"));
        QCOMPARE(r.rows()[0].decoder, 40.0);    // the first sample as it is
        QCOMPARE(r.rows()[1].pid, 30u);
    }

    // The values move towards the last sample with each advance(), in
    // steps as small as its calls.
    void smoothsTowardsTheTarget()
    {
        VideoRanking r;
        r.update(kSecond, {process(20, 30)});
        r.advance(kSecond);
        QCOMPARE(r.rows()[0].decoder, 30.0);
        r.update(2 * kSecond, {process(20, 0)});
        double expected = 30;
        for (int i = 1; i <= 4; ++i) {
            r.advance(kSecond + i * kSecond / 4);
            expected *= std::exp(-0.25 / VideoRanking::kTau);
            QVERIFY(std::abs(r.rows()[0].decoder - expected) < 1e-9);
        }
        // Without a new sample it goes on towards the last one.
        r.advance(3 * kSecond);
        QVERIFY(r.rows()[0].decoder < expected);
    }

    // Sporadic samples keep a row; kGone without video use ends it.
    void staysBetweenSamples()
    {
        VideoRanking r;
        r.update(kSecond, {process(20, 1)});
        r.update(2 * kSecond, {});
        r.update(3 * kSecond, {process(20, 0)});
        QCOMPARE(r.rows().size(), size_t(1));
        r.update(kSecond + VideoRanking::kGone - 1, {});
        QCOMPARE(r.rows().size(), size_t(1));
        r.update(kSecond + VideoRanking::kGone, {process(20, 0)});
        QVERIFY(r.rows().empty());
    }

    // A row moves up only after it was ahead by the margin for kHold.
    void movesUpLazily()
    {
        VideoRanking r;
        r.update(kSecond, {process(10, 10), process(20, 12)});
        QCOMPARE(r.rows()[0].pid, 10u);
        // Ahead, but within the margin: stays.
        for (int s = 2; s < 8; ++s) {
            r.update(s * kSecond, {process(10, 10), process(20, 14)});
            r.advance(s * kSecond);
        }
        QCOMPARE(r.rows()[0].pid, 10u);
        // Clearly ahead: moves up once it held kHold.
        int64_t t = 8 * kSecond;
        r.update(t, {process(10, 10), process(20, 60)});
        r.advance(t);
        r.advance(t + kSecond);     // now ahead by more than the margin
        QCOMPARE(r.rows()[0].pid, 10u);
        t += kSecond + VideoRanking::kHold;
        r.advance(t);
        QCOMPARE(r.rows()[0].pid, 20u);
    }

    void dropsEndedProcesses()
    {
        VideoRanking r;
        r.update(kSecond, {process(10, 10), process(20, 12)});
        r.drop(10);
        QCOMPARE(r.rows().size(), size_t(1));
        QCOMPARE(r.rows()[0].pid, 20u);
    }
};

QTEST_GUILESS_MAIN(TestVideoRanking)
#include "test_videoranking.moc"
