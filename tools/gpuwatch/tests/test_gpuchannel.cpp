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
