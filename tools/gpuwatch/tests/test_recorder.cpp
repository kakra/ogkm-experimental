// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "recorder.h"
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

class TestRecorder : public QObject
{
    Q_OBJECT

private slots:
    // Two GPUs recorded at once, NVML samples to the one of their address.
    void recordsEveryGpu()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString sys = root.filePath(QStringLiteral("sys")), proc = root.filePath(QStringLiteral("proc"));
        writeFile(proc + QStringLiteral("/stat"), "cpu  100 0 100 800 0 0 0 0\n");
        writeFile(proc + QStringLiteral("/meminfo"), "MemTotal: 33554432 kB\nMemAvailable: 16777216 kB\n");
        GpuDevice gpus[2];
        for (int i = 0; i < 2; ++i) {
            const QString hwmon = root.filePath(QStringLiteral("hwmon%1").arg(i));
            writeFile(hwmon + QStringLiteral("/name"), "nvidia\n");
            writeFile(hwmon + QStringLiteral("/temp1_input"), QByteArray::number(60000 + 10000 * i) + "\n");
            writeFile(hwmon + QStringLiteral("/temp1_label"), "gpu\n");
            gpus[i].pci = "0000:0" + std::to_string(i + 1) + ":00.0";
            gpus[i].driver = "nvidia";
            gpus[i].hwmon = hwmon.toStdString();
        }

        Recorder recorder(std::string(), sys.toStdString(), proc.toStdString(),
                          root.filePath(QStringLiteral("shm")).toStdString());
        GpuChannel &a = recorder.addGpu(gpus[0]);
        GpuChannel &b = recorder.addGpu(gpus[1]);
        QCOMPARE(recorder.gpus().size(), size_t(2));
        QCOMPARE(recorder.gpu("0000:02:00.0"), &b);
        QVERIFY(!recorder.gpu("0000:03:00.0"));

        recorder.sample(kInterval, kInterval);
        QCOMPARE(a.value(GpuQuantity::Temp), 60.0);
        QCOMPARE(b.value(GpuQuantity::Temp), 70.0);
        QCOMPARE(b.store(GpuQuantity::Temp)->tier(0).size(), size_t(1));
        QCOMPARE(recorder.memory().info().total, 32.0);
        QCOMPARE(recorder.cpu().busyStore()->tier(0).size(), size_t(1));

        a.setNvml(GpuChannel::NvmlStatus::Ok, std::string());
        b.setNvml(GpuChannel::NvmlStatus::Ok, std::string());
        NvmlSample s;
        s.pci = gpus[1].pci;
        s.t_ns = kInterval;
        s.pstate = 5;
        QCOMPARE(recorder.addNvml(s, kInterval), &b);
        QCOMPARE(b.nvml().pstate, 5);
        QCOMPARE(a.nvml().pstate, -1);
        s.pci = "0000:03:00.0";
        QVERIFY(!recorder.addNvml(s, kInterval));
    }
};

QTEST_GUILESS_MAIN(TestRecorder)
#include "test_recorder.moc"
