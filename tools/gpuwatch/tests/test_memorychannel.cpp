// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "memorychannel.h"
#include "seriesstore.h"

namespace {

constexpr int64_t kSecond = 1'000'000'000LL;

void writeFile(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

QByteArray memInfo(int swapFreeKb)
{
    return "MemTotal:       33554432 kB\nMemFree:         2097152 kB\n"
           "MemAvailable:   16777216 kB\nBuffers:          1048576 kB\n"
           "Cached:         12582912 kB\nDirty:              1024 kB\n"
           "Writeback:          1024 kB\nShmem:           2097152 kB\n"
           "SwapTotal:      33554432 kB\nSwapFree:       "
           + QByteArray::number(swapFreeKb) + " kB\n";
}

QByteArray vmStat(int refaults, int compact)
{
    return "workingset_refault_file " + QByteArray::number(refaults) + "\npgmajfault 0\ncompact_stall "
           + QByteArray::number(compact) + "\nthp_fault_fallback 0\n";
}

} // namespace

class TestMemoryChannel : public QObject
{
    Q_OBJECT

private slots:
    void recordsTheMemory()
    {
        QTemporaryDir proc;
        QVERIFY(proc.isValid());
        const QString root = proc.path();
        writeFile(root + QStringLiteral("/meminfo"), memInfo(33554432));
        writeFile(root + QStringLiteral("/vmstat"), vmStat(100, 5));
        // Free blocks of orders 0..10: half the free pages in 4 MiB blocks.
        writeFile(root + QStringLiteral("/buddyinfo"),
                  "Node 0, zone   Normal   1024    0    0    0    0    0    0    0    0    0    1\n");
        writeFile(root + QStringLiteral("/pressure/memory"),
                  "some avg10=0.00 avg60=0.00 avg300=0.00 total=0\n"
                  "full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");

        // The Normal zone's free pages between min and low: kswapd's range.
        writeFile(root + QStringLiteral("/zoneinfo"),
                  "Node 0, zone      DMA\n  pages free     100\n        min      30\n        low      37\n"
                  "Node 0, zone   Normal\n  pages free     1200\n        min      600\n        low      1500\n"
                  "        high     2000\n");
        MemoryChannel memory(root.toStdString());
        memory.sample(kSecond, kSecond);
        QVERIFY(memory.hugeBlocks());
        QCOMPARE(memory.costlyFreePages(), uint64_t(1024));
        QCOMPARE(memory.watermarks().low, uint64_t(1500));
        QCOMPARE(memory.level(), MemoryChannel::Level::Low);
        QCOMPARE(memory.info().total, 32.0);
        QCOMPARE(memory.info().used(), 16.0);
        QVERIFY(std::isnan(memory.refaults()));     // a rate needs two readings
        QCOMPARE(memory.fragmentation(), 50.0);
        QVERIFY(!memory.swapGrows());

        // A second later: 200 refaults, 2 compaction stalls, 1 GiB more
        // swap, a quarter of the time some task stalled on memory.
        writeFile(root + QStringLiteral("/meminfo"), memInfo(33554432 - 1048576));
        writeFile(root + QStringLiteral("/vmstat"), vmStat(300, 7));
        writeFile(root + QStringLiteral("/pressure/memory"),
                  "some avg10=0.00 avg60=0.00 avg300=0.00 total=250000\n"
                  "full avg10=0.00 avg60=0.00 avg300=0.00 total=0\n");
        memory.sample(2 * kSecond, kSecond);
        QCOMPARE(memory.refaults(), 200.0);
        QCOMPARE(memory.compactRate(), 2.0);
        QVERIFY(memory.swapGrows());
        QVERIFY(std::abs(memory.pressure().some - 0.25) < 1e-9);

        QCOMPARE(memory.used()->tier(0).back().last, 16.0);
        QCOMPARE(memory.swap()->tier(0).back().last, 1.0);
        QCOMPARE(memory.dirty()->tier(0).back().last, 2.0);     // MiB
        QCOMPARE(memory.refaultStore()->tier(0).back().last, 200.0);
        QCOMPARE(memory.compactStalls()->tier(0).back().last, 2.0);
        QCOMPARE(memory.fragmentationStore()->tier(0).back().last, 50.0);
        QVERIFY(std::abs(memory.pressureSome()->tier(0).back().last - 25.0) < 1e-6);

        // No block of 32 KiB or more left, however much is free.
        writeFile(root + QStringLiteral("/buddyinfo"),
                  "Node 0, zone   Normal   1024  512  256    0    0    0    0    0    0    0    0\n");
        memory.sample(3 * kSecond, kSecond);
        QCOMPARE(memory.fragmentation(), 100.0);
        QVERIFY(!memory.hugeBlocks());
        QCOMPARE(memory.level(), MemoryChannel::Level::Min);
    }
};

QTEST_GUILESS_MAIN(TestMemoryChannel)
#include "test_memorychannel.moc"
