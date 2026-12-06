// SPDX-License-Identifier: MIT
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "chartwidget.h"
#include "drivercounters.h"
#include "seriesstore.h"
#include "statestrip.h"

// What a state strip shows, offscreen.
class TestStateStrip : public QObject
{
    Q_OBJECT

    static constexpr int64_t kSecond = 1'000'000'000;

private slots:
    // A row of several states (a group of reasons): its text names the
    // states that were active, with their shares; its tooltip puts the
    // group in the colour of the most severe one first.
    void groupedRowNamesItsStates()
    {
        ChartWidget chart;
        SeriesStore limit, brake;
        const int64_t t0 = 100 * kSecond;
        // Four samples per second: the limit on in all, the brake in one.
        for (int i = 0; i < 4; ++i) {
            limit.add(t0 + i * kSecond / 4, 1, kSecond / 4);
            brake.add(t0 + i * kSecond / 4, i == 3 ? 1 : 0, kSecond / 4);
        }
        chart.setNow(t0 + kSecond);
        StateStrip::Row row{QStringLiteral("Power"), &limit, Category::Power, StateStrip::Row::Kind::Share};
        row.parts = {{QStringLiteral("Power limit"), &limit, Category::Power, 1},
                     {QStringLiteral("Power brake"), &brake, Category::Temperature, 2}};
        StateStrip strip(&chart, {row});
        QVERIFY(!strip.isEmpty());
        QCOMPARE(strip.describe(0.1), QStringLiteral("Power: Power limit 100 %, Power brake 100 %"));
        QCOMPARE(strip.describe(0.6), QStringLiteral("Power: Power limit 100 %"));
        // Where the brake was on, the group takes its colour.
        const QString brakeColor = Theme::fromPalette(strip.palette()).color(Category::Temperature).name();
        const QString limitColor = Theme::fromPalette(strip.palette()).color(Category::Power).name();
        QVERIFY(strip.toolTipAt(0.1).startsWith(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\"><tr><td style=\"color:%1\">").arg(brakeColor)));
        QVERIFY(strip.toolTipAt(0.6).startsWith(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\"><tr><td style=\"color:%1\">").arg(limitColor)));
    }

    // Every row stays, with nothing in view or with an empty store, so
    // the strip has its height from the start and keeps it.
    void rowsStayWithNothingInView()
    {
        ChartWidget chart;
        SeriesStore share, events, empty;
        const int64_t t0 = 100 * kSecond;
        for (int i = 0; i < 10; ++i) {
            share.add(t0 + i * kSecond, 0, kSecond);
            events.add(t0 + i * kSecond, 0, kSecond);
        }
        chart.setNow(t0 + 10 * kSecond);
        StateStrip strip(&chart, {{QStringLiteral("share"), &share, Category::Clock, StateStrip::Row::Kind::Share},
                                  {QStringLiteral("events"), &events, Category::Pressure, StateStrip::Row::Kind::Events},
                                  {QStringLiteral("empty"), &empty, Category::Clock, StateStrip::Row::Kind::Share}});
        QVERIFY(!strip.isEmpty());
        // Before it was shown or painted: all three rows.
        const int height = strip.height();
        QCOMPARE(height, 3 * 7);
        QCOMPARE(strip.sizeHint().height(), height);
        QCOMPARE(strip.minimumHeight(), height);
        QCOMPARE(strip.maximumHeight(), height);

        // A share and events come into view and go out of it again: the
        // height does not change.
        share.add(t0 + 10 * kSecond, 0.5, kSecond);
        events.add(t0 + 10 * kSecond, 3, kSecond);
        chart.setNow(t0 + 11 * kSecond);
        strip.grab();
        QCOMPARE(strip.height(), height);
        chart.setNow(t0 + 100000 * kSecond);
        strip.grab();
        QCOMPARE(strip.height(), height);

        // Without rows (no source) the strip is empty.
        StateStrip none(&chart, {});
        QVERIFY(none.isEmpty());
        QCOMPARE(none.height(), 0);
    }

    // A row per counter file that exists, VRAM pressure first; none
    // without the files. Each counter is a part, coloured by its class.
    void eventRowsPerFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto write = [&](const char *name, const QByteArray &data) {
            QFile f(dir.filePath(QString::fromLatin1(name)));
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(data);
        };
        DriverCounters none;
        none.open(dir.path().toStdString());
        QVERIFY(eventRows(none).empty());

        write("vram_pressure", "# event count bytes last_ns now_ns=1\n"
                               "vidmem_alloc_fail 0 0 0\ngem_backoff 0 0 0\ndma_unmap_fail 0 0 0\n");
        DriverCounters vram;
        vram.open(dir.path().toStdString());
        auto rows = eventRows(vram);
        QCOMPARE(rows.size(), size_t(1));
        QCOMPARE(rows[0].name, QStringLiteral("VRAM pressure"));
        QCOMPARE(rows[0].kind, StateStrip::Row::Kind::Events);
        QCOMPARE(rows[0].parts.size(), size_t(3));
        QCOMPARE(rows[0].parts[0].color, Category::EventFailure);
        QCOMPARE(rows[0].parts[1].color, Category::EventBackoff);
        QCOMPARE(rows[0].parts[2].color, Category::EventFallback);
        QVERIFY(rows[0].parts[0].rank > rows[0].parts[2].rank);
        QVERIFY(rows[0].parts[2].rank > rows[0].parts[1].rank);

        write("fix_hits", "# fix count bytes last_ns now_ns=1\nhwmon_read_retry 0 0 0\n");
        DriverCounters both;
        both.open(dir.path().toStdString());
        rows = eventRows(both);
        QCOMPARE(rows.size(), size_t(2));
        QCOMPARE(rows[0].name, QStringLiteral("VRAM pressure"));
        QCOMPARE(rows[1].name, QStringLiteral("Driver fixes"));
        QCOMPARE(rows[1].parts[0].color, Category::FixHits);

        // A bucket with a back-off and a failure is described with both.
        write("vram_pressure", "# event count bytes last_ns now_ns=2\n"
                               "vidmem_alloc_fail 2 0 0\ngem_backoff 30 0 0\ndma_unmap_fail 0 0 0\n");
        both.sample(kSecond, kSecond);
        ChartWidget chart;
        chart.setNow(kSecond);
        StateStrip strip(&chart, eventRows(both));
        QCOMPARE(strip.describe(0.5), QStringLiteral("VRAM pressure: 32 events (vidmem_alloc_fail 2, gem_backoff 30)"));
    }
};

QTEST_MAIN(TestStateStrip)
#include "test_statestrip.moc"
