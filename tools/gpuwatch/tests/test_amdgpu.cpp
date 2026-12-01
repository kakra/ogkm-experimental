// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "gpuchannel.h"
#include "seriesstore.h"

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

bool near(double a, double b, double eps = 1e-6)
{
    return std::fabs(a - b) < eps;
}

} // namespace

class TestAmdGpu : public QObject
{
    Q_OBJECT

private slots:
    // An RX 9060 XT (1002:7590) under load, as a user's dump showed it.
    void mapsTheSensorsOfARadeon()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pci = root.filePath(QStringLiteral("0000:03:00.0"));
        const QString hwmon = pci + QStringLiteral("/hwmon/hwmon2");
        const std::pair<const char *, const char *> hw[] = {
            {"name", "amdgpu"},
            {"fan1_input", "1508"}, {"fan1_max", "3600"}, {"pwm1", "114"}, {"pwm1_max", "255"},
            {"freq1_input", "3123000000"}, {"freq1_label", "sclk"},
            {"freq2_input", "1258000000"}, {"freq2_label", "mclk"},
            {"in0_input", "1006"}, {"in0_label", "vddgfx"},
            {"power1_average", "155000000"}, {"power1_cap", "160000000"}, {"power1_label", "PPT"},
            {"temp1_input", "66000"}, {"temp1_label", "edge"}, {"temp1_crit", "100000"},
            {"temp2_input", "86000"}, {"temp2_label", "junction"},
            {"temp3_input", "66000"}, {"temp3_label", "mem"},
        };
        for (const auto &[file, value] : hw)
            writeFile(hwmon + QLatin1Char('/') + QLatin1String(file), QByteArray(value) + "\n");
        const std::pair<const char *, const char *> dev[] = {
            {"gpu_busy_percent", "96"}, {"mem_busy_percent", "37"},
            {"mem_info_vram_used", "7314137088"}, {"mem_info_vram_total", "17095983104"},
            {"current_link_speed", "32.0 GT/s PCIe"}, {"pp_dpm_sclk", "0: 500Mhz\n1: 3120Mhz *"},
        };
        for (const auto &[file, value] : dev)
            writeFile(pci + QLatin1Char('/') + QLatin1String(file), QByteArray(value) + "\n");

        GpuDevice d;
        d.pci = "0000:03:00.0";
        d.driver = "amdgpu";
        d.pciDir = pci.toStdString();
        d.hwmon = hwmon.toStdString();
        QVERIFY(d.supported());
        GpuChannel gpu(d, root.path().toStdString());
        QVERIFY2(gpu.sensors(), gpu.problem().c_str());
        QCOMPARE(gpu.sensors()->source(), std::string("amdgpu"));
        gpu.sample(250'000'000, 250'000'000);

        QVERIFY(near(gpu.value(GpuQuantity::Power), 155.0));
        QVERIFY(near(gpu.value(GpuQuantity::PowerCap), 160.0));
        QVERIFY(near(gpu.value(GpuQuantity::Temp), 66.0));      // edge
        QVERIFY(near(gpu.value(GpuQuantity::MemTemp), 66.0));
        QVERIFY(near(gpu.value(GpuQuantity::Clock), 3.123));    // GHz
        QVERIFY(near(gpu.value(GpuQuantity::MemClock), 1.258));
        QVERIFY(near(gpu.value(GpuQuantity::Busy), 96.0));
        QVERIFY(near(gpu.value(GpuQuantity::MemBusy), 37.0));
        QVERIFY(near(gpu.value(GpuQuantity::VramUsed), 7314137088.0 / (1u << 30)));
        QVERIFY(near(gpu.value(GpuQuantity::VramTotal), 17095983104.0 / (1u << 30)));
        // The fan's duty as NVML gives it, in %.
        QCOMPARE(gpu.gpuFans(), 1);
        QVERIFY(near(gpu.fanPercent().front(), 100.0 * 114 / 255));
        QCOMPARE(gpu.fanStore(0)->tier(0).size(), size_t(1));
    }

    void withoutHwmonItSaysWhy()
    {
        GpuDevice d;
        d.pci = "0000:03:00.0";
        d.driver = "amdgpu";
        GpuChannel gpu(d, "/nonexistent");
        QVERIFY(!gpu.sensors());
        QVERIFY(!gpu.problem().empty());
    }
};

QTEST_GUILESS_MAIN(TestAmdGpu)
#include "test_amdgpu.moc"
