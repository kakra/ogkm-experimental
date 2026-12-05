// SPDX-License-Identifier: MIT
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstdio>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

#include "cpusensors.h"

namespace {

constexpr int64_t kSecond = 1'000'000'000;

// A small sysfs below a temporary directory.
struct FakeSys
{
    QTemporaryDir dir;
    std::string root() const { return dir.path().toStdString(); }
    void write(const std::string &path, const std::string &text, mode_t mode = 0644)
    {
        std::string p = root();
        size_t from = 1;
        while (true) {
            const size_t slash = path.find('/', from);
            if (slash == std::string::npos)
                break;
            mkdir((p + path.substr(0, slash)).c_str(), 0755);
            from = slash + 1;
        }
        const std::string file = p + path;
        chmod(file.c_str(), 0644);
        FILE *f = fopen(file.c_str(), "w");
        fputs(text.c_str(), f);
        fclose(f);
        chmod(file.c_str(), mode);
    }
    void cpu(int id, uint64_t khz, uint64_t coreCount, uint64_t coreMs, uint64_t pkgCount, uint64_t pkgMs)
    {
        const std::string d = "/devices/system/cpu/cpu" + std::to_string(id);
        write(d + "/cpufreq/scaling_cur_freq", std::to_string(khz) + "\n");
        write(d + "/thermal_throttle/core_throttle_count", std::to_string(coreCount) + "\n");
        write(d + "/thermal_throttle/core_throttle_total_time_ms", std::to_string(coreMs) + "\n");
        write(d + "/thermal_throttle/package_throttle_count", std::to_string(pkgCount) + "\n");
        write(d + "/thermal_throttle/package_throttle_total_time_ms", std::to_string(pkgMs) + "\n");
    }
};

} // namespace

class TestCpuSensors : public QObject
{
    Q_OBJECT

private slots:
    void parsesCpuLists()
    {
        QCOMPARE(parseCpuList("0-3,8,10-11\n"), (std::vector<int>{0, 1, 2, 3, 8, 10, 11}));
        QCOMPARE(parseCpuList("5"), std::vector<int>{5});
        QVERIFY(parseCpuList("").empty());
    }

    void readsTemperaturesClocksThrottleAndPower()
    {
        FakeSys sys;
        sys.write("/class/hwmon/hwmon0/name", "nvme\n");
        sys.write("/class/hwmon/hwmon3/name", "coretemp\n");
        sys.write("/class/hwmon/hwmon3/temp1_label", "Package id 0\n");
        sys.write("/class/hwmon/hwmon3/temp1_input", "83000\n");
        sys.write("/class/hwmon/hwmon3/temp2_label", "Core 0\n");
        sys.write("/class/hwmon/hwmon3/temp2_input", "70000\n");
        sys.write("/class/hwmon/hwmon3/temp6_label", "Core 4\n");
        sys.write("/class/hwmon/hwmon3/temp6_input", "86000\n");
        sys.write("/devices/system/cpu/online", "0-2\n");
        sys.write("/devices/cpu_core/cpus", "0-1\n");
        sys.write("/devices/cpu_atom/cpus", "2\n");
        sys.write("/devices/system/cpu/cpu0/topology/core_id", "0\n");
        sys.write("/devices/system/cpu/cpu1/topology/core_id", "0\n");
        sys.write("/devices/system/cpu/cpu2/topology/core_id", "8\n");
        sys.write("/class/powercap/intel-rapl:0/name", "package-0\n");
        sys.write("/class/powercap/intel-rapl:0/max_energy_range_uj", "1000000000\n");
        sys.write("/class/powercap/intel-rapl:0/energy_uj", "999000000\n");
        sys.write("/class/powercap/intel-rapl:0:0/name", "core\n");
        sys.write("/class/powercap/intel-rapl:0/constraint_0_name", "long_term\n");
        sys.write("/class/powercap/intel-rapl:0/constraint_0_power_limit_uw", "125000000\n");
        sys.write("/class/powercap/intel-rapl:0/constraint_1_name", "short_term\n");
        sys.write("/class/powercap/intel-rapl:0/constraint_1_power_limit_uw", "241000000\n");
        sys.cpu(0, 4700000, 10, 100, 5, 1000);
        sys.cpu(1, 4500000, 10, 100, 5, 1000);
        sys.cpu(2, 3600000, 3, 50, 5, 1000);

        CpuSensors cpu(sys.root());
        QVERIFY(cpu.hasTemperature());
        QVERIFY(cpu.hasThrottle());
        QVERIFY(cpu.hasPower());
        QVERIFY(cpu.powerProblem().empty());
        QVERIFY(cpu.hybrid());
        QCOMPARE(cpu.coreType(0), CpuSensors::CoreType::Performance);
        QCOMPARE(cpu.coreType(2), CpuSensors::CoreType::Efficient);
        QCOMPARE(cpu.performanceCores(), 1);    // two threads of one core
        QCOMPARE(cpu.efficientCores(), 1);

        auto s = cpu.sample(kSecond);
        QCOMPARE(s.packageTemp, 83.0);
        QCOMPARE(s.maxCoreTemp, 86.0);
        QVERIFY(std::abs(s.clockMean - 4266.667) < 0.01);
        QCOMPARE(s.clockMax, 4700.0);
        QCOMPARE(s.cpuClock.size(), size_t(3));
        QCOMPARE(s.cpuClock[2], 3600.0);
        QVERIFY(std::isnan(s.power));
        QVERIFY(std::isnan(s.packageThrottle));
        QVERIFY(!s.packageThrottled);

        // A second later: 60 J used across the wrap of the counter, the
        // package throttled for 250 ms, cpu 1's core for 500 ms.
        sys.write("/class/powercap/intel-rapl:0/energy_uj", "59000000\n");
        sys.cpu(0, 4700000, 10, 100, 6, 1250);
        sys.cpu(1, 4500000, 12, 600, 6, 1250);
        sys.cpu(2, 3600000, 3, 50, 6, 1250);
        s = cpu.sample(2 * kSecond);
        QVERIFY(std::abs(s.power - 60.0) < 1e-6);
        QCOMPARE(cpu.longTermLimit(), 125.0);
        QCOMPARE(cpu.shortTermLimit(), 241.0);
        QVERIFY(!s.powerLimited);
        QVERIFY(std::abs(s.packageThrottle - 0.25) < 1e-9);
        QVERIFY(std::abs(s.coreThrottle - 0.5) < 1e-9);
        QVERIFY(s.packageThrottled);
        QVERIFY(s.coreThrottled);
        QCOMPARE(s.cpuThrottled, (std::vector<bool>{false, true, false}));

        // 124 J in the next second: at PL1.
        sys.write("/class/powercap/intel-rapl:0/energy_uj", "183000000\n");
        s = cpu.sample(3 * kSecond);
        QVERIFY(s.powerLimited);
        QCOMPARE(s.powerLimit, 125.0);
    }

    // A Ryzen 5 7600X as a user's dump showed it: Tctl and one CCD.
    void readsAmdsK10temp()
    {
        FakeSys sys;
        sys.write("/class/hwmon/hwmon3/name", "k10temp\n");
        sys.write("/class/hwmon/hwmon3/temp1_label", "Tctl\n");
        sys.write("/class/hwmon/hwmon3/temp1_input", "50375\n");
        sys.write("/class/hwmon/hwmon3/temp4_label", "Tccd2\n");
        sys.write("/class/hwmon/hwmon3/temp4_input", "44500\n");
        sys.write("/devices/system/cpu/online", "0\n");
        CpuSensors cpu(sys.root());
        QVERIFY(cpu.hasTemperature());
        QCOMPARE(cpu.temperatureSource(), std::string("k10temp"));
        const auto s = cpu.sample(kSecond);
        QCOMPARE(s.packageTemp, 50.375);
        QCOMPARE(s.maxCoreTemp, 44.5);

        // Tdie, where there is one, rather than Tctl with its offset.
        sys.write("/class/hwmon/hwmon3/temp2_label", "Tdie\n");
        sys.write("/class/hwmon/hwmon3/temp2_input", "40375\n");
        CpuSensors older(sys.root());
        QCOMPARE(older.sample(kSecond).packageTemp, 40.375);
    }

    void cleansTheModelName()
    {
        QCOMPARE(CpuSensors::modelName("processor\t: 0\nmodel name\t: 12th Gen Intel(R) Core(TM) i7-12700K\n"),
                 std::string("Intel Core i7-12700K"));
        QCOMPARE(CpuSensors::modelName("model name\t: Intel(R) Core(TM) i7-8700 CPU @ 3.20GHz\n"),
                 std::string("Intel Core i7-8700"));
        QCOMPARE(CpuSensors::modelName("model name\t: AMD Ryzen 9 7950X 16-Core Processor\n"),
                 std::string("AMD Ryzen 9 7950X 16-Core"));
        QVERIFY(CpuSensors::modelName("flags: x\n").empty());
    }

    void tellsWhyThePowerIsMissing()
    {
        FakeSys sys;
        sys.write("/devices/system/cpu/online", "0\n");
        CpuSensors none(sys.root());
        QVERIFY(!none.hasPower());
        QVERIFY(!none.powerProblem().empty());
        QVERIFY(!none.hasTemperature());
        QVERIFY(!none.hybrid());
        QCOMPARE(none.coreType(0), CpuSensors::CoreType::Unknown);

        // Root only, as the kernel has it by default; root reads anyway.
        if (geteuid() == 0)
            return;
        sys.write("/class/powercap/intel-rapl:0/name", "package-0\n");
        sys.write("/class/powercap/intel-rapl:0/energy_uj", "1\n", 0400);
        chmod((sys.root() + "/class/powercap/intel-rapl:0/energy_uj").c_str(), 0000);
        CpuSensors locked(sys.root());
        QVERIFY(!locked.hasPower());
        QVERIFY(QString::fromStdString(locked.powerProblem()).contains(QStringLiteral("root")));
    }
};

QTEST_GUILESS_MAIN(TestCpuSensors)
#include "test_cpusensors.moc"
