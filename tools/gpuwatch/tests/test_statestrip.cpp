// SPDX-License-Identifier: MIT
#include <QTest>

#include "chartwidget.h"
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
        QVERIFY(strip.updateRows());
        QVERIFY(!strip.isEmpty());
        QCOMPARE(strip.describe(0.1), QStringLiteral("Power: Power limit 100 %, Power brake 100 %"));
        QCOMPARE(strip.describe(0.6), QStringLiteral("Power: Power limit 100 %"));
        // Where the brake was on, the group takes its colour.
        const QString brakeColor = Theme::fromPalette(strip.palette()).color(Category::Temperature).name();
        const QString limitColor = Theme::fromPalette(strip.palette()).color(Category::Power).name();
        QVERIFY(strip.toolTipAt(0.1).startsWith(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\"><tr><td style=\"color:%1\">").arg(brakeColor)));
        QVERIFY(strip.toolTipAt(0.6).startsWith(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\"><tr><td style=\"color:%1\">").arg(limitColor)));
    }
};

QTEST_MAIN(TestStateStrip)
#include "test_statestrip.moc"
