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
};

QTEST_GUILESS_MAIN(TestDriverCounters)
#include "test_drivercounters.moc"
