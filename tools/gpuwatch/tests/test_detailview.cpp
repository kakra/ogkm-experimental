// SPDX-License-Identifier: MIT
#include <QTest>

#include "chartwidget.h"
#include "detailview.h"
#include "sensorcard.h"
#include "seriesstore.h"
#include "statestrip.h"

// Where a detail page puts its state strip, offscreen.
class TestDetailView : public QObject
{
    Q_OBJECT

private slots:
    // In the main chart's card, under the chart and as wide as it, so
    // the strip's time axis is the chart's; with its height before the
    // first refresh.
    void stripUnderTheChart()
    {
        SeriesStore clock, pstate;
        SensorCard overview(QStringLiteral("Clocks"), QString(), Category::Clock);
        DetailView page(&overview, {{QStringLiteral("Graphics"), &clock, QStringLiteral("MHz"), 0}});
        page.addStateStrip({{QStringLiteral("P-state"), &pstate, Category::Clock, StateStrip::Row::Kind::PState}});
        page.resize(900, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        // StateStrip has no Q_OBJECT, so no findChild.
        StateStrip *strip = nullptr;
        for (QWidget *w : page.findChildren<QWidget *>()) {
            if (auto *s = dynamic_cast<StateStrip *>(w))
                strip = s;
        }
        QVERIFY(strip);
        QCOMPARE(strip->parentWidget(), static_cast<QWidget *>(page.card()));
        QVERIFY(strip->isVisible());
        QVERIFY(strip->height() > 0);
        const QRect chart(page.mainChart()->mapTo(&page, QPoint()), page.mainChart()->size());
        const QRect band(strip->mapTo(&page, QPoint()), strip->size());
        QCOMPARE(band.left(), chart.left());
        QCOMPARE(band.width(), chart.width());
        QVERIFY(band.top() >= chart.bottom());
        QVERIFY(band.bottom() <= page.card()->mapTo(&page, QPoint(0, page.card()->height())).y());
    }
};

QTEST_MAIN(TestDetailView)
#include "test_detailview.moc"
