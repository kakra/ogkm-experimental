// SPDX-License-Identifier: MIT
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

    void parsesVmStat()
    {
        const auto v = parseVmStat("nr_free_pages 1\nworkingset_refault_file 150\npgmajfault 12\n"
                                   "compact_stall 7\nthp_fault_fallback 3\n");
        QCOMPARE(v.refaultFile, uint64_t(150));
        QCOMPARE(v.majorFaults, uint64_t(12));
        QCOMPARE(v.compactStall, uint64_t(7));
        QCOMPARE(v.thpFallback, uint64_t(3));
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
