// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "gpudevices.h"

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

class TestGpuDevices : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_root;

    // A PCI device with its driver, as sysfs shows it.
    void addPci(const QString &pci, const QByteArray &vendor, const QByteArray &device, const QString &driver)
    {
        QDir root(m_root.path());
        const QString dir = QStringLiteral("devices/pci0000:00/") + pci;
        QVERIFY(root.mkpath(dir));
        QVERIFY(root.mkpath(QStringLiteral("bus/pci/drivers/") + driver));
        writeFile(root.filePath(dir + QStringLiteral("/vendor")), vendor + '\n');
        writeFile(root.filePath(dir + QStringLiteral("/device")), device + '\n');
        QVERIFY(QFile::link(root.filePath(QStringLiteral("bus/pci/drivers/") + driver),
                            root.filePath(dir + QStringLiteral("/driver"))));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_root.isValid());
        QDir root(m_root.path());
        root.mkpath(QStringLiteral("class/drm"));
        root.mkpath(QStringLiteral("class/hwmon"));

        // Intel iGPU with a card and its connectors.
        addPci(QStringLiteral("0000:00:02.0"), "0x8086", "0x3e92", QStringLiteral("i915"));
        QVERIFY(root.mkpath(QStringLiteral("devices/pci0000:00/0000:00:02.0/drm/card0")));
        QVERIFY(QFile::link(root.filePath(QStringLiteral("devices/pci0000:00/0000:00:02.0/drm/card0")),
                            root.filePath(QStringLiteral("class/drm/card0"))));
        QVERIFY(QFile::link(root.filePath(QStringLiteral("devices/pci0000:00/0000:00:02.0")),
                            root.filePath(QStringLiteral("devices/pci0000:00/0000:00:02.0/drm/card0/device"))));
        QVERIFY(root.mkpath(QStringLiteral("class/drm/card0-DP-1")));
        QVERIFY(root.mkpath(QStringLiteral("class/drm/renderD128")));

        // NVIDIA dGPU without a card (no nvidia-drm), with the ogkm hwmon.
        addPci(QStringLiteral("0000:01:00.0"), "0x10de", "0x2208", QStringLiteral("nvidia"));
        QVERIFY(root.mkpath(QStringLiteral("class/hwmon/hwmon4")));
        writeFile(root.filePath(QStringLiteral("class/hwmon/hwmon4/name")), "nvidia\n");
        QVERIFY(QFile::link(root.filePath(QStringLiteral("devices/pci0000:00/0000:01:00.0")),
                            root.filePath(QStringLiteral("class/hwmon/hwmon4/device"))));

        // Not supported: a card of another driver on a discrete slot.
        addPci(QStringLiteral("0000:02:00.0"), "0x1234", "0x1111", QStringLiteral("bochs-drm"));
        QVERIFY(root.mkpath(QStringLiteral("class/drm/card1")));
        QVERIFY(QFile::link(root.filePath(QStringLiteral("devices/pci0000:00/0000:02:00.0")),
                            root.filePath(QStringLiteral("class/drm/card1/device"))));

        writeFile(root.filePath(QStringLiteral("pci.ids")),
                  "# comment\n"
                  "1002  Advanced Micro Devices, Inc. [AMD/ATI]\n"
                  "\t163f  VanGogh [AMD Custom GPU 0405]\n"
                  "\t7590  Navi 44 [Radeon RX 9060 XT]\n"
                  "10de  NVIDIA Corporation\n"
                  "\t2208  GA102 [GeForce RTX 3080 Ti]\n"
                  "8086  Intel Corporation\n"
                  "\t3e91  CoffeeLake-S GT2 [UHD Graphics 630]\n"
                  "\t\t1028 0001  Some subsystem\n"
                  "\t3e92  CoffeeLake-S GT2 [UHD Graphics 630]\n"
                  "\t3e93  CoffeeLake-S GT1\n"
                  "8087  Intel Corporation\n");
    }

    void names()
    {
        const std::string ids = QDir(m_root.path()).filePath(QStringLiteral("pci.ids")).toStdString();
        QCOMPARE(str(pciDeviceName(ids, 0x8086, 0x3e92)), QStringLiteral("Intel UHD Graphics 630"));
        QCOMPARE(str(pciDeviceName(ids, 0x8086, 0x3e93)), QStringLiteral("Intel CoffeeLake-S GT1"));
        QCOMPARE(str(pciDeviceName(ids, 0x10de, 0x2208)), QStringLiteral("NVIDIA GeForce RTX 3080 Ti"));
        QCOMPARE(str(pciDeviceName(ids, 0x8086, 0x9999)), QString());
        QCOMPARE(str(pciDeviceName(ids, 0x1002, 0x7590)), QStringLiteral("AMD Radeon RX 9060 XT"));
        // The Steam Deck's name has the vendor in it already.
        QCOMPARE(str(pciDeviceName(ids, 0x1002, 0x163f)), QStringLiteral("AMD Custom GPU 0405"));
        QCOMPARE(str(pciDeviceName(ids, 0x1002, 0x1234)), QString());
        QCOMPARE(str(pciDeviceName(ids + "-missing", 0x8086, 0x3e92)), QString());
    }

    void find()
    {
        QDir root(m_root.path());
        const auto gpus = findGpus(m_root.path().toStdString(), root.filePath(QStringLiteral("pci.ids")).toStdString());
        QCOMPARE(gpus.size(), size_t(3));

        // Supported discrete first, then the iGPU, the unsupported last.
        QCOMPARE(str(gpus[0].pci), QStringLiteral("0000:01:00.0"));
        QCOMPARE(str(gpus[0].driver), QStringLiteral("nvidia"));
        QVERIFY(gpus[0].card.empty());
        QCOMPARE(str(gpus[0].hwmon), root.filePath(QStringLiteral("class/hwmon/hwmon4")));
        QCOMPARE(str(gpus[0].name), QStringLiteral("NVIDIA GeForce RTX 3080 Ti"));
        QVERIFY(!gpus[0].integrated);

        QCOMPARE(str(gpus[1].pci), QStringLiteral("0000:00:02.0"));
        QCOMPARE(str(gpus[1].driver), QStringLiteral("i915"));
        QCOMPARE(str(gpus[1].card), root.filePath(QStringLiteral("class/drm/card0")));
        QCOMPARE(gpus[1].vendor, 0x8086u);
        QCOMPARE(gpus[1].device, 0x3e92u);
        QVERIFY(gpus[1].integrated);
        QVERIFY(gpus[1].hwmon.empty());
        QCOMPARE(str(gpus[1].name), QStringLiteral("Intel UHD Graphics 630"));

        QCOMPARE(str(gpus[2].driver), QStringLiteral("bochs-drm"));
        QVERIFY(!gpus[2].supported());
    }

    // AMD's iGPUs are not on the root bus: gpu_metrics tells.
    void findsAnAmdApu()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir root(tmp.path());
        int card = 0;
        auto add = [&](const QString &pci, const char *device, int format) {
            const QString dir = QStringLiteral("devices/pci0000:00/0000:00:08.1/") + pci;
            QVERIFY(root.mkpath(dir));
            QVERIFY(root.mkpath(QStringLiteral("bus/pci/drivers/amdgpu")));
            writeFile(root.filePath(dir + QStringLiteral("/vendor")), "0x1002\n");
            writeFile(root.filePath(dir + QStringLiteral("/device")), QByteArray(device) + '\n');
            QVERIFY(QFile::link(root.filePath(QStringLiteral("bus/pci/drivers/amdgpu")),
                                root.filePath(dir + QStringLiteral("/driver"))));
            if (format) {
                // Format 1.3 or 2.4, the fields left empty.
                QByteArray table(format == 1 ? 120 : 168, '\xff');
                table[0] = char(table.size());
                table[1] = 0;
                table[2] = char(format);
                table[3] = char(format == 1 ? 3 : 4);
                writeFile(root.filePath(dir + QStringLiteral("/gpu_metrics")), table);
            }
            const QString name = QStringLiteral("class/drm/card%1").arg(card++);
            QVERIFY(root.mkpath(name));
            QVERIFY(QFile::link(root.filePath(dir), root.filePath(name + QStringLiteral("/device"))));
        };
        add(QStringLiteral("0000:04:00.0"), "0x163f", 2);  // the Steam Deck's APU
        add(QStringLiteral("0000:03:00.0"), "0x7590", 1);  // an RX 9060 XT
        add(QStringLiteral("0000:00:01.0"), "0x6798", 0);  // without the table: by its bus

        const auto gpus = findGpus(tmp.path().toStdString(), "/nonexistent");
        QCOMPARE(gpus.size(), size_t(3));
        QCOMPARE(str(gpus[0].pci), QStringLiteral("0000:03:00.0"));
        QVERIFY(!gpus[0].integrated);
        QCOMPARE(str(gpus[1].pci), QStringLiteral("0000:00:01.0"));
        QVERIFY(gpus[1].integrated);
        QCOMPARE(str(gpus[2].pci), QStringLiteral("0000:04:00.0"));
        QVERIFY(gpus[2].integrated);
    }
};

QTEST_GUILESS_MAIN(TestGpuDevices)
#include "test_gpudevices.moc"
