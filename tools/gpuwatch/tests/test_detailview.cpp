// SPDX-License-Identifier: MIT
#include <QApplication>
#include <QTest>

#include <cmath>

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

    // The shared crosshair (Crosshair) runs over the main chart, the
    // reference charts and the strip: the mouse over one draws the line
    // in all, leaving clears it.
    void crosshairOverAllCharts()
    {
        SeriesStore clock, pstate, other;
        SensorCard overview(QStringLiteral("Clocks"), QString(), Category::Clock);
        SensorCard reference(QStringLiteral("Power"), QString(), Category::Power);
        DetailView page(&overview, {{QStringLiteral("Graphics"), &clock, QStringLiteral("MHz"), 0}});
        page.addReference(QStringLiteral("Power"), &reference, {}, {QStringLiteral("Power"), &other, QStringLiteral("W"), 0});
        page.addStateStrip({{QStringLiteral("P-state"), &pstate, Category::Clock, StateStrip::Row::Kind::PState}});
        page.resize(900, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        ChartWidget *chart = page.mainChart();
        StateStrip *strip = page.stateStrip();
        QVERIFY(strip);
        QTest::mouseMove(chart, QPoint(chart->width() / 2, chart->height() / 2));
        QTRY_VERIFY(!std::isnan(chart->crosshair()));
        const double age = chart->crosshair();
        QCOMPARE(age, chart->timeAxis().ageOf(0.5));
        QCOMPARE(strip->crosshair(), age);
        // The reference chart, the strip's sibling in the page.
        bool onReference = false;
        for (QWidget *w : page.findChildren<QWidget *>()) {
            if (auto *c = dynamic_cast<ChartWidget *>(w); c && c != chart && c->crosshair() == age)
                onReference = true;
        }
        QVERIFY(onReference);
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(chart, &leave);
        QVERIFY(std::isnan(chart->crosshair()));
        QVERIFY(std::isnan(strip->crosshair()));
    }
};

QTEST_MAIN(TestDetailView)
#include "test_detailview.moc"
