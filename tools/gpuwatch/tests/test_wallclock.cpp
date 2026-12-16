// SPDX-License-Identifier: MIT
#include <QTest>

#include <QDateTime>
#include <QTimeZone>

#include <cstdlib>
#include <ctime>

#include "wallclock.h"

namespace {

constexpr int64_t kSecond = 1'000'000'000;

QString clockTime(const WallClock &w, int64_t monotonic_ns)
{
    return QDateTime::fromMSecsSinceEpoch(w.msecsSinceEpoch(monotonic_ns), QTimeZone::UTC)
        .toString(QStringLiteral("HH:mm:ss"));
}

} // namespace

class TestWallClock : public QObject
{
    Q_OBJECT

private slots:
    void mapsMonotonicToTheWallClock()
    {
        WallClock w;
        // Booted 1000 s before 2026-12-16 06:00:00.5 UTC.
        const int64_t epoch = QDateTime(QDate(2026, 12, 16), QTime(6, 0), QTimeZone::UTC).toMSecsSinceEpoch();
        w.sync(epoch * 1'000'000 + kSecond / 2, 1000 * kSecond);
        QCOMPARE(w.msecsSinceEpoch(1000 * kSecond), epoch + 500);
        QCOMPARE(clockTime(w, 1000 * kSecond), QStringLiteral("06:00:00"));
        QCOMPARE(clockTime(w, 1000 * kSecond + kSecond / 2), QStringLiteral("06:00:01"));
        // Before the epoch's ms boundary: floored, not rounded towards 0.
        WallClock z;
        z.sync(0, 1);
        QCOMPARE(z.msecsSinceEpoch(1), 0);
        QCOMPARE(z.msecsSinceEpoch(0), -1);
    }

    // The old code took "now" at the start of the refresh and the wall
    // clock after all the sampling, so the time in between went into the
    // offset and moved a hit near a second boundary across it on some
    // refreshes and back on others: 11:59:59, 12:00:00, 11:59:59, ...
    // A pair of readings is off by only a few µs, but a hit can be that
    // close to the boundary too: here 2 µs before it.
    void aHitNearASecondBoundaryKeepsItsSecond()
    {
        const int64_t offset = 43'199 * kSecond - 2'000;  // hit at 11:59:59.999998
        const int64_t hit = 1 * kSecond;
        WallClock w;
        QStringList shown;
        for (int refresh = 0; refresh < 20; ++refresh) {
            const int64_t mono = hit + (refresh + 1) * 250'000'000;
            // The two readings of a pair differ by a few µs of jitter.
            const int64_t jitter = (refresh % 3 - 1) * 5'000;
            w.sync(mono + offset + jitter, mono);
            shown << clockTime(w, hit);
        }
        shown.removeDuplicates();
        QCOMPARE(shown, QStringList{QStringLiteral("11:59:59")});
    }

    void smallDriftIsHeldLargeStepsAreTaken()
    {
        WallClock w;
        w.sync(10 * kSecond, kSecond);
        QCOMPARE(w.offsetNs(), 9 * kSecond);
        w.sync(10 * kSecond + WallClock::kStepNs, kSecond);
        QCOMPARE(w.offsetNs(), 9 * kSecond);
        // The clock was set, or the machine was suspended for a minute.
        w.sync(70 * kSecond, kSecond);
        QCOMPARE(w.offsetNs(), 69 * kSecond);
        w.sync(60 * kSecond, kSecond);
        QCOMPARE(w.offsetNs(), 59 * kSecond);
    }

    void readsTheSystemClocks()
    {
        WallClock w;
        w.sync();
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        const int64_t mono = int64_t(ts.tv_sec) * kSecond + ts.tv_nsec;
        QVERIFY(std::abs(w.msecsSinceEpoch(mono) - QDateTime::currentMSecsSinceEpoch()) < 1000);
    }
};

QTEST_GUILESS_MAIN(TestWallClock)
#include "test_wallclock.moc"
