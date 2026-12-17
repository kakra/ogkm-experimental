// SPDX-License-Identifier: MIT
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "memstats.h"

using namespace memstats;

class TestMemStats : public QObject
{
    Q_OBJECT

private slots:
    void parsesMemInfo()
    {
        const auto m = parseMemInfo("MemTotal:       33554432 kB\nMemFree:         2097152 kB\n"
                                    "MemAvailable:   16777216 kB\nBuffers:          1048576 kB\n"
                                    "Cached:         12582912 kB\nSwapCached:        10 kB\n"
                                    "Dirty:              8192 kB\nWriteback:           0 kB\n"
                                    "Shmem:           2097152 kB\nSwapTotal:      33554432 kB\n"
                                    "SwapFree:       23068672 kB\nHugePages_Total:       0\n");
        QCOMPARE(m.total, 32.0);
        QCOMPARE(m.used(), 16.0);
        QCOMPARE(m.cache(), 11.0);      // 12 + 1 - 2
        QCOMPARE(m.swapUsed(), 10.0);
        QCOMPARE(m.free, 2.0);
        QVERIFY(std::abs(m.dirty - 8192.0 / 1048576) < 1e-12);
    }

    void parsesDriverSysmem()
    {
        // Two nodes, several orders; a line that doesn't fit is skipped.
        const auto d = parseDriverSysmem(
            "# pool node order pages uncached_limit_pages=65536 used_cached_pages=1000 used_wc_pages=200 "
            "used_uc_pages=30 reserve_pages=16384 reserve_target_pages=32768 reserve_cma_pages=2048 "
            "arena_pages=2560 arena_used_pages=700 arena_limit_pages=65536\n"
            "cached 0 0 1024\nuncached 0 0 512\ncached 0 4 64\nuncached 0 4 16\n"
            "cached 1 0 8\nuncached 1 9 0\nbogus 0 0 99\ncached x\n"
            "arena_cached 0 9 2048\narena_uncached 0 9 512\n");
        QVERIFY(d.ok);
        QCOMPARE(d.usedCached, uint64_t(1000));
        QCOMPARE(d.usedWc, uint64_t(200));
        QCOMPARE(d.usedUc, uint64_t(30));
        QCOMPARE(d.uncachedLimit, uint64_t(65536));
        QCOMPARE(d.reserve, uint64_t(16384));
        QCOMPARE(d.reserveTarget, uint64_t(32768));
        QCOMPARE(d.reserveCma, uint64_t(2048));
        QCOMPARE(d.arena, uint64_t(2560));
        QCOMPARE(d.arenaUsed, uint64_t(700));
        QCOMPARE(d.arenaLimit, uint64_t(65536));
        // The arena's lines are no pools.
        QCOMPARE(d.poolCached, uint64_t(1024 + 64 + 8));
        QCOMPARE(d.poolUncached, uint64_t(512 + 16));

        // An older header with only the pools, and pool lines without a header.
        const auto old = parseDriverSysmem("# pool node order pages uncached_limit_pages=0\n");
        QVERIFY(old.ok);
        QCOMPARE(old.usedCached + old.usedWc + old.usedUc, uint64_t(0));
        QCOMPARE(old.reserve + old.reserveTarget + old.reserveCma, uint64_t(0));
        QCOMPARE(old.arena + old.arenaUsed + old.arenaLimit, uint64_t(0));
        QCOMPARE(parseDriverSysmem("cached 0 0 4\n").poolCached, uint64_t(4));

        // A missing or empty file.
        QVERIFY(!parseDriverSysmem("").ok);
        QVERIFY(!parseDriverSysmem("# pool node order pages\n").ok);
    }

    void parsesVmStat()
    {
        const auto v = parseVmStat("nr_free_pages 1\nworkingset_refault_file 150\npgmajfault 12\n"
                                   "compact_stall 7\nthp_fault_fallback 3\n");
        QCOMPARE(v.refaultFile, uint64_t(150));
        QCOMPARE(v.majorFaults, uint64_t(12));
        QCOMPARE(v.compactStall, uint64_t(7));
        QCOMPARE(v.thpFallback, uint64_t(3));
        QVERIFY(v.ok);
        // A failed read: empty, or none of the counters.
        QVERIFY(!parseVmStat("").ok);
        QVERIFY(!parseVmStat("nr_free_pages 1\n").ok);
    }

    void countsSwapIns()
    {
        QTemporaryDir dir;
        const QString stat = dir.filePath(QStringLiteral("memory.stat"));
        auto write = [&](const char *text) {
            QFile f(stat);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(text);
        };
        // A cgroup: refaulted anonymous pages and zswap loads.
        write("anon 1\nworkingset_refault_anon 100\nzswpin 50\nworkingset_refault_file 999\n");
        SwapIns cgroup;
        cgroup.setPath(stat.toStdString(), true);
        QVERIFY(std::isnan(cgroup.sample(1'000'000'000)));
        write("anon 1\nworkingset_refault_anon 300\nzswpin 150\nworkingset_refault_file 5000\n");
        QCOMPARE(cgroup.sample(1'500'000'000), 600.0);
        // The system: pswpin instead of the refaults.
        write("pswpin 10\nzswpin 0\nworkingset_refault_anon 70\n");
        SwapIns system;
        system.setPath(stat.toStdString(), false);
        system.sample(1'000'000'000);
        // No time passed: no rate.
        QVERIFY(std::isnan(system.sample(1'000'000'000)));
        write("pswpin 20\nzswpin 5\nworkingset_refault_anon 900\n");
        QCOMPARE(system.sample(2'000'000'000), 15.0);
        // Gone: none.
        QFile::remove(stat);
        QVERIFY(std::isnan(system.sample(3'000'000'000)));
        SwapIns none;
        QVERIFY(std::isnan(none.sample(1)));
    }

    void parsesPerNode()
    {
        const char *buddy = "Node 0, zone      DMA      1      0      0\n"
                            "Node 0, zone   Normal    100     50      2\n"
                            "Node 1, zone   Normal     28      0      1\n";
        const auto nodes = parseBuddyInfoNodes(buddy);
        QCOMPARE(nodes.size(), size_t(2));
        QCOMPARE(nodes.at(0), (std::vector<uint64_t>{100, 50, 2}));
        QCOMPARE(nodes.at(1), (std::vector<uint64_t>{28, 0, 1}));
        QCOMPARE(parseBuddyInfo(buddy), (std::vector<uint64_t>{128, 50, 3}));
        const char *zones = "Node 0, zone   Normal\n  pages free     1200\n        min      600\n"
                            "        low      700\n        high     800\n"
                            "Node 1, zone   Normal\n  pages free     100\n        min      200\n"
                            "        low      300\n        high     400\n";
        const auto marks = parseZoneWatermarksNodes(zones);
        QCOMPARE(marks.size(), size_t(2));
        QCOMPARE(marks.at(1).free, uint64_t(100));
        QCOMPARE(marks.at(1).min, uint64_t(200));
        const Watermarks sum = parseZoneWatermarks(zones);
        QVERIFY(sum.ok);
        QCOMPARE(sum.free, uint64_t(1300));
        QCOMPARE(sum.low, uint64_t(1000));
    }

    void parsesBuddyInfoAndRatesFragmentation()
    {
        const char *text = "Node 0, zone      DMA      1      0      0      0      0      0      0      0      1      1      3 \n"
                           "Node 0, zone   Normal    100     50      0      0      0      0      0      0      0      2      0 \n"
                           "Node 1, zone   Normal     28      0      0      0      0      0      0      0      0      0      1 \n";
        const auto blocks = parseBuddyInfo(text);
        QCOMPARE(blocks.size(), size_t(11));
        QCOMPARE(blocks[0], uint64_t(128));
        QCOMPARE(blocks[1], uint64_t(50));
        QCOMPARE(blocks[9], uint64_t(2));
        QCOMPARE(blocks[10], uint64_t(1));
        // Free pages: 128 + 100 + 2 * 512 + 1024 = 2276, in large blocks 2048.
        QVERIFY(std::abs(fragmentationHealth(blocks) - 100.0 * 2048 / 2276) < 1e-9);
        QVERIFY(parseBuddyInfo(text, "Movable").empty());
        QVERIFY(std::isnan(fragmentationHealth({})));
        // All in small pieces: 0 %.
        QCOMPARE(fragmentationHealth({1000, 500, 10}), 0.0);
    }
    void parsesWatermarksAndCostlyBlocks()
    {
        const auto w = parseZoneWatermarks("Node 0, zone   Normal\n  pages free     5\n        min      62456\n"
                                           "        low      78070\n        high     93684\n"
                                           "Node 0, zone  Movable\n        min      1\n");
        QVERIFY(w.ok);
        QCOMPARE(w.free, uint64_t(5));
        QCOMPARE(w.min, uint64_t(62456));
        QCOMPARE(w.high, uint64_t(93684));
        QVERIFY(!parseZoneWatermarks("", "Normal").ok);
        // Orders 0..3: 10, 4, 2, 1 blocks; from order 3: 8 pages.
        QCOMPARE(freePagesFrom({10, 4, 2, 1}, kCostlyOrder), uint64_t(8));
        QCOMPARE(freePagesFrom({10, 4, 2, 1}, 0), uint64_t(10 + 8 + 8 + 8));
    }
};

QTEST_GUILESS_MAIN(TestMemStats)
#include "test_memstats.moc"
