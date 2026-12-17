// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "memorychannel.h"
#include "memstats.h"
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
        // Without the ogkm series' file, no driver memory.
        QVERIFY(!memory.hasDriverSysmem());
        QVERIFY(memory.poolCached()->tier(0).empty());
    }

    void recordsTheDriverSysmem()
    {
        QTemporaryDir proc;
        QVERIFY(proc.isValid());
        const QString root = proc.path();
        const QString file = root + QStringLiteral("/driver/nvidia/sysmem");
        const double pageMiB = memstats::pagesToMiB(1);
        writeFile(file, "# pool node order pages uncached_limit_pages=65536 used_cached_pages=2048 "
                        "used_wc_pages=512 used_uc_pages=256 reserve_pages=8192 reserve_target_pages=32768 "
                        "arena_pages=1536 arena_used_pages=300 arena_limit_pages=65536\n"
                        "cached 0 0 1024\nuncached 0 0 128\narena_cached 0 9 1024\narena_uncached 0 9 512\n");
        MemoryChannel memory(root.toStdString());
        QVERIFY(memory.hasDriverSysmem());
        memory.sample(kSecond, kSecond);
        QVERIFY(memory.driverSysmem().ok);
        QCOMPARE(memory.driverSysmem().uncachedLimit, uint64_t(65536));
        QCOMPARE(memory.driverCached()->tier(0).back().last, 2048 * pageMiB);
        QCOMPARE(memory.driverWc()->tier(0).back().last, 512 * pageMiB);
        QCOMPARE(memory.driverUc()->tier(0).back().last, 256 * pageMiB);
        QCOMPARE(memory.poolCached()->tier(0).back().last, 1024 * pageMiB);
        QCOMPARE(memory.poolUncached()->tier(0).back().last, 128 * pageMiB);
        QCOMPARE(memory.blockReserve()->tier(0).back().last, 8192 * pageMiB);
        QCOMPARE(memory.arena()->tier(0).back().last, 1536 * pageMiB);
        QCOMPARE(memory.arenaUsed()->tier(0).back().last, 300 * pageMiB);

        // The module unloaded: the file is gone, the values are missing.
        QVERIFY(QFile::remove(file));
        memory.sample(2 * kSecond, kSecond);
        QVERIFY(!memory.driverSysmem().ok);
        QVERIFY(memory.driverCached()->tier(0).back().empty());     // a gap
    }

    // A failed read of vmstat gives no rates and does not become the base
    // of the next ones: no rate wraps around below 0, none jumps from 0.
    void survivesAFailedVmStatRead()
    {
        QTemporaryDir proc;
        QVERIFY(proc.isValid());
        const QString root = proc.path();
        writeFile(root + QStringLiteral("/meminfo"), memInfo(33554432));
        writeFile(root + QStringLiteral("/vmstat"), vmStat(10000, 10000));
        MemoryChannel memory(root.toStdString());
        memory.sample(kSecond, kSecond);
        writeFile(root + QStringLiteral("/vmstat"), vmStat(10100, 10002));
        memory.sample(2 * kSecond, kSecond);
        QCOMPARE(memory.refaults(), 100.0);
        QCOMPARE(memory.compactRate(), 2.0);

        QVERIFY(QFile::remove(root + QStringLiteral("/vmstat")));
        memory.sample(3 * kSecond, kSecond);
        QVERIFY(std::isnan(memory.refaults()));
        QVERIFY(std::isnan(memory.compactRate()));
        QVERIFY(memory.compactStalls()->tier(0).back().empty());

        // Back: rates against the last good reading, two seconds before.
        writeFile(root + QStringLiteral("/vmstat"), vmStat(10300, 10006));
        memory.sample(4 * kSecond, kSecond);
        QCOMPARE(memory.refaults(), 100.0);
        QCOMPARE(memory.compactRate(), 2.0);   // 6 stalls in 3 s of window

        // A counter that went back starts the window anew.
        writeFile(root + QStringLiteral("/vmstat"), vmStat(10400, 5));
        memory.sample(5 * kSecond, kSecond);
        QCOMPARE(memory.compactRate(), 0.0);
        QVERIFY(memory.compactStalls()->tier(0).back().empty());
        writeFile(root + QStringLiteral("/vmstat"), vmStat(10500, 8));
        memory.sample(6 * kSecond, kSecond);
        QCOMPARE(memory.compactRate(), 3.0);
    }

    // Two NUMA nodes: the figures are those of the node worst off, which
    // the sum of both would hide (node 1 below min, node 0 with plenty).
    void showsTheNodeWorstOff()
    {
        QTemporaryDir proc;
        QVERIFY(proc.isValid());
        const QString root = proc.path();
        writeFile(root + QStringLiteral("/meminfo"), memInfo(33554432));
        writeFile(root + QStringLiteral("/vmstat"), vmStat(0, 0));
        writeFile(root + QStringLiteral("/buddyinfo"),
                  "Node 0, zone   Normal   1024    0    0    0    0    0    0    0    0    0   10\n"
                  "Node 1, zone   Normal   1024  512    0    0    0    0    0    0    0    0    0\n");
        writeFile(root + QStringLiteral("/zoneinfo"),
                  "Node 0, zone   Normal\n  pages free     11264\n        min      600\n        low      1500\n"
                  "        high     2000\n"
                  "Node 1, zone   Normal\n  pages free     2048\n        min      600\n        low      1500\n"
                  "        high     2000\n");
        MemoryChannel memory(root.toStdString());
        memory.sample(kSecond, kSecond);
        QCOMPARE(memory.nodeCount(), 2);
        QCOMPARE(memory.node(), 1);
        QCOMPARE(memory.level(), MemoryChannel::Level::Min);     // no block of 32 KiB on node 1
        QCOMPARE(memory.fragmentation(), 100.0);
        QVERIFY(!memory.hugeBlocks());
        QCOMPARE(memory.watermarks().free, uint64_t(2048));
        QCOMPARE(memory.buddy(), (std::vector<uint64_t>{1024, 512, 0, 0, 0, 0, 0, 0, 0, 0, 0}));

        // Node 1 recovers: both Ok, node 1 still the more fragmented.
        writeFile(root + QStringLiteral("/buddyinfo"),
                  "Node 0, zone   Normal   1024    0    0    0    0    0    0    0    0    0   10\n"
                  "Node 1, zone   Normal   1024  512    0    0    0    0    0    0    0    0    4\n");
        writeFile(root + QStringLiteral("/zoneinfo"),
                  "Node 0, zone   Normal\n  pages free     11264\n        min      600\n        low      1500\n"
                  "        high     2000\n"
                  "Node 1, zone   Normal\n  pages free     6144\n        min      600\n        low      1500\n"
                  "        high     2000\n");
        memory.sample(2 * kSecond, kSecond);
        QCOMPARE(memory.level(), MemoryChannel::Level::Ok);
        QCOMPARE(memory.node(), 1);
        QVERIFY(memory.hugeBlocks());
    }
};

QTEST_GUILESS_MAIN(TestMemoryChannel)
#include "test_memorychannel.moc"
