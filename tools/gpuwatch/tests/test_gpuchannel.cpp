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
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

constexpr int64_t kInterval = 250'000'000LL;

} // namespace

class TestGpuChannel : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_root;
    QString m_hwmon;

    GpuDevice nvidia() const
    {
        GpuDevice d;
        d.pci = "0000:01:00.0";
        d.driver = "nvidia";
        d.hwmon = m_hwmon.toStdString();
        return d;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_root.isValid());
        QDir root(m_root.path());
        QVERIFY(root.mkpath(QStringLiteral("hwmon3")));
        m_hwmon = root.filePath(QStringLiteral("hwmon3"));
        writeFile(m_hwmon + QStringLiteral("/name"), "nvidia\n");
        writeFile(m_hwmon + QStringLiteral("/power1_input"), "215340000\n");
        writeFile(m_hwmon + QStringLiteral("/power1_cap"), "370000000\n");
        writeFile(m_hwmon + QStringLiteral("/temp1_input"), "71000\n");
        writeFile(m_hwmon + QStringLiteral("/temp1_label"), "gpu\n");
        writeFile(m_hwmon + QStringLiteral("/freq1_input"), "1650000000\n");
        writeFile(m_hwmon + QStringLiteral("/freq1_label"), "gpu\n");
        writeFile(m_hwmon + QStringLiteral("/gpu_busy_percent"), "97\n");
    }

    void storesWhatTheGpuHas()
    {
        GpuChannel gpu(nvidia(), m_root.path().toStdString());
        QVERIFY(gpu.sensors());
        QVERIFY(gpu.problem().empty());
        for (GpuQuantity q : {GpuQuantity::Power, GpuQuantity::PowerCap, GpuQuantity::Temp, GpuQuantity::Clock,
                              GpuQuantity::Busy}) {
            QVERIFY(gpu.has(q));
            QVERIFY(gpu.store(q));
        }
        for (GpuQuantity q : {GpuQuantity::MemTemp, GpuQuantity::MemClock, GpuQuantity::MemBusy,
                              GpuQuantity::VramUsed, GpuQuantity::VramTotal}) {
            QVERIFY(!gpu.has(q));
            QVERIFY(!gpu.store(q));
        }
        QVERIFY(std::isnan(gpu.value(GpuQuantity::Temp)));    // not sampled yet
    }

    void samplesInShownUnits()
    {
        GpuChannel gpu(nvidia(), m_root.path().toStdString());
        gpu.sample(kInterval, kInterval);
        writeFile(m_hwmon + QStringLiteral("/temp1_input"), "73500\n");
        gpu.sample(2 * kInterval, kInterval);
        QCOMPARE(gpu.value(GpuQuantity::Temp), 73.5);
        QCOMPARE(gpu.value(GpuQuantity::Power), 215.34);
        QCOMPARE(gpu.value(GpuQuantity::PowerCap), 370.0);
        QCOMPARE(gpu.value(GpuQuantity::Clock), 1.65);     // GHz
        QCOMPARE(gpu.value(GpuQuantity::Busy), 97.0);
        QVERIFY(std::isnan(gpu.value(GpuQuantity::VramUsed)));

        const SeriesStore *temp = gpu.store(GpuQuantity::Temp);
        QCOMPARE(temp->tier(0).size(), size_t(2));
        QCOMPARE(temp->tier(0).front().last, 71.0);
        QCOMPARE(temp->tier(0).back().last, 73.5);
        QCOMPARE(temp->newestNs(), 2 * kInterval);
        writeFile(m_hwmon + QStringLiteral("/temp1_input"), "71000\n");
    }

    void unreadableDriver()
    {
        GpuDevice d;
        d.pci = "0000:03:00.0";
        d.driver = "amdgpu";
        GpuChannel gpu(d, m_root.path().toStdString());
        QVERIFY(!gpu.sensors());
        QVERIFY(!gpu.problem().empty());
        for (int q = 0; q < kGpuQuantities; ++q)
            QVERIFY(!gpu.store(GpuQuantity(q)));
        gpu.sample(kInterval, kInterval);    // does nothing
        QCOMPARE(gpu.device().pci, std::string("0000:03:00.0"));
    }

    void recordsNvml()
    {
        // A procfs with the player's comm.
        QDir root(m_root.path());
        QVERIFY(root.mkpath(QStringLiteral("proc/4242")));
        QFile comm(root.filePath(QStringLiteral("proc/4242/comm")));
        QVERIFY(comm.open(QIODevice::WriteOnly));
        comm.write("mpv\n");
        comm.close();
        GpuChannel gpu(nvidia(), m_root.path().toStdString(), root.filePath(QStringLiteral("proc")).toStdString());
        QCOMPARE(gpu.nvmlStatus(), GpuChannel::NvmlStatus::Starting);
        QVERIFY(!gpu.rxStore());
        QVERIFY(gpu.pstateStore());
        gpu.setNvml(GpuChannel::NvmlStatus::Ok, "fan speed: OK", 2, NvmlEngine::Encoder | NvmlEngine::Decoder);
        QCOMPARE(gpu.gpuFans(), 2);
        QCOMPARE(gpu.nvmlEngines(), NvmlEngine::Encoder | NvmlEngine::Decoder);
        QVERIFY(gpu.engineStore(NvmlEngine::Encoder) && gpu.engineStore(NvmlEngine::Decoder));
        QVERIFY(!gpu.engineStore(NvmlEngine::Jpeg));
        QVERIFY(!gpu.engineStore(0x3));
        QVERIFY(gpu.rxStore() && gpu.txStore());

        NvmlSample s;
        s.pci = "0000:01:00.0";
        s.t_ns = kInterval;
        s.haveReasons = true;
        s.reasons = NvmlReason::SwPowerCap | NvmlReason::HwThermal;
        s.pstate = 2;
        s.rxBytesPerSec = 3e6;
        s.txBytesPerSec = 1e6;
        s.fanPercent = {30, 40};
        s.encoderPercent = 20;
        s.decoderPercent = 70;
        s.haveProcesses = true;
        s.processes = {{4242, 5, 2, 0, 70, 0, 0, {}}};
        gpu.addNvml(s, kInterval);
        s.t_ns = 2 * kInterval;
        s.reasons = NvmlReason::SwPowerCap;
        s.fanPercent.clear();       // fans come only every fourth time
        s.encoderPercent = 30;
        s.haveProcesses = false;    // and the processes too
        s.processes.clear();
        gpu.addNvml(s, kInterval);

        QCOMPARE(gpu.nvml().pstate, 2);
        QCOMPARE(gpu.rxStore()->tier(0).back().last, 3.0);     // MB/s
        QCOMPARE(gpu.txStore()->tier(0).back().last, 1.0);
        QCOMPARE(gpu.fanStore(1)->tier(0).size(), size_t(1));
        QCOMPARE(gpu.fanStore(1)->tier(0).back().last, 40.0);
        QCOMPARE(gpu.pstateStore()->tier(0).back().last, 2.0);
        QCOMPARE(gpu.reasonStore(NvmlReason::SwPowerCap)->tier(0).back().last, 1.0);
        QCOMPARE(gpu.reasonStore(NvmlReason::HwThermal)->tier(0).back().last, 0.0);
        QCOMPARE(gpu.reasonStore(NvmlReason::GpuIdle)->tier(0).back().last, 0.0);
        QCOMPARE(gpu.reasonActivity(NvmlReason::SwPowerCap).level(2 * kInterval), Activity::Level::On);
        QCOMPARE(gpu.reasonActivity(NvmlReason::HwThermal).level(2 * kInterval), Activity::Level::Afterglow);
        QCOMPARE(gpu.reasonActivity(NvmlReason::GpuIdle).lastActiveNs(), int64_t(-1));
        QVERIFY(!gpu.reasonStore(0x3));     // not a single reason
        QCOMPARE(gpu.engineStore(NvmlEngine::Encoder)->tier(0).back().last, 30.0);
        QCOMPARE(gpu.engineStore(NvmlEngine::Decoder)->tier(0).back().last, 70.0);
        const auto &rows = gpu.videoRanking().rows();
        QCOMPARE(rows.size(), size_t(1));   // kept from the slow reading
        QCOMPARE(rows[0].decoder, 70.0);
        QCOMPARE(rows[0].name, std::string("mpv"));

        // A reading without the player keeps it (VideoRanking); one
        // without video use, or a process that has ended, does not count.
        s.haveProcesses = true;
        s.processes = {{4243, 30, 5, 0, 0, 0, 0, {}}, {9999, 0, 0, 0, 10, 0, 0, {}}};
        s.t_ns = 2 * kInterval;
        gpu.addNvml(s, kInterval);
        QCOMPARE(rows.size(), size_t(1));
        QCOMPARE(rows[0].pid, 4242u);
        // The player ends.
        QVERIFY(QDir(root.filePath(QStringLiteral("proc/4242"))).removeRecursively());
        s.processes.clear();
        s.t_ns = 3 * kInterval;
        gpu.addNvml(s, kInterval);
        QVERIFY(rows.empty());
    }

    void nvmlUnavailable()
    {
        GpuChannel gpu(nvidia(), m_root.path().toStdString());
        gpu.setNvml(GpuChannel::NvmlStatus::Unavailable, "no NVML");
        QCOMPARE(gpu.nvmlInfo(), std::string("no NVML"));
        QCOMPARE(gpu.gpuFans(), 0);
        QVERIFY(!gpu.rxStore());
        QCOMPARE(gpu.nvmlEngines(), 0u);
        QVERIFY(!gpu.engineStore(NvmlEngine::Encoder));
    }

    void readsThePcieLink()
    {
        QDir root(m_root.path());
        QVERIFY(root.mkpath(QStringLiteral("pci")));
        const QString pci = root.filePath(QStringLiteral("pci"));
        writeFile(pci + QStringLiteral("/current_link_speed"), "8.0 GT/s PCIe\n");
        writeFile(pci + QStringLiteral("/current_link_width"), "16\n");
        writeFile(pci + QStringLiteral("/max_link_speed"), "16.0 GT/s PCIe\n");
        writeFile(pci + QStringLiteral("/max_link_width"), "16\n");
        GpuDevice d = nvidia();
        d.pciDir = pci.toStdString();
        GpuChannel gpu(d, m_root.path().toStdString());
        QVERIFY(!gpu.hasLink());
        gpu.sampleLink(kInterval, kInterval);
        QVERIFY(gpu.hasLink());
        QCOMPARE(gpu.link().gen, 3);
        QCOMPARE(gpu.link().maxGen, 4);
        QCOMPARE(gpu.link().width, 16);
        QCOMPARE(gpu.linkStore()->tier(0).back().last, 316.0);

        // Without a PCI directory nothing is read or stored.
        GpuChannel none(nvidia(), m_root.path().toStdString());
        none.sampleLink(kInterval, kInterval);
        QVERIFY(!none.hasLink());
        QVERIFY(none.linkStore()->tier(0).empty());
    }

    void missingHwmonDirectory()
    {
        GpuDevice d = nvidia();
        d.hwmon = m_root.path().toStdString() + "/hwmon9";
        GpuChannel gpu(d, m_root.path().toStdString());
        QVERIFY(!gpu.sensors());
        QVERIFY(!gpu.problem().empty());
    }
};

QTEST_GUILESS_MAIN(TestGpuChannel)
#include "test_gpuchannel.moc"
