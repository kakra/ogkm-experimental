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
        // The order is the severity.
        QVERIFY(EventClass::Failure > EventClass::Fallback);
        QVERIFY(EventClass::Fallback > EventClass::Backoff);
        QVERIFY(EventClass::Backoff > EventClass::Fix);
    }
};

QTEST_GUILESS_MAIN(TestDriverCounters)
#include "test_drivercounters.moc"
