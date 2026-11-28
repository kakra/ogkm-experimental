// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "gpuinfo.h"

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}

} // namespace

class TestGpuInfo : public QObject
{
    Q_OBJECT

private slots:
    void parsesProcfs()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QDir(dir.path()).mkpath(QStringLiteral("gpus/0000:01:00.0"));
        writeFile(dir.path() + QStringLiteral("/gpus/0000:01:00.0/information"),
                  "Model: \t\t NVIDIA GeForce RTX 3080 Ti\nIRQ:   \t\t 174\n"
                  "Video BIOS: \t 94.02.71.40.4c\nBus Type: \t PCIe\nDevice Minor: \t 0\n");
        writeFile(dir.path() + QStringLiteral("/version"),
                  "NVRM version: NVIDIA UNIX Open Kernel Module for x86_64  620.73.04  "
                  "Release Build  (builder@host)  Fri Nov 27 04:21:45 CET 2026\n");
        GpuInfo info;
        QVERIFY(readGpuInfo(dir.path().toStdString(), "0000:01:00.0", info));
        QCOMPARE(QString::fromStdString(info.model), QStringLiteral("NVIDIA GeForce RTX 3080 Ti"));
        QCOMPARE(QString::fromStdString(info.vbios), QStringLiteral("94.02.71.40.4c"));
        QCOMPARE(info.minor, 0);
        QCOMPARE(QString::fromStdString(readDriverVersion(dir.path().toStdString())),
                 QStringLiteral("620.73.04"));
        QCOMPARE(QString::fromStdString(shortModelName(info.model)),
                 QStringLiteral("GeForce RTX 3080 Ti"));
        GpuInfo none;
        QVERIFY(!readGpuInfo(dir.path().toStdString(), "0000:02:00.0", none));
    }
};

QTEST_GUILESS_MAIN(TestGpuInfo)
#include "test_gpuinfo.moc"
