// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "hwmon.h"

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

QString str(const std::string &s)
{
    return QString::fromStdString(s);
}

} // namespace

class TestHwmon : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_root;
    QString m_gpu;

private slots:
    void initTestCase()
    {
        QVERIFY(m_root.isValid());
        QDir root(m_root.path());
        root.mkpath(QStringLiteral("hwmon0"));
        root.mkpath(QStringLiteral("hwmon3"));
        root.mkpath(QStringLiteral("pci/0000:01:00.0"));
        m_gpu = root.filePath(QStringLiteral("hwmon3"));

        writeFile(root.filePath(QStringLiteral("hwmon0/name")), "k10temp\n");
        writeFile(root.filePath(QStringLiteral("hwmon0/temp1_input")), "50000\n");

        // As registered by the ogkm hwmon patch, in readdir order.
        writeFile(m_gpu + QStringLiteral("/name"), "nvidia\n");
        writeFile(m_gpu + QStringLiteral("/power1_input"), "215340000\n");
        writeFile(m_gpu + QStringLiteral("/power1_average"), "214000000\n");
        writeFile(m_gpu + QStringLiteral("/power1_cap"), "370000000\n");
        writeFile(m_gpu + QStringLiteral("/temp2_input"), "82000\n");
        writeFile(m_gpu + QStringLiteral("/temp2_label"), "mem\n");
        writeFile(m_gpu + QStringLiteral("/temp1_input"), "71000\n");
        writeFile(m_gpu + QStringLiteral("/temp1_label"), "gpu\n");
        writeFile(m_gpu + QStringLiteral("/freq1_input"), "1650000000\n");
        writeFile(m_gpu + QStringLiteral("/freq1_label"), "gpu\n");
        writeFile(m_gpu + QStringLiteral("/fan1_input"), "1830\n");
        writeFile(m_gpu + QStringLiteral("/fan2_input"), "");     // no data
        writeFile(m_gpu + QStringLiteral("/gpu_busy_percent"), "97\n");
        writeFile(m_gpu + QStringLiteral("/mem_info_vram_used"), "12348030976\n");
        writeFile(m_gpu + QStringLiteral("/uevent"), "");
        writeFile(m_gpu + QStringLiteral("/power1_cap_max"), "400000000\n");  // not a value attr
        QVERIFY(QFile::link(root.filePath(QStringLiteral("pci/0000:01:00.0")),
                            m_gpu + QStringLiteral("/device")));
    }

    void findsDevicesByName()
    {
        auto dirs = HwmonDevice::find(m_root.path().toStdString(), "nvidia");
        QCOMPARE(dirs.size(), size_t(1));
        QCOMPARE(str(dirs[0]), m_gpu);
        QVERIFY(HwmonDevice::find(m_root.path().toStdString(), "amdgpu").empty());
    }

    void listsSensorsGroupedByType()
    {
        HwmonDevice dev;
        std::string error;
        QVERIFY(dev.open(m_gpu.toStdString(), error));
        QCOMPARE(str(dev.device()), QStringLiteral("0000:01:00.0"));

        QStringList files;
        for (const auto &s : dev.sensors())
            files << str(s.file);
        QCOMPARE(files, (QStringList{"temp1_input", "temp2_input", "power1_input",
                                     "power1_average", "power1_cap", "fan1_input",
                                     "fan2_input", "freq1_input", "gpu_busy_percent",
                                     "mem_info_vram_used"}));

        const auto &t2 = dev.sensors()[1];
        QCOMPARE(str(t2.type), QStringLiteral("temp"));
        QCOMPARE(t2.channel, 2);
        QCOMPARE(str(t2.label), QStringLiteral("mem"));
        QCOMPARE(str(dev.sensors()[5].label), QStringLiteral("fan1"));
        QCOMPARE(str(dev.sensors()[9].type), QStringLiteral("vram"));
        QCOMPARE(str(dev.sensors()[9].label), QStringLiteral("used"));
    }

    void readsScaledValues()
    {
        HwmonDevice dev;
        std::string error;
        QVERIFY(dev.open(m_gpu.toStdString(), error));
        std::vector<double> v;
        dev.read(v);
        QCOMPARE(v.size(), size_t(10));
        QCOMPARE(v[0], 71.0);                 // °C
        QCOMPARE(v[2], 215.34);               // W
        QCOMPARE(v[4], 370.0);
        QCOMPARE(v[5], 1830.0);               // RPM
        QVERIFY(std::isnan(v[6]));            // empty read is a gap
        QCOMPARE(v[7], 1650.0);               // MHz
        QCOMPARE(v[8], 97.0);                 // %
        QCOMPARE(v[9], 11.5);                 // GiB
    }

    void rereadsChangedValues()
    {
        HwmonDevice dev;
        std::string error;
        QVERIFY(dev.open(m_gpu.toStdString(), error));
        writeFile(m_gpu + QStringLiteral("/temp1_input"), "73500\n");
        std::vector<double> v;
        dev.read(v);
        QCOMPARE(v[0], 73.5);
    }

    void failsWithoutSensors()
    {
        HwmonDevice dev;
        std::string error;
        QVERIFY(!dev.open(m_root.path().toStdString() + "/pci", error));
        QVERIFY(!error.empty());
        QVERIFY(!dev.isOpen());
    }
};

QTEST_GUILESS_MAIN(TestHwmon)
#include "test_hwmon.moc"
