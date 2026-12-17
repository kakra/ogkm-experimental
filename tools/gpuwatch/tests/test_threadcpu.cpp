// SPDX-License-Identifier: MIT
#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <atomic>
#include <chrono>
#include <ctime>
#include <thread>

#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include "frameclients.h"
#include "threadcpu.h"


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
            line += " " + std::to_string(f == 12 ? 777 : f == 42 ? 55 : f == 22 ? 1234 : f == 39 ? 17 : 1);
        TaskStat s;
        QVERIFY(parseTaskStat(line, s));
        QCOMPARE(s.comm, std::string("render (main)"));
        QCOMPARE(s.majorFaults, uint64_t(777));
        QCOMPARE(s.blkioTicks, uint64_t(55));
        QCOMPARE(s.processor, 17);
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
        QVERIFY(!cpu.sample().ok);     // the first sample has no delta

        std::atomic<bool> stop{false};
        std::thread spin([&] {
            pthread_setname_np(pthread_self(), "gw-spin");
            while (!stop.load(std::memory_order_relaxed)) {
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cpu.sample();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto r = cpu.sample();
        stop = true;
        spin.join();
        QVERIFY(r.ok);
        QCOMPARE(r.busiestName, std::string("gw-spin"));
        QVERIFY(r.busiest > 50.0 && r.busiest < 110.0);
        QVERIFY(r.busiestProcessor >= 0);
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
        cpu.sample();
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto r = cpu.sample();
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

    void followsThreadsThatRenameThemselves()
    {
        // A thread named once it runs, as engines name their workers:
        // after the first sample it is foreign, and never the busiest.
        const int pid = int(getpid());
        ThreadCpu cpu;
        cpu.reset(pid, processStartTime(pid));
        std::atomic<bool> renamed{false}, stop{false};
        std::thread spin([&] {
            pthread_setname_np(pthread_self(), "gw-early");
            while (!renamed.load(std::memory_order_relaxed)) {
            }
            pthread_setname_np(pthread_self(), "mangohud-late");
            while (!stop.load(std::memory_order_relaxed)) {
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        cpu.sample();
        renamed = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const auto r = cpu.sample();
        stop = true;
        spin.join();
        QVERIFY(r.ok);
        QVERIFY(!r.top.empty());
        QCOMPARE(r.top.front().name, std::string("mangohud-late"));
        QVERIFY(r.top.front().foreign);
        QVERIFY(r.busiestName != "mangohud-late" && r.busiestName != "gw-early");

        // The table's row follows the new name.
        ThreadRanking ranking;
        ThreadCpu::Use u;
        u.tid = 7;
        u.name = "gw-early";
        u.cpu = 90;
        ranking.update(1'000'000'000, {u});
        u.name = "mangohud-late";
        u.foreign = true;
        ranking.update(1'250'000'000, {u});
        QCOMPARE(ranking.rows().front().name, std::string("mangohud-late"));
        QVERIFY(ranking.rows().front().foreign);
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

    void rankingBusiestShare()
    {
        auto use = [](int tid, const char *name, double cpu, bool foreign = false) {
            ThreadCpu::Use u;
            u.tid = tid;
            u.name = name;
            u.cpu = cpu;
            u.foreign = foreign;
            return u;
        };
        auto share = [](const ThreadRanking &rank, int tid) {
            for (const auto &r : rank.rows()) {
                if (r.tid == tid)
                    return r.busiestShare;
            }
            return double(NAN);
        };
        const int64_t step = 250'000'000;

        // Every sample of equal weight from the start: the first one does
        // not decide alone.
        ThreadRanking start;
        start.update(step, {use(1, "render", 95), use(2, "worker", 20)});
        QCOMPARE(share(start, 1), 100.0);
        QCOMPARE(share(start, 2), 0.0);
        start.update(2 * step, {use(1, "render", 20), use(2, "worker", 95)});
        QVERIFY(std::abs(share(start, 1) - 50) < 1);
        QVERIFY(std::abs(share(start, 2) - 50) < 1);

        // Only samples in which a thread holds a core count; the others
        // are time no thread limited.
        ThreadRanking idle;
        int64_t t = 0;
        for (int i = 0; i < 8; ++i)
            idle.update(t += step, {use(1, "render", 95)});
        for (int i = 0; i < 8; ++i)
            idle.update(t += step, {use(1, "render", 60)});
        QVERIFY(share(idle, 1) > 40 && share(idle, 1) < 60);

        // Within the margin of the busiest, threads share a sample; an
        // overlay never gets one, however busy.
        ThreadRanking tie;
        t = 0;
        for (int i = 0; i < 8; ++i)
            tie.update(t += step, {use(1, "render", 95), use(2, "main", 92), use(3, "audio", 10),
                                   use(4, "mangohud", 100, true)});
        QCOMPARE(share(tie, 1), 50.0);
        QCOMPARE(share(tie, 2), 50.0);
        QCOMPARE(share(tie, 3), 0.0);
        QCOMPARE(share(tie, 4), 0.0);

        // Samples outside of frames (a gap) leave the shares as they are.
        const double before = share(tie, 1);
        for (int i = 0; i < 8; ++i)
            tie.update(t += step, {use(1, "render", 10), use(2, "main", 100)}, false);
        QCOMPARE(share(tie, 1), before);

        // Older samples fade: after a move from render to main, main leads
        // within about the window, and the shares add up to 100 %.
        ThreadRanking moving;
        t = 0;
        for (int i = 0; i < 120; ++i)
            moving.update(t += step, {use(1, "render", 98), use(2, "main", 50)});
        QVERIFY(share(moving, 1) > 99);
        for (int i = 0; i < 120; ++i)
            moving.update(t += step, {use(1, "render", 50), use(2, "main", 98)});
        QVERIFY(share(moving, 2) > share(moving, 1));
        QVERIFY(std::abs(share(moving, 1) + share(moving, 2) - 100) < 1e-6);

        // A new run starts over.
        moving.clear();
        moving.update(t += step, {use(1, "render", 98)});
        QCOMPARE(share(moving, 1), 100.0);
    }

    void parsesParentAndFlags()
    {
        TaskStat s;
        QVERIFY(parseTaskStat("5 (kworker/u64:3+events) I 2 0 0 0 -1 2129984 0 0 0 0 7 8 0 0 20 0 1 0 99", s));
        QCOMPARE(s.ppid, 2);
        QVERIFY(s.flags & 0x00200000u);
    }

    void groupsOtherProcessesByName()
    {
        QCOMPARE(ProcessCpu::groupName("kworker/u64:3+events_unbound", true), std::string("kworker"));
        QCOMPARE(ProcessCpu::groupName("ksoftirqd/7", true), std::string("ksoftirqd"));
        QCOMPARE(ProcessCpu::groupName("kswapd0", true), std::string("kswapd0"));
        QCOMPARE(ProcessCpu::groupName("Web Content", false), std::string("Web Content"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const std::string root = dir.path().toStdString();
        // pid, ppid, comm, flags, ticks
        auto write = [&](int pid, int ppid, const char *comm, unsigned flags, uint64_t ticks) {
            const std::string d = root + "/" + std::to_string(pid);
            mkdir(d.c_str(), 0700);
            FILE *f = fopen((d + "/stat").c_str(), "w");
            fprintf(f, "%d (%s) S %d 0 0 0 -1 %u 0 0 0 0 %llu 0 0 0 20 0 1 0 %d\n", pid, comm, ppid, flags,
                    static_cast<unsigned long long>(ticks), 1000 + pid);
            fclose(f);
        };
        auto all = [&](uint64_t t) {
            write(100, 1, "game.exe", 0, 50 * t);
            write(101, 100, "game-helper", 0, 50 * t);
            write(102, 101, "grandchild", 0, 50 * t);
            write(200, 1, "cc1plus", 0, 80 * t);
            write(201, 1, "cc1plus", 0, 60 * t);
            write(300, 1, "firefox", 0, 30 * t);
            write(400, 2, "kworker/3:1", 0x00200000u, 5 * t);
            write(401, 2, "kworker/u64:0", 0x00200000u, 5 * t);
            write(500, 1, "idle", 0, 0);
        };
        const long hz = sysconf(_SC_CLK_TCK);
        all(0);
        ProcessCpu cpu(root);
        QVERIFY(cpu.sample(1'000'000'000LL, 100).empty());
        all(uint64_t(hz) / 100);    // ticks per second as above, over 1 s
        const auto groups = cpu.sample(2'000'000'000LL, 100);
        QCOMPARE(groups.size(), size_t(3));
        QCOMPARE(groups[0].name, std::string("cc1plus"));
        QCOMPARE(groups[0].processes, 2);
        QVERIFY(std::abs(groups[0].cores - 1.4) < 0.01);
        QCOMPARE(groups[1].name, std::string("firefox"));
        QCOMPARE(groups[2].name, std::string("kworker"));
        QCOMPARE(groups[2].processes, 2);
        QVERIFY(groups[2].kernel);
        QVERIFY(std::abs(groups[2].cores - 0.1) < 0.01);
    }

    void keepsAThreadWithinOneCoreAndAMinimumWindow()
    {
        // A fake /proc with one process of one thread, whose schedstat
        // run time is set by hand.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const std::string root = dir.path().toStdString();
        const std::string task = root + "/42/task/43";
        QVERIFY(QDir().mkpath(QString::fromStdString(task)));
        auto writeText = [](const std::string &path, const std::string &text) {
            FILE *f = fopen(path.c_str(), "w");
            fputs(text.c_str(), f);
            fclose(f);
        };
        const std::string stat = "S 1 0 0 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 777\n";
        writeText(root + "/42/stat", "42 (game) " + stat);
        writeText(task + "/stat", "43 (render) " + stat);
        auto setRun = [&](uint64_t ns) { writeText(task + "/schedstat", std::to_string(ns) + " 0 1\n"); };

        ThreadCpu cpu(root);
        cpu.reset(42, 777);
        setRun(0);
        QVERIFY(!cpu.sample().ok);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        // Run time accounted late, after a stall: two seconds at once.
        setRun(2'000'000'000);
        auto r = cpu.sample();
        QVERIFY(r.ok);
        QCOMPARE(r.busiest, 100.0);
        QCOMPARE(r.process, 1.0);
        // A sample right after: too soon for a share of its own, the last
        // one again, whatever the run time read meanwhile.
        setRun(2'010'000'000);
        r = cpu.sample();
        QVERIFY(r.ok);
        QCOMPARE(r.busiest, 100.0);
        // Over the minimum window from the last counted read: 10 ms of
        // 200+ ms, a few %.
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        r = cpu.sample();
        QVERIFY(r.ok);
        QVERIFY2(r.busiest > 0 && r.busiest < 10, std::to_string(r.busiest).c_str());
    }

    void countsMajorFaultsOfAllThreads()
    {
        // A fake /proc: more busy threads than the list keeps, and one idle
        // thread that waits for pages from disk.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const std::string root = dir.path().toStdString();
        auto writeText = [](const std::string &path, const std::string &text) {
            FILE *f = fopen(path.c_str(), "w");
            fputs(text.c_str(), f);
            fclose(f);
        };
        // Field 12 is majflt, 22 the start time.
        auto stat = [](int tid, const char *name, uint64_t majflt) {
            return std::to_string(tid) + " (" + name + ") S 1 0 0 0 -1 0 0 0 " + std::to_string(majflt)
                   + " 0 0 0 0 0 20 0 1 0 777\n";
        };
        QVERIFY(QDir().mkpath(QString::fromStdString(root + "/42/task")));
        writeText(root + "/42/stat", stat(42, "game", 0));
        const int busy = int(ThreadCpu::kTop) + 4;
        auto write = [&](uint64_t run, uint64_t faults) {
            for (int i = 0; i < busy; ++i) {
                const std::string task = root + "/42/task/" + std::to_string(100 + i);
                QDir().mkpath(QString::fromStdString(task));
                writeText(task + "/stat", stat(100 + i, "worker", 0));
                writeText(task + "/schedstat", std::to_string(run) + " 0 1\n");
            }
            const std::string task = root + "/42/task/200";
            QDir().mkpath(QString::fromStdString(task));
            writeText(task + "/stat", stat(200, "streamer", faults));
            writeText(task + "/schedstat", "0 0 1\n");
        };
        ThreadCpu cpu(root);
        cpu.reset(42, 777);
        write(0, 0);
        QVERIFY(!cpu.sample().ok);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        write(200'000'000, 1000);
        const auto r = cpu.sample();
        QVERIFY(r.ok);
        QCOMPARE(r.top.size(), ThreadCpu::kTop);
        QVERIFY(std::none_of(r.top.begin(), r.top.end(), [](const auto &u) { return u.tid == 200; }));
        // 1000 faults in a bit over 200 ms.
        QVERIFY2(r.majorFaults > 2000 && r.majorFaults <= 5000, std::to_string(r.majorFaults).c_str());
    }

    void dropsAnotherProcessWithTheSamePid()
    {
        const int pid = int(getpid());
        ThreadCpu cpu;
        cpu.reset(pid, processStartTime(pid) + 1);
        cpu.sample();
        QVERIFY(!cpu.sample().ok);
    }
};

QTEST_GUILESS_MAIN(TestThreadCpu)
#include "test_threadcpu.moc"
