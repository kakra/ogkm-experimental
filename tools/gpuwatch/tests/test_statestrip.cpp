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
        StateStrip::Row row{QStringLiteral("Power"), &limit, Category::GpuPower, StateStrip::Row::Kind::Share};
        row.parts = {{QStringLiteral("Power limit"), &limit, Category::GpuPower, 1},
                     {QStringLiteral("Power brake"), &brake, Category::GpuTemp, 2}};
        StateStrip strip(&chart, {row});
        QVERIFY(!strip.isEmpty());
        QCOMPARE(strip.describe(0.1), QStringLiteral("Power: Power limit 100 %, Power brake 100 %"));
        QCOMPARE(strip.describe(0.6), QStringLiteral("Power: Power limit 100 %"));
        // Where the brake was on, the group takes its colour.
        const QString brakeColor = Theme::fromPalette(strip.palette()).color(Category::GpuTemp).name();
        const QString limitColor = Theme::fromPalette(strip.palette()).color(Category::GpuPower).name();
        QVERIFY(strip.toolTipAt(0.1).startsWith(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\"><tr><td style=\"color:%1\">").arg(brakeColor)));
        QVERIFY(strip.toolTipAt(0.6).startsWith(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\"><tr><td style=\"color:%1\">").arg(limitColor)));
    }

    // The summary of a range: shares, the most severe state of a group,
    // the range of P-states and the events of each counter.
    void summarizesARange()
    {
        ChartWidget chart;
        SeriesStore limit, brake, pstate, events, retry, fail;
        const int64_t t0 = 100 * kSecond;
        // 20 s at one sample per second.
        for (int i = 1; i <= 20; ++i) {
            const int64_t t = t0 + i * kSecond;
            limit.add(t, i > 10 ? 1 : 0, kSecond);
            brake.add(t, i == 15 ? 1 : 0, kSecond);
            pstate.add(t, i > 15 ? 0 : 2, kSecond);
            retry.add(t, i == 12 ? 2 : 0, kSecond);
            fail.add(t, i == 18 ? 1 : 0, kSecond);
            events.add(t, (i == 12 ? 2 : 0) + (i == 18 ? 1 : 0), kSecond);
        }
        chart.setNow(t0 + 20 * kSecond);
        StateStrip::Row power{QStringLiteral("Power"), &limit, Category::GpuPower, StateStrip::Row::Kind::Share};
        power.parts = {{QStringLiteral("Power limit"), &limit, Category::GpuPower, 1},
                       {QStringLiteral("Power brake"), &brake, Category::GpuTemp, 2}};
        StateStrip::Row ev{QStringLiteral("VRAM pressure"), &events, Category::Pressure, StateStrip::Row::Kind::Events};
        ev.parts = {{QStringLiteral("sysmem_page_retry"), &retry, Category::EventFallback, 2},
                    {QStringLiteral("vidmem_alloc_fail"), &fail, Category::EventFailure, 3}};
        StateStrip strip(&chart, {power, {QStringLiteral("P-state"), &pstate, Category::GpuClock, StateStrip::Row::Kind::PState}, ev});

        auto text = [](const std::vector<StateStrip::SummaryLine> &lines) {
            QStringList out;
            for (const auto &l : lines)
                out << QStringLiteral("%1%2=%3").arg(l.part ? QStringLiteral("  ") : QString(), l.name, l.value);
            return out.join(QLatin1Char('|'));
        };
        // The last 10 s: samples 11..20.
        QCOMPARE(text(strip.summary(10, 0)),
                 QStringLiteral("Power=100 %|  Power limit=100 %|  Power brake=10 %|P-state=P0–P2, avg 1.0"
                                "|VRAM pressure=3 events|  sysmem_page_retry=2|  vidmem_alloc_fail=1"));
        // The group and the events take the colour of their most severe part.
        const auto lines = strip.summary(10, 0);
        QCOMPARE(lines[0].color, Category::GpuTemp);
        QCOMPARE(lines[4].color, Category::EventFailure);
        // The first 10 s: nothing active, P2 throughout.
        QCOMPARE(text(strip.summary(20, 10)), QStringLiteral("Power=0 %|P-state=P2|VRAM pressure=0 events"));
        QVERIFY(!strip.summary(20, 10)[0].active);
        // Before the data: no values.
        QCOMPARE(text(strip.summary(500, 400)), QStringLiteral("Power=–|P-state=–|VRAM pressure=–"));
    }

    // An Events row whose parts are kept elsewhere and grow while the
    // strip shows them (the nodes of PipeWire with xruns): a part added
    // after the strip was made is named and coloured as its own.
    void growingPartsOfAnEventRow()
    {
        ChartWidget chart;
        SeriesStore total, device, game;
        const int64_t t0 = 100 * kSecond;
        for (int i = 1; i <= 10; ++i) {
            const int64_t t = t0 + i * kSecond;
            total.add(t, (i == 4 ? 1 : 0) + (i == 8 ? 2 : 0), kSecond);
            game.add(t, i == 4 ? 1 : 0, kSecond);
        }
        chart.setNow(t0 + 10 * kSecond);
        std::vector<StateStrip::Part> parts = {{QStringLiteral("Game"), &game, Category::EventFallback, 0}};
        StateStrip::Row row{QStringLiteral("Xruns"), &total, Category::EventFallback, StateStrip::Row::Kind::Events};
        row.source = &parts;
        StateStrip strip(&chart, {row});
        QCOMPARE(strip.describe(6.5), QStringLiteral("Xruns: 1 event (Game 1)"));

        // The device's xruns came later, with their own store from then.
        for (int i = 1; i <= 10; ++i)
            device.add(t0 + i * kSecond, i == 8 ? 2 : 0, kSecond);
        parts.push_back({QStringLiteral("Device (driver)"), &device, Category::EventFailure, 1});
        QCOMPARE(strip.describe(2.5), QStringLiteral("Xruns: 2 events (Device (driver) 2)"));
        const auto lines = strip.summary(10, 0);
        QCOMPARE(lines.size(), size_t(3));
        QCOMPARE(lines[0].value, QStringLiteral("3 events"));
        // The driver's xruns are the more severe.
        QCOMPARE(lines[0].color, Category::EventFailure);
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
        StateStrip strip(&chart, {{QStringLiteral("share"), &share, Category::GpuClock, StateStrip::Row::Kind::Share},
                                  {QStringLiteral("events"), &events, Category::Pressure, StateStrip::Row::Kind::Events},
                                  {QStringLiteral("empty"), &empty, Category::GpuClock, StateStrip::Row::Kind::Share}});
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

        // sysmem_block is no pressure: not a part.
        write("vram_pressure", "# event count bytes last_ns now_ns=1\n"
                               "vidmem_alloc_fail 0 0 0\ngem_backoff 0 0 0\nsysmem_block 0 0 0\ndma_unmap_fail 0 0 0\n");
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
        // The sysmem_block events neither count nor show.
        write("vram_pressure", "# event count bytes last_ns now_ns=2\n"
                               "vidmem_alloc_fail 2 0 0\ngem_backoff 30 0 0\nsysmem_block 500 0 0\ndma_unmap_fail 0 0 0\n");
        both.sample(kSecond, kSecond);
        ChartWidget chart;
        chart.setNow(kSecond);
        StateStrip strip(&chart, eventRows(both));
        QCOMPARE(strip.describe(0.5), QStringLiteral("VRAM pressure: 32 events (vidmem_alloc_fail 2, gem_backoff 30)"));
    }
};

QTEST_MAIN(TestStateStrip)
#include "test_statestrip.moc"
