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

    // The GPU a frame client renders on: by the PCI address its layer
    // reports, else by vendor and model if only one GPU has them.
    void findsTheGpuAClientRendersOn()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        GpuDevice gpus[3];
        const unsigned ids[3][2] = {{0x10de, 0x2208}, {0x8086, 0x4680}, {0x8086, 0x4680}};
        for (int i = 0; i < 3; ++i) {
            gpus[i].pci = "0000:0" + std::to_string(i + 1) + ":00.0";
            gpus[i].vendor = ids[i][0];
            gpus[i].device = ids[i][1];
        }
        Recorder recorder(std::string(), root.filePath(QStringLiteral("sys")).toStdString(),
                          root.filePath(QStringLiteral("proc")).toStdString(),
                          root.filePath(QStringLiteral("shm")).toStdString());
        const GpuChannel *channels[3];
        for (int i = 0; i < 3; ++i)
            channels[i] = &recorder.addGpu(gpus[i]);
        FrameClient::Device d;
        QVERIFY(!recorder.renderGpu(d));                    // an older layer
        d.vendor = 0x10de;
        d.device = 0x2208;
        QCOMPARE(recorder.renderGpu(d), channels[0]);       // the only one of its model
        d.vendor = 0x8086;
        d.device = 0x4680;
        QVERIFY(!recorder.renderGpu(d));                    // two of them
        d.pci = "0000:03:00.0";
        QCOMPARE(recorder.renderGpu(d), channels[2]);
        d.pci = "0000:04:00.0";
        QVERIFY(!recorder.renderGpu(d));                    // one gpuwatch does not watch
    }

    // The cooling figures against the intake sensor the configuration
    // names, gaps without it; a GPU without a power cap has no R.
    void recordsTheCoolingFigures()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString sys = root.filePath(QStringLiteral("sys")), proc = root.filePath(QStringLiteral("proc"));
        writeFile(proc + QStringLiteral("/stat"), "cpu  100 0 100 800 0 0 0 0\n");
        const QString board = sys + QStringLiteral("/class/hwmon/hwmon3");
        writeFile(board + QStringLiteral("/name"), "nct6798\n");
        writeFile(board + QStringLiteral("/fan1_input"), "900\n");
        writeFile(board + QStringLiteral("/temp4_input"), "25000\n");
        const QString hwmon = root.filePath(QStringLiteral("gpu"));
        writeFile(hwmon + QStringLiteral("/name"), "nvidia\n");
        writeFile(hwmon + QStringLiteral("/temp1_input"), "65000\n");
        writeFile(hwmon + QStringLiteral("/temp1_label"), "gpu\n");
        GpuDevice device;
        device.pci = "0000:01:00.0";
        device.driver = "nvidia";
        device.hwmon = hwmon.toStdString();

        Recorder recorder("cooling.intake = nct6798.temp4\n", sys.toStdString(), proc.toStdString(),
                          root.filePath(QStringLiteral("shm")).toStdString());
        recorder.addGpu(device);
        QCOMPARE(recorder.cooling().intake(), 0);
        recorder.sample(kInterval, kInterval);
        const Bucket &rise = recorder.cooling().gpuRise(0)->tier(0).back();
        QVERIFY(!rise.empty());
        QCOMPARE(rise.last, 40.0);
        QVERIFY(recorder.cooling().gpuResistance(0)->tier(0).back().empty());

        recorder.applyConfig(std::string());
        QCOMPARE(recorder.cooling().intake(), -1);
        recorder.sample(2 * kInterval, kInterval);
        QVERIFY(recorder.cooling().gpuRise(0)->tier(0).back().empty());
        QVERIFY(recorder.cooling().cpuRise()->tier(0).back().empty());
    }
};

QTEST_GUILESS_MAIN(TestRecorder)
#include "test_recorder.moc"
