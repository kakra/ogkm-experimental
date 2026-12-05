// SPDX-License-Identifier: MIT
#include <QDir>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <fstream>

#include "pressure.h"

namespace {

void write(const std::string &path, const std::string &text)
{
    std::ofstream(path) << text;
}

} // namespace

class TestPressure : public QObject
{
    Q_OBJECT

private slots:
    void parsesSomeAndFull()
    {
        const auto t = parsePressure("some avg10=1.38 avg60=0.85 avg300=1.04 total=22311797171\n"
                                     "full avg10=1.21 avg60=0.75 avg300=0.90 total=18657875408\n");
        QVERIFY(t.ok);
        QCOMPARE(t.some, uint64_t(22311797171));
        QVERIFY(t.haveFull);
        QCOMPARE(t.full, uint64_t(18657875408));
    }

    void someAloneAndGarbage()
    {
        auto t = parsePressure("some avg10=0.00 avg60=0.00 avg300=0.00 total=5\n");
        QVERIFY(t.ok);
        QVERIFY(!t.haveFull);
        QVERIFY(!parsePressure("").ok);
        QVERIFY(!parsePressure("nonsense\n").ok);
    }

    void shareFromTheIncreaseOfTotal()
    {
        QTemporaryDir dir;
        const std::string path = dir.path().toStdString() + "/io.pressure";
        PressureSource src;
        src.setPath(path);
        write(path, "some avg10=0 avg60=0 avg300=0 total=1000000\nfull avg10=0 avg60=0 avg300=0 total=500000\n");
        auto s = src.sample(1'000'000'000);
        QVERIFY(std::isnan(s.some));    // the first sample has no increase
        // 250 ms later: 50 ms of "some" and 25 ms of "full" stall.
        write(path, "some avg10=0 avg60=0 avg300=0 total=1050000\nfull avg10=0 avg60=0 avg300=0 total=525000\n");
        s = src.sample(1'250'000'000);
        QVERIFY(std::abs(s.some - 0.2) < 1e-9);
        QVERIFY(std::abs(s.full - 0.1) < 1e-9);
        // A missing file: nothing, and a fresh start after.
        src.setPath(path + "-gone");
        QVERIFY(std::isnan(src.sample(1'500'000'000).some));
    }

    void busyCoresFromProcStat()
    {
        auto t = parseCpuTimes("cpu  100 0 50 800 50 0 0 0 0 0\ncpu0 1 2 3 4\n");
        QVERIFY(t.ok);
        QCOMPARE(t.total, uint64_t(1000));
        QCOMPARE(t.busy, uint64_t(150));
        QVERIFY(!parseCpuTimes("intr 1 2 3\n").ok);

        QTemporaryDir dir;
        const std::string path = dir.path().toStdString() + "/stat";
        SystemCpu cpu(path);
        write(path, "cpu  100 0 50 800 50 0 0 0 0 0\n");
        QVERIFY(std::isnan(cpu.sample()));
        // Of 1000 more ticks 500 busy: half of all cores.
        write(path, "cpu  500 0 150 1200 150 0 0 0 0 0\n");
        QVERIFY(std::abs(cpu.sample() - 0.5 * cpu.cores()) < 1e-9);
    }

    void busyShareOfEachCpu()
    {
        const auto per = parsePerCpuTimes("cpu  9 9 9 9\ncpu0 10 0 0 90\ncpu2 50 0 0 50\nintr 1 2\ncpu5 1 1 1 1\n");
        QCOMPARE(per.size(), size_t(3));
        QVERIFY(per[0].ok && !per[1].ok && per[2].ok);
        QCOMPARE(per[2].busy, uint64_t(50));

        QTemporaryDir dir;
        const std::string path = dir.path().toStdString() + "/stat";
        SystemCpu cpu(path);
        write(path, "cpu  0 0 0 0\ncpu0 0 0 0 100\ncpu1 0 0 0 100\n");
        cpu.sample();
        QVERIFY(cpu.perCpu().empty());
        // cpu0 busy for 80 of 100 ticks, cpu1 idle.
        write(path, "cpu  0 0 0 0\ncpu0 80 0 0 120\ncpu1 0 0 0 200\n");
        cpu.sample();
        QCOMPARE(cpu.perCpu().size(), size_t(2));
        QVERIFY(std::abs(cpu.perCpu()[0] - 0.8) < 1e-9);
        QCOMPARE(cpu.perCpu()[1], 0.0);
    }

    void cgroupOfAProcess()
    {
        QTemporaryDir dir;
        const std::string proc = dir.path().toStdString() + "/proc";
        const std::string sys = dir.path().toStdString() + "/cgroup";
        QDir().mkpath(QString::fromStdString(proc + "/42"));
        QDir().mkpath(QString::fromStdString(sys + "/user.slice/game.scope"));
        write(proc + "/42/cgroup", "0::/user.slice/game.scope\n");
        write(sys + "/user.slice/game.scope/io.pressure", "some avg10=0 avg60=0 avg300=0 total=0\n");
        QCOMPARE(cgroupDir(42, proc, sys), sys + "/user.slice/game.scope");
        // From another cgroup namespace: not visible.
        write(proc + "/42/cgroup", "0::/../../app.slice/game.scope\n");
        QCOMPARE(cgroupDir(42, proc, sys), std::string());
        // cgroup v1 only: no "0::" line.
        write(proc + "/42/cgroup", "12:cpu:/user\n");
        QCOMPARE(cgroupDir(42, proc, sys), std::string());
    }
};

QTEST_GUILESS_MAIN(TestPressure)
#include "test_pressure.moc"
