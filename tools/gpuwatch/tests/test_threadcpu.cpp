// SPDX-License-Identifier: MIT
#include <QTest>

#include <atomic>
#include <chrono>
#include <ctime>
#include <thread>

#include <pthread.h>
#include <unistd.h>

#include "frameclients.h"
#include "threadcpu.h"

namespace {

int64_t now()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

} // namespace

class TestThreadCpu : public QObject
{
    Q_OBJECT

private slots:
    void parsesAStatLine()
    {
        TaskStat s;
        QVERIFY(parseTaskStat("1234 (dxvk-cs) R 1 2 3 4 5 6 7 8 9 10 111 222 13 14 15 16 17 18 99999 20 21\n", s));
        QCOMPARE(s.comm, std::string("dxvk-cs"));
        QCOMPARE(s.state, 'R');
        QCOMPARE(s.utime, uint64_t(111));
        QCOMPARE(s.stime, uint64_t(222));
        QCOMPARE(s.startTime, uint64_t(99999));
    }

    void parsesMajorFaultsAndBlockIoWaits()
    {
        // Fields 3..42: 12 is majflt, 42 delayacct_blkio_ticks.
        std::string line = "99 (render (main)) S";
        for (int f = 4; f <= 52; ++f)
            line += " " + std::to_string(f == 12 ? 777 : f == 42 ? 55 : f == 22 ? 1234 : 1);
        TaskStat s;
        QVERIFY(parseTaskStat(line, s));
        QCOMPARE(s.comm, std::string("render (main)"));
        QCOMPARE(s.majorFaults, uint64_t(777));
        QCOMPARE(s.blkioTicks, uint64_t(55));
        QCOMPARE(s.startTime, uint64_t(1234));
    }

    void takesTheCommUpToTheLastParenthesis()
    {
        TaskStat s;
        QVERIFY(parseTaskStat("77 (a) b (c) d) S 1 2 3 4 5 6 7 8 9 10 5 6 13 14 15 16 17 18 42 20", s));
        QCOMPARE(s.comm, std::string("a) b (c) d"));
        QCOMPARE(s.state, 'S');
        QCOMPARE(s.utime, uint64_t(5));
        QCOMPARE(s.startTime, uint64_t(42));
    }

    void rejectsShortLines()
    {
        TaskStat s;
        QVERIFY(!parseTaskStat("1 (x) R 1 2 3", s));
        QVERIFY(!parseTaskStat("garbage", s));
    }

    void findsTheBusiestThread()
    {
        const int pid = int(getpid());
        ThreadCpu cpu;
        cpu.reset(pid, processStartTime(pid));
        QVERIFY(!cpu.sample(now()).ok);     // the first sample has no delta

        std::atomic<bool> stop{false};
        std::thread spin([&] {
            pthread_setname_np(pthread_self(), "gw-spin");
            while (!stop.load(std::memory_order_relaxed)) {
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cpu.sample(now());
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto r = cpu.sample(now());
        stop = true;
        spin.join();
        QVERIFY(r.ok);
        QCOMPARE(r.busiestName, std::string("gw-spin"));
        QVERIFY(r.busiest > 50.0 && r.busiest < 110.0);
        QVERIFY(r.process >= r.busiest / 100.0 - 1e-9);
    }

    void foreignThreadsAreListedButNeverTheBusiest()
    {
        QVERIFY(isForeignThread("mangohud-nvidia"));
        QVERIFY(isForeignThread("MangoHud"));
        QVERIFY(isForeignThread("GameOverlayRend"));
        QVERIFY(!isForeignThread("dxvk-cs"));
        QVERIFY(!isForeignThread("eurotrucks2.exe"));

        const int pid = int(getpid());
        ThreadCpu cpu;
        cpu.reset(pid, processStartTime(pid));
        std::atomic<bool> stop{false};
        std::thread spin([&] {
            pthread_setname_np(pthread_self(), "mangohud-spin");
            while (!stop.load(std::memory_order_relaxed)) {
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cpu.sample(now());
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto r = cpu.sample(now());
        stop = true;
        spin.join();
        QVERIFY(r.ok);
        QVERIFY(!r.top.empty());
        QCOMPARE(r.top.front().name, std::string("mangohud-spin"));
        QVERIFY(r.top.front().foreign);
        QVERIFY(r.busiestName != "mangohud-spin");
        QVERIFY(r.busiest < 50.0);
        // schedstat gives the run delay where the kernel has it.
        if (access("/proc/self/schedstat", R_OK) == 0)
            QVERIFY(r.top.front().delay >= 0.0);
    }

    void rankingKeepsRowsInPlace()
    {
        auto use = [](int tid, const char *name, double cpu) {
            ThreadCpu::Use u;
            u.tid = tid;
            u.name = name;
            u.cpu = cpu;
            u.delay = 0;
            return u;
        };
        ThreadRanking rank;
        const int64_t step = 250'000'000;
        int64_t t = step;
        rank.update(t, {use(1, "render", 80), use(2, "audio", 10)});
        QCOMPARE(rank.rows().size(), size_t(2));
        QCOMPARE(rank.rows()[0].name, std::string("render"));
        // A new thread joins at the bottom, even when busier.
        t += step;
        rank.update(t, {use(1, "render", 80), use(2, "audio", 10), use(3, "worker", 90)});
        QCOMPARE(rank.rows()[2].name, std::string("worker"));
        // Ahead by more than the margin: up one place after the hold
        // time, not at once.
        for (int i = 0; i < 4; ++i) {
            t += step;
            rank.update(t, {use(1, "render", 80), use(2, "audio", 10), use(3, "worker", 90)});
        }
        QCOMPARE(rank.rows()[2].name, std::string("worker"));
        for (int i = 0; i < 12; ++i) {
            t += step;
            rank.update(t, {use(1, "render", 80), use(2, "audio", 10), use(3, "worker", 90)});
        }
        QCOMPARE(rank.rows()[1].name, std::string("worker"));
        // Still ahead of render: one more step after another hold time.
        for (int i = 0; i < 12; ++i) {
            t += step;
            rank.update(t, {use(1, "render", 80), use(2, "audio", 10), use(3, "worker", 90)});
        }
        QCOMPARE(rank.rows()[0].name, std::string("worker"));

        // Within the margin a thread never moves up.
        ThreadRanking calm;
        int64_t u = step;
        calm.update(u, {use(1, "render", 80)});
        for (int i = 0; i < 40; ++i) {
            u += step;
            calm.update(u, {use(1, "render", 80), use(3, "worker", 84)});
        }
        QCOMPARE(calm.rows()[0].name, std::string("render"));

        // Make render the top row again for the checks below.
        rank.clear();
        t += step;
        rank.update(t, {use(1, "render", 80), use(2, "audio", 10), use(3, "worker", 83)});
        // Values are smoothed: a jump shows only partly at first.
        t += step;
        rank.update(t, {use(1, "render", 0), use(2, "audio", 10), use(3, "worker", 83)});
        QVERIFY(rank.rows()[0].cpu > 60 && rank.rows()[0].cpu < 80);
        // A thread that is gone leaves after a while.
        for (int i = 0; i < 12; ++i) {
            t += step;
            rank.update(t, {use(1, "render", 0), use(3, "worker", 83)});
        }
        QCOMPARE(rank.rows().size(), size_t(2));
    }

    void dropsAnotherProcessWithTheSamePid()
    {
        const int pid = int(getpid());
        ThreadCpu cpu;
        cpu.reset(pid, processStartTime(pid) + 1);
        cpu.sample(now());
        QVERIFY(!cpu.sample(now() + 1'000'000).ok);
    }
};

QTEST_GUILESS_MAIN(TestThreadCpu)
#include "test_threadcpu.moc"
