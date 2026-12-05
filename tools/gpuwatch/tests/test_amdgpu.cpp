// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "amdgpu.h"
#include "gpuchannel.h"
#include "gpuquantity.h"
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
        // Throttled by PPT0 and the hotspot.
        writeFile(pci + QStringLiteral("/gpu_metrics"),
                  QByteArray::fromHex("78000103420057004200400036003d005a001e0000009000ffffffffffffffffaca10067481f0000"
                                      "180cffffd5091800180000000000180c5b05ea04190019001900190002400000e3050800a000ffff"
                                      "ffffffffffffffffffffffffffffffffffffffffffffffff1203f4034305ffff0100000010000000"));

        GpuDevice d;
        d.pci = "0000:03:00.0";
        d.driver = "amdgpu";
        d.pciDir = pci.toStdString();
        d.hwmon = hwmon.toStdString();
        QVERIFY(d.supported());
        GpuChannel gpu(d, root.path().toStdString(), root.filePath(QStringLiteral("proc")).toStdString());
        QVERIFY2(gpu.sensors(), gpu.problem().c_str());
        QCOMPARE(gpu.sensors()->source(), std::string("amdgpu"));
        gpu.sample(250'000'000, 250'000'000);

        QVERIFY(near(gpu.value(GpuQuantity::Power), 155.0));
        QVERIFY(near(gpu.value(GpuQuantity::PowerCap), 160.0));
        QVERIFY(near(gpu.value(GpuQuantity::Temp), 66.0));      // edge
        QVERIFY(near(gpu.value(GpuQuantity::HotspotTemp), 86.0));
        QVERIFY(std::isnan(gpu.value(GpuQuantity::SocketPower)));
        QVERIFY(near(gpu.value(GpuQuantity::MemTemp), 66.0));
        QVERIFY(near(gpu.value(GpuQuantity::Clock), 3.123));    // GHz
        QVERIFY(near(gpu.value(GpuQuantity::MemClock), 1.258));
        QVERIFY(near(gpu.value(GpuQuantity::ClockMax), 3.12));    // pp_dpm_sclk
        QVERIFY(near(gpu.value(GpuQuantity::Busy), 96.0));
        QVERIFY(near(gpu.value(GpuQuantity::MemBusy), 37.0));
        QVERIFY(near(gpu.value(GpuQuantity::VramUsed), 7314137088.0 / (1u << 30)));
        QVERIFY(near(gpu.value(GpuQuantity::VramTotal), 17095983104.0 / (1u << 30)));
        // The fan's duty as NVML gives it, in %.
        QCOMPARE(gpu.gpuFans(), 1);
        QVERIFY(near(gpu.fanPercent().front(), 100.0 * 114 / 255));
        QCOMPARE(gpu.fanStore(0)->tier(0).size(), size_t(1));
        // The firmware's reasons without NVML.
        QCOMPARE(gpu.reasonMask(), amdThrottleReasonMask());
        QVERIFY(gpu.reasonActivity(NvmlReason::SwPowerCap).lastActiveNs() >= 0);
        QVERIFY(gpu.reasonActivity(NvmlReason::SwThermal).lastActiveNs() >= 0);
        QVERIFY(gpu.reasonActivity(NvmlReason::BoardLimit).lastActiveNs() < 0);
    }

    // A Steam Deck in a game, from its dump: hwmon's power is the whole
    // APU's, the GFX block's comes from gpu_metrics, as the memory clock.
    void mapsTheSensorsOfAnApu()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pci = root.filePath(QStringLiteral("0000:04:00.0"));
        const QString hwmon = pci + QStringLiteral("/hwmon/hwmon6");
        const std::pair<const char *, const char *> hw[] = {
            {"name", "amdgpu"},
            {"freq1_input", "1084000000"}, {"freq1_label", "sclk"},
            {"in0_input", "669"}, {"in0_label", "vddgfx"}, {"in1_input", "680"}, {"in1_label", "vddnb"},
            {"power1_average", "9285000"}, {"power1_input", "7517000"}, {"power1_cap", "15000000"},
            {"power1_label", "slowPPT"}, {"power2_cap", "15000000"}, {"power2_label", "fastPPT"},
            {"temp1_input", "63000"}, {"temp1_label", "edge"},
        };
        for (const auto &[file, value] : hw)
            writeFile(hwmon + QLatin1Char('/') + QLatin1String(file), QByteArray(value) + "\n");
        const std::pair<const char *, const char *> dev[] = {
            {"gpu_busy_percent", "100"},
            {"mem_info_vram_used", "1064177664"}, {"mem_info_vram_total", "1073741824"},
            {"mem_info_gtt_used", "1406533632"}, {"mem_info_gtt_total", "8589934592"},
            {"vcn_busy_percent", "12"}, {"pp_dpm_sclk", "0: 200Mhz \n1: 1100Mhz *\n2: 1600Mhz "},
        };
        for (const auto &[file, value] : dev)
            writeFile(pci + QLatin1Char('/') + QLatin1String(file), QByteArray(value) + "\n");
        writeFile(pci + QStringLiteral("/gpu_metrics"),
                  QByteArray::fromHex("a8000204ce18a2178318061864196a18ffffffffffffffff5118ffff6300000099261801f4740c00"
                                      "012a390b04032913b80224022f049e02ffffffffffffffff10045802af02af025802900110045802"
                                      "af02af02580290017909790979097909ffffffffffffffff7909ffff00000000ffffffffffffffff"
                                      "0000000000000000e918d517c318531837195218ffffffffffffffff8518ffff2103a8029802040e"
                                      "7004d41cffffffff"));

        GpuDevice d;
        d.pci = "0000:04:00.0";
        d.driver = "amdgpu";
        d.pciDir = pci.toStdString();
        d.hwmon = hwmon.toStdString();
        d.integrated = true;
        GpuChannel gpu(d, root.path().toStdString(), root.filePath(QStringLiteral("proc")).toStdString());
        QVERIFY2(gpu.sensors(), gpu.problem().c_str());
        gpu.sample(250'000'000, 250'000'000);

        QVERIFY(near(gpu.value(GpuQuantity::Power), 4.905));        // GFX
        QVERIFY(near(gpu.value(GpuQuantity::SocketPower), 10.753)); // the whole APU
        QVERIFY(near(gpu.value(GpuQuantity::PowerCap), 15.0));      // slowPPT
        QVERIFY(near(gpu.value(GpuQuantity::Temp), 63.0));
        QVERIFY(std::isnan(gpu.value(GpuQuantity::HotspotTemp)));
        QVERIFY(near(gpu.value(GpuQuantity::Clock), 1.084));
        QVERIFY(near(gpu.value(GpuQuantity::MemClock), 0.687));
        QVERIFY(near(gpu.value(GpuQuantity::ClockMax), 1.6));
        QVERIFY(near(gpu.value(GpuQuantity::EngineVideo), 12.0));   // vcn_busy_percent
        QVERIFY(near(gpu.value(GpuQuantity::Busy), 100.0));
        // The carveout full, the game's rest in GTT: both as its memory.
        QVERIFY(near(gpu.value(GpuQuantity::VramUsed), (1064177664.0 + 1406533632.0) / (1u << 30)));
        QVERIFY(near(gpu.value(GpuQuantity::VramTotal), 9.0));
        QCOMPARE(gpu.gpuFans(), 0);
    }

    // gpu_busy_percent as the Steam Deck gives it under a steady load:
    // a jumping share, averaged over the last second.
    void averagesTheBusyShare()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString pci = root.filePath(QStringLiteral("0000:04:00.0"));
        const QString hwmon = pci + QStringLiteral("/hwmon/hwmon6");
        writeFile(hwmon + QStringLiteral("/name"), "amdgpu\n");
        writeFile(hwmon + QStringLiteral("/temp1_input"), "50000\n");
        AmdGpu amd;
        std::string error;
        writeFile(pci + QStringLiteral("/gpu_busy_percent"), "34\n");
        QVERIFY2(amd.open(hwmon.toStdString(), pci.toStdString(), error), error.c_str());
        const int busy = findGpuSensor(amd.sensors(), GpuQuantity::Busy);
        QVERIFY(busy >= 0);
        std::vector<double> v;
        const int64_t step = 250'000'000;
        const char *reads[] = {"34", "100", "70", "100", "96"};
        const double means[] = {34, 67, 68, 76, (100 + 70 + 100 + 96) / 4.0};
        for (int i = 0; i < 5; ++i) {
            writeFile(pci + QStringLiteral("/gpu_busy_percent"), QByteArray(reads[i]) + "\n");
            amd.readAt(v, i * step);
            QVERIFY2(near(v[size_t(busy)], means[i]), QByteArray::number(v[size_t(busy)]).constData());
        }
    }

    // The engines of the user's processes from fdinfo: a game on gfx, a
    // player decoding with VCN, a copy on SDMA.
    void readsTheClientsEngines()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir dir(root.path());
        const QString pci = root.filePath(QStringLiteral("0000:04:00.0"));
        const QString hwmon = pci + QStringLiteral("/hwmon/hwmon6");
        writeFile(hwmon + QStringLiteral("/name"), "amdgpu\n");
        writeFile(hwmon + QStringLiteral("/temp1_input"), "50000\n");
        const QString proc = dir.filePath(QStringLiteral("proc"));
        const auto client = [&](int pid, const char *comm, int id, const QByteArray &engines) {
            const QString p = proc + QLatin1Char('/') + QString::number(pid);
            QVERIFY(dir.mkpath(p + QStringLiteral("/fd")));
            QVERIFY(dir.mkpath(p + QStringLiteral("/fdinfo")));
            QFile::remove(p + QStringLiteral("/fd/5"));
            QVERIFY(QFile::link(QStringLiteral("/dev/dri/renderD128"), p + QStringLiteral("/fd/5")));
            writeFile(p + QStringLiteral("/comm"), QByteArray(comm) + "\n");
            writeFile(p + QStringLiteral("/fdinfo/5"),
                      "drm-driver:\tamdgpu\ndrm-client-id:\t" + QByteArray::number(id)
                          + "\ndrm-pdev:\t0000:04:00.0\ndrm-resident-vram:\t12 KiB\ndrm-resident-gtt:\t2 MiB\n" + engines);
        };
        client(100, "Kena-Win64-Ship", 1, "drm-engine-gfx:\t0 ns\ndrm-engine-compute:\t0 ns\n");
        client(200, "mpv", 2, "drm-engine-gfx:\t0 ns\n");

        AmdGpu amd;
        std::string error;
        QVERIFY2(amd.open(hwmon.toStdString(), pci.toStdString(), error, "0000:04:00.0", proc.toStdString()),
                 error.c_str());
        const int render = findGpuSensor(amd.sensors(), GpuQuantity::EngineRender);
        const int video = findGpuSensor(amd.sensors(), GpuQuantity::EngineVideo);
        const int copy = findGpuSensor(amd.sensors(), GpuQuantity::EngineCopy);
        QVERIFY(render >= 0 && video >= 0 && copy >= 0);
        QVERIFY(amd.clients());
        std::vector<double> v;
        const int64_t s = 1'000'000'000;
        amd.readAt(v, 10 * s);
        QVERIFY(std::isnan(v[size_t(render)]));     // no share before a second read

        // A second later: the game 900 ms gfx and 300 ms compute, the
        // player 200 ms dec (it names it now) and 50 ms dma.
        client(100, "Kena-Win64-Ship", 1, "drm-engine-gfx:\t900000000 ns\ndrm-engine-compute:\t300000000 ns\n");
        client(200, "mpv", 2, "drm-engine-gfx:\t0 ns\ndrm-engine-dec:\t200000000 ns\ndrm-engine-dma:\t50000000 ns\n");
        amd.readAt(v, 11 * s);
        QVERIFY(near(v[size_t(render)], 90.0));
        QVERIFY(near(v[size_t(video)], 20.0));
        QVERIFY(near(v[size_t(copy)], 5.0));
        QCOMPARE(amd.clients()->clients, 2);
        QCOMPARE(amd.clients()->active.size(), size_t(2));
        QCOMPARE(amd.clients()->active.front().name, std::string("Kena-Win64-Ship"));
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
