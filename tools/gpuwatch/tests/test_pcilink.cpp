// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "pcilink.h"

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

} // namespace

class TestPciLink : public QObject
{
    Q_OBJECT

private slots:
    void generations()
    {
        QCOMPARE(pcieGeneration("2.5 GT/s PCIe"), 1);
        QCOMPARE(pcieGeneration("5.0 GT/s PCIe"), 2);
        QCOMPARE(pcieGeneration("8.0 GT/s PCIe"), 3);
        QCOMPARE(pcieGeneration("16.0 GT/s PCIe"), 4);
        QCOMPARE(pcieGeneration("32.0 GT/s PCIe"), 5);
        QCOMPARE(pcieGeneration("Unknown"), 0);
    }

    void readsSysfs()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString d = dir.path();
        writeFile(d + QStringLiteral("/current_link_speed"), "5.0 GT/s PCIe\n");
        writeFile(d + QStringLiteral("/current_link_width"), "16\n");
        writeFile(d + QStringLiteral("/max_link_speed"), "16.0 GT/s PCIe\n");
        writeFile(d + QStringLiteral("/max_link_width"), "16\n");
        PciLink link;
        QVERIFY(readPciLink(d.toStdString(), link));
        QCOMPARE(link.gen, 2);
        QCOMPARE(link.width, 16);
        QCOMPARE(link.maxGen, 4);
        QCOMPARE(link.maxWidth, 16);

        PciLink none;
        QVERIFY(!readPciLink((d + QStringLiteral("/missing")).toStdString(), none));
    }
};

QTEST_GUILESS_MAIN(TestPciLink)
#include "test_pcilink.moc"
