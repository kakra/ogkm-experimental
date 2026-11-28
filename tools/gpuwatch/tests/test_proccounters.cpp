// SPDX-License-Identifier: MIT
#include <QTemporaryFile>
#include <QTest>

#include "proccounters.h"

namespace {

// As printed by the vram_pressure patch (two of its eight lines).
constexpr const char *kVramPressure =
    "# event count bytes last_ns now_ns=5000000000\n"
    "vidmem_alloc_fail 15594 2147483648 4900000000\n"
    "dma_unmap_fail 3 0 1000\n";

} // namespace

class TestProcCounters : public QObject
{
    Q_OBJECT

private slots:
    void parsesHeaderAndCounters()
    {
        CounterSnapshot s;
        QVERIFY(parseCounterFile(kVramPressure, s));
        QCOMPARE(s.now_ns, int64_t(5000000000));
        QCOMPARE(s.counters.size(), size_t(2));
        QCOMPARE(QString::fromStdString(s.counters[0].name), QStringLiteral("vidmem_alloc_fail"));
        QCOMPARE(s.counters[0].count, uint64_t(15594));
        QCOMPARE(s.counters[0].bytes, uint64_t(2147483648));
        QCOMPARE(s.counters[0].last_ns, uint64_t(4900000000));
        QCOMPARE(QString::fromStdString(s.counters[1].name), QStringLiteral("dma_unmap_fail"));
    }

    void skipsMalformedLines()
    {
        CounterSnapshot s;
        QVERIFY(parseCounterFile("# no time here\n"
                                 "good 1 2 3\n"
                                 "short 1 2\n"
                                 "long 1 2 3 4\n"
                                 "neg -1 2 3\n"
                                 "text a b c\n"
                                 "\n"
                                 "last 4 5 6", s));
        QCOMPARE(s.now_ns, int64_t(0));
        QCOMPARE(s.counters.size(), size_t(2));
        QCOMPARE(QString::fromStdString(s.counters[1].name), QStringLiteral("last"));
    }

    void emptyFileHasNoCounters()
    {
        CounterSnapshot s;
        QVERIFY(!parseCounterFile("", s));
        QVERIFY(!parseCounterFile("# event count bytes last_ns now_ns=1\n", s));
    }

    void diffsGrowth()
    {
        CounterSnapshot a, b;
        parseCounterFile("x 10 1000 1\ny 5 0 1\n", a);
        parseCounterFile("x 13 1600 2\ny 5 0 1\n", b);
        auto d = diffCounters(a, b);
        QCOMPARE(d.size(), size_t(2));
        QCOMPARE(d[0].count, uint64_t(3));
        QCOMPARE(d[0].bytes, uint64_t(600));
        QCOMPARE(d[1].count, uint64_t(0));
    }

    void reloadCountsFromZero()
    {
        CounterSnapshot a, b;
        parseCounterFile("x 10 1000 1\n", a);
        parseCounterFile("x 2 50 1\nnew 7 0 1\n", b);
        auto d = diffCounters(a, b);
        QCOMPARE(d[0].count, uint64_t(2));
        QCOMPARE(d[0].bytes, uint64_t(50));
        QCOMPARE(d[1].count, uint64_t(7));
    }

    void readsFile()
    {
        QTemporaryFile f;
        QVERIFY(f.open());
        f.write(kVramPressure);
        f.flush();

        CounterSnapshot s;
        std::string error;
        QVERIFY(readCounterFile(f.fileName().toStdString(), s, error));
        QVERIFY(error.empty());
        QCOMPARE(s.counters.size(), size_t(2));

        QVERIFY(!readCounterFile("/nonexistent/vram_pressure", s, error));
        QVERIFY(!error.empty());
    }
};

QTEST_GUILESS_MAIN(TestProcCounters)
#include "test_proccounters.moc"
