// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "cpuchannel.h"
#include "seriesstore.h"

namespace {

constexpr int64_t kInterval = 250'000'000LL;

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

} // namespace

class TestCpuChannel : public QObject
{
    Q_OBJECT

private slots:
    void recordsTheCpu()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString sys = root.filePath(QStringLiteral("sys"));
        const QString stat = root.filePath(QStringLiteral("stat"));
        writeFile(sys + QStringLiteral("/class/hwmon/hwmon3/name"), "coretemp\n");
        writeFile(sys + QStringLiteral("/class/hwmon/hwmon3/temp1_label"), "Package id 0\n");
        writeFile(sys + QStringLiteral("/class/hwmon/hwmon3/temp1_input"), "83000\n");
        writeFile(sys + QStringLiteral("/devices/system/cpu/online"), "0\n");
        writeFile(sys + QStringLiteral("/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq"), "4700000\n");
        // user nice system idle iowait irq softirq steal
        writeFile(stat, "cpu  100 0 100 800 0 0 0 0\n");

        CpuChannel cpu(sys.toStdString(), stat.toStdString());
        QVERIFY(cpu.sensors().hasTemperature());
        QVERIFY(std::isnan(cpu.busy()));
        cpu.sample(kInterval, kInterval);
        QVERIFY(std::isnan(cpu.busy()));    // a share needs two readings
        // 100 of the next 400 ticks busy.
        writeFile(stat, "cpu  150 0 150 1100 0 0 0 0\n");
        cpu.sample(2 * kInterval, kInterval);

        QCOMPARE(cpu.last().packageTemp, 83.0);
        QCOMPARE(cpu.busy(), 25.0);
        QCOMPARE(cpu.packageTemp()->tier(0).back().last, 83.0);
        QCOMPARE(cpu.clockMean()->tier(0).back().last, 4700.0);
        QCOMPARE(cpu.clockGhz()->tier(0).back().last, 4.7);
        QCOMPARE(cpu.busyStore()->tier(0).size(), size_t(2));
        QCOMPARE(cpu.busyStore()->tier(0).back().last, 25.0);
        QVERIFY(!cpu.sensors().hasPower());
        // Without throttle counters nothing is recorded as thermal.
        QCOMPARE(cpu.thermal().lastActiveNs(), int64_t(-1));
        QVERIFY(std::isnan(cpu.thermal().activeShare(2 * kInterval)));
    }
};

QTEST_GUILESS_MAIN(TestCpuChannel)
#include "test_cpuchannel.moc"
