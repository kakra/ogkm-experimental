// SPDX-License-Identifier: MIT
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "drivercounters.h"

namespace {

constexpr int64_t kInterval = 250'000'000LL;

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

} // namespace

class TestDriverCounters : public QObject
{
    Q_OBJECT

private slots:
    void sumsTheEvents()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString fix = dir.filePath(QStringLiteral("fix_hits"));
        writeFile(fix, "# fix count bytes last_ns now_ns=100\na 5 0 0\nb 1 0 0\n");
        // vram_pressure is missing: left out.
        DriverCounters counters;
        counters.open(dir.path().toStdString());
        QCOMPARE(counters.counters().size(), size_t(1));
        const DriverCounters::Counter &c = *counters.counters().front();
        QCOMPARE(c.name, std::string("fix_hits"));

        writeFile(fix, "# fix count bytes last_ns now_ns=200\na 7 0 0\nb 2 0 0\n");
        counters.sample(kInterval, kInterval);
        QVERIFY(c.ok);
        QCOMPARE(c.store.tier(0).back().last, 3.0);
        QCOMPARE(c.activity.level(kInterval), Activity::Level::On);

        QFile::remove(fix);
        counters.sample(2 * kInterval, kInterval);
        QVERIFY(!c.ok);
    }

    void keepsEachCounter()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString fix = dir.filePath(QStringLiteral("fix_hits"));
        writeFile(fix, "# fix count bytes last_ns now_ns=100\na 5 0 40\nb 1 4096 50\n");
        DriverCounters counters;
        counters.open(dir.path().toStdString());
        QCOMPARE(counters.counters().size(), size_t(1));
        const DriverCounters::Counter &c = *counters.counters().front();
        QCOMPARE(c.entries.size(), size_t(2));
        const DriverCounters::Entry *a = c.entry("a");
        const DriverCounters::Entry *b = c.entry("b");
        QVERIFY(a && b);
        QCOMPARE(a->count, uint64_t(5));
        QCOMPARE(b->bytes, uint64_t(4096));
        QCOMPARE(b->last_ns, uint64_t(50));

        // b grows, a stays; c is new and counts from zero.
        writeFile(fix, "# fix count bytes last_ns now_ns=200\na 5 0 40\nb 3 8192 150\nc 2 0 160\n");
        counters.sample(kInterval, kInterval);
        QCOMPARE(c.entries.size(), size_t(3));
        QCOMPARE(a->store.tier(0).back().last, 0.0);
        QCOMPARE(b->store.tier(0).back().last, 2.0);
        QCOMPARE(b->count, uint64_t(3));
        QCOMPARE(b->last_ns, uint64_t(150));
        const DriverCounters::Entry *n = c.entry("c");
        QVERIFY(n);
        QCOMPARE(n->store.tier(0).back().last, 2.0);
        QCOMPARE(c.store.tier(0).back().last, 4.0);

        // A failed read leaves a gap in every counter.
        QFile::remove(fix);
        counters.sample(2 * kInterval, kInterval);
        QVERIFY(a->store.tier(0).back().empty());
    }

    void classifiesTheEvents()
    {
        QCOMPARE(eventClass("fix_hits", "hwmon_read_retry"), EventClass::Fix);
        QCOMPARE(eventClass("fix_hits", "dma_map_fail"), EventClass::Fix);
        for (const char *name : {"vidmem_alloc_fail", "dma_map_fail", "gem_alloc_fail"})
            QCOMPARE(eventClass("vram_pressure", name), EventClass::Failure);
        for (const char *name : {"sysmem_page_retry", "gem_sysmem_fallback", "gem_no_compression", "dma_unmap_fail",
                                 "dma_unmap_unregistered", "something_new"})
            QCOMPARE(eventClass("vram_pressure", name), EventClass::Fallback);
        QCOMPARE(eventClass("vram_pressure", "gem_backoff"), EventClass::Backoff);
        // Whole pageblocks taken, also from the reserve: no pressure; left
        // to single pages: a fallback.
        QCOMPARE(eventClass("vram_pressure", "sysmem_block"), EventClass::Info);
        QCOMPARE(eventClass("vram_pressure", "sysmem_block_reserve"), EventClass::Info);
        QCOMPARE(eventClass("vram_pressure", "sysmem_block_cma"), EventClass::Info);
        QCOMPARE(eventClass("vram_pressure", "sysmem_block_fallback"), EventClass::Fallback);
        // A tail of one to two pageblocks the reserve has no buddy pair
        // for: no shortage of the reserve, so no pressure.
        QCOMPARE(eventClass("vram_pressure", "sysmem_block_tail"), EventClass::Info);
        // Idle page pools given back to the kernel: housekeeping, no pressure.
        QCOMPARE(eventClass("vram_pressure", "page_pool_trim"), EventClass::Info);
        // Small allocations served from the arena and the blocks it adds:
        // no pressure; left to single pages: a fallback.
        QCOMPARE(eventClass("vram_pressure", "sysmem_arena"), EventClass::Info);
        QCOMPARE(eventClass("vram_pressure", "sysmem_arena_block"), EventClass::Info);
        QCOMPARE(eventClass("vram_pressure", "sysmem_arena_fallback"), EventClass::Fallback);
        // The order is the severity.
        QVERIFY(EventClass::Failure > EventClass::Fallback);
        QVERIFY(EventClass::Fallback > EventClass::Backoff);
        QVERIFY(EventClass::Backoff > EventClass::Fix);
        QVERIFY(EventClass::Fix > EventClass::Info);
    }

    // Info events count in their own counter only, not in the file's sum
    // and activity.
    void leavesInfoOutOfTheSum()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString vram = dir.filePath(QStringLiteral("vram_pressure"));
        writeFile(vram, "# event count bytes last_ns now_ns=100\nsysmem_block 0 0 0\nsysmem_block_fallback 0 0 0\n");
        DriverCounters counters;
        counters.open(dir.path().toStdString());
        QCOMPARE(counters.counters().size(), size_t(1));
        const DriverCounters::Counter &c = *counters.counters().front();

        writeFile(vram, "# event count bytes last_ns now_ns=200\nsysmem_block 40 0 150\nsysmem_block_fallback 0 0 0\n");
        counters.sample(kInterval, kInterval);
        QCOMPARE(c.entry("sysmem_block")->store.tier(0).back().last, 40.0);
        QCOMPARE(c.entry("sysmem_block")->count, uint64_t(40));
        QCOMPARE(c.store.tier(0).back().last, 0.0);
        QCOMPARE(c.activity.level(kInterval), Activity::Level::Off);

        writeFile(vram, "# event count bytes last_ns now_ns=300\nsysmem_block 50 0 250\nsysmem_block_fallback 2 0 250\n");
        counters.sample(2 * kInterval, kInterval);
        QCOMPARE(c.store.tier(0).back().last, 2.0);
        QCOMPARE(c.activity.level(2 * kInterval), Activity::Level::On);
    }
};

QTEST_GUILESS_MAIN(TestDriverCounters)
#include "test_drivercounters.moc"
