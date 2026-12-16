// SPDX-License-Identifier: MIT
#include <QApplication>
#include <QLabel>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

#include <cmath>
#include <memory>

#include "chartwidget.h"
#include "crosshair.h"
#include "detailview.h"
#include "efficiency.h"
#include "rangewindow.h"
#include "sensorcard.h"
#include "seriesstore.h"
#include "statestrip.h"

// Where a detail page puts its state strip, offscreen.
class TestDetailView : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_config;

    static std::vector<QLabel *> labelsWithText(QWidget *root, const QString &text)
    {
        std::vector<QLabel *> found;
        for (QLabel *l : root->findChildren<QLabel *>()) {
            if (l->text() == text)
                found.push_back(l);
        }
        return found;
    }

private slots:
    // The settings in a directory of the test's own, not the user's.
    void initTestCase()
    {
        QVERIFY(m_config.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_config.path());
        QCoreApplication::setOrganizationName(QStringLiteral("gpuwatch-test"));
        QCoreApplication::setApplicationName(QStringLiteral("test_detailview"));
    }

    // Groups of one stack share a table: the windows' header once, each
    // group under its heading, the figures in the same columns; a group
    // without a stack has a table of its own.
    void stackedGroupsShareOneTable()
    {
        SeriesStore a, b, c;
        SensorCard overview(QStringLiteral("Memory"), QString(), Category::Ram);
        std::vector<DetailView::Series> series = {
            {QStringLiteral("RAM used"), &a, QStringLiteral("GiB"), 1, false, 1.0, QStringLiteral("System")},
            {QStringLiteral("VRAM used"), &b, QStringLiteral("GiB"), 2, false, 1.0, QStringLiteral("GPU")},
            {QStringLiteral("Fragmentation"), &c, QStringLiteral("%"), 0, false, 1.0, QStringLiteral("Health")},
        };
        series[0].stack = series[1].stack = QStringLiteral("usage");
        DetailView page(&overview, std::move(series));
        page.resize(1400, 800);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        const auto ram = labelsWithText(&page, QStringLiteral("RAM used (GiB)"));
        const auto vram = labelsWithText(&page, QStringLiteral("VRAM used (GiB)"));
        const auto frag = labelsWithText(&page, QStringLiteral("Fragmentation (%)"));
        QCOMPARE(ram.size(), size_t(1));
        QCOMPARE(vram.size(), size_t(1));
        QCOMPARE(frag.size(), size_t(1));
        QCOMPARE(ram[0]->parentWidget(), vram[0]->parentWidget());
        QVERIFY(frag[0]->parentWidget() != ram[0]->parentWidget());
        // Two tables, two windows' headers.
        QCOMPARE(labelsWithText(&page, QStringLiteral("10 s")).size(), size_t(2));
        for (const QString &heading : {QStringLiteral("System"), QStringLiteral("GPU"), QStringLiteral("Health")})
            QCOMPARE(labelsWithText(&page, heading).size(), size_t(1));
        // The GPU's heading between the rows.
        const QLabel *gpu = labelsWithText(&page, QStringLiteral("GPU")).front();
        QVERIFY(gpu->y() > ram[0]->y());
        QVERIFY(gpu->y() < vram[0]->y());
        // The names end at the same x, so the figures share the columns.
        QCOMPARE(ram[0]->geometry().right(), vram[0]->geometry().right());
    }

    // A collapsible group's heading is a switch: it folds the rows away
    // and back, the table gets shorter, and the choice stays for the
    // next page.
    void collapsibleGroupFoldsAndStays()
    {
        SeriesStore a, b;
        SensorCard overview(QStringLiteral("Folding"), QString(), Category::Ram);
        auto make = [&]() {
            std::vector<DetailView::Series> series = {
                {QStringLiteral("RAM used"), &a, QStringLiteral("GiB"), 1, false, 1.0, QStringLiteral("System")},
                {QStringLiteral("Arena"), &b, QStringLiteral("MiB"), 0, false, 1.0, QStringLiteral("Driver")},
            };
            for (auto &s : series)
                s.stack = QStringLiteral("usage");
            auto *page = new DetailView(&overview, std::move(series));
            page->setGroupCollapsible(QStringLiteral("Driver"));
            page->resize(1000, 700);
            page->show();
            return page;
        };
        std::unique_ptr<DetailView> page(make());
        QVERIFY(QTest::qWaitForWindowExposed(page.get()));
        QVERIFY(!page->isGroupCollapsed(QStringLiteral("Driver")));
        auto *button = page->findChild<QToolButton *>(QStringLiteral("groupSwitch"));
        QVERIFY(button);
        QCOMPARE(button->text(), QStringLiteral("Driver"));
        QCOMPARE(button->arrowType(), Qt::DownArrow);
        QLabel *arena = labelsWithText(page.get(), QStringLiteral("Arena (MiB)")).front();
        QWidget *table = arena->parentWidget();
        QVERIFY(arena->isVisible());
        QApplication::processEvents();
        const int open = table->sizeHint().height();

        button->click();
        QApplication::processEvents();
        QVERIFY(page->isGroupCollapsed(QStringLiteral("Driver")));
        QVERIFY(!arena->isVisible());
        QVERIFY(button->isVisible());
        QCOMPARE(button->arrowType(), Qt::RightArrow);
        QVERIFY(labelsWithText(page.get(), QStringLiteral("RAM used (GiB)")).front()->isVisible());
        QVERIFY(table->sizeHint().height() < open);

        // The next page starts folded.
        page.reset(make());
        QVERIFY(QTest::qWaitForWindowExposed(page.get()));
        QVERIFY(page->isGroupCollapsed(QStringLiteral("Driver")));
        QVERIFY(!labelsWithText(page.get(), QStringLiteral("Arena (MiB)")).front()->isVisible());
        page->findChild<QToolButton *>(QStringLiteral("groupSwitch"))->click();
        QVERIFY(!page->isGroupCollapsed(QStringLiteral("Driver")));
        QVERIFY(labelsWithText(page.get(), QStringLiteral("Arena (MiB)")).front()->isVisible());
    }

    // In the main chart's card, under the chart and as wide as it, so
    // the strip's time axis is the chart's; with its height before the
    // first refresh.
    void stripUnderTheChart()
    {
        SeriesStore clock, pstate;
        SensorCard overview(QStringLiteral("Clocks"), QString(), Category::GpuClock);
        DetailView page(&overview, {{QStringLiteral("Graphics"), &clock, QStringLiteral("MHz"), 0}});
        page.addStateStrip({{QStringLiteral("P-state"), &pstate, Category::GpuClock, StateStrip::Row::Kind::PState}});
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
        SensorCard overview(QStringLiteral("Clocks"), QString(), Category::GpuClock);
        SensorCard reference(QStringLiteral("Power"), QString(), Category::GpuPower);
        DetailView page(&overview, {{QStringLiteral("Graphics"), &clock, QStringLiteral("MHz"), 0}});
        page.addReference(QStringLiteral("Power"), &reference, {}, {QStringLiteral("Power"), &other, QStringLiteral("W"), 0});
        page.addStateStrip({{QStringLiteral("P-state"), &pstate, Category::GpuClock, StateStrip::Row::Kind::PState}});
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

    // The reference's value takes the colour of the series it shows,
    // also where that is not the first of the chart (the CPU package of
    // the Chips reference on the Fans page).
    void referenceValueInItsSeriesColour()
    {
        SeriesStore clock, gpu, cpu;
        SensorCard overview(QStringLiteral("Clocks"), QString(), Category::GpuClock);
        SensorCard temps(QStringLiteral("Temperatures"), QString(), Category::GpuTemp);
        temps.chart()->addSeries({&gpu, Category::GpuTemp});
        temps.chart()->addSeries({&cpu, Category::CpuTemp});
        DetailView page(&overview, {{QStringLiteral("Graphics"), &clock, QStringLiteral("MHz"), 0}});
        page.addReference(QStringLiteral("Chips"), &temps, {0, 1}, {QStringLiteral("CPU package"), &cpu, QStringLiteral("°C"), 1});
        page.resize(900, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *value = page.findChild<QLabel *>(QStringLiteral("referenceValue"));
        QVERIFY(value);
        QCOMPARE(value->palette().color(QPalette::WindowText),
                 Theme::fromPalette(page.palette()).color(Category::CpuTemp));
    }

    // Dragging over the chart marks a range and opens its summary; each
    // open window has its own number, and closing it frees the number and
    // removes its band.
    void dragOpensASummary()
    {
        constexpr int64_t kSecond = 1'000'000'000;
        SeriesStore clock;
        const int64_t t0 = 1000 * kSecond;
        for (int i = 1; i <= 60; ++i)
            clock.add(t0 + i * kSecond, double(i), kSecond);
        SensorCard overview(QStringLiteral("Clocks"), QString(), Category::GpuClock);
        overview.chart()->addSeries({&clock, Category::GpuClock});
        DetailView page(&overview, {{QStringLiteral("Graphics"), &clock, QStringLiteral("MHz"), 0}});
        overview.chart()->setNow(t0 + 60 * kSecond);
        page.resize(900, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        ChartWidget *chart = page.mainChart();
        const int y = chart->height() / 2;
        // A click marks nothing.
        QTest::mouseClick(chart, Qt::LeftButton, {}, QPoint(chart->width() / 2, y));
        QVERIFY(page.rangeWindows().empty());
        // A drag from the middle to near the right edge.
        QTest::mousePress(chart, Qt::LeftButton, {}, QPoint(chart->width() / 2, y));
        QTest::mouseMove(chart, QPoint(chart->width() * 9 / 10, y));
        QTest::mouseRelease(chart, Qt::LeftButton, {}, QPoint(chart->width() * 9 / 10, y));
        QCOMPARE(page.rangeWindows().size(), size_t(1));
        RangeWindow *first = page.rangeWindows().front();
        QCOMPARE(first->number(), 1);
        const TimeAxis &axis = chart->timeAxis();
        QCOMPARE(first->oldest(), axis.ageOf(0.5));
        QVERIFY(first->newest() < first->oldest());

        // An exact range: samples 41..50, mean 45.5.
        QString error;
        QVERIFY(first->setRange(20, 10, &error));
        auto shows = [](QWidget *w, const QString &text) {
            for (QLabel *l : w->findChildren<QLabel *>()) {
                if (l->text() == text)
                    return true;
            }
            return false;
        };
        QVERIFY(shows(first, QStringLiteral("41")));
        QVERIFY(shows(first, QStringLiteral("50")));
        QVERIFY(shows(first, QStringLiteral("46")));    // avg 45.5, no decimals
        QVERIFY(!first->setRange(10, 20, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!first->setRange(5000, 10, &error));
        QCOMPARE(first->oldest(), 20.0);

        // Pinned, the range keeps its times: as now moves on, its ages grow.
        first->setPinned(true);
        clock.add(t0 + 61 * kSecond, 61, kSecond);
        overview.chart()->setNow(t0 + 61 * kSecond);
        QCOMPARE(first->oldest(), 21.0);
        QCOMPARE(first->newest(), 11.0);

        RangeWindow *second = page.openRange(30, 0);
        QCOMPARE(second->number(), 2);
        delete first;
        QCOMPARE(page.rangeWindows().size(), size_t(1));
        QCOMPARE(RangeWindow::nextNumber(), 1);
        delete second;
        QVERIFY(page.rangeWindows().empty());
    }

    // Powers have their energy since the start in a column; one whose
    // reading is closed says so.
    void energySinceStart()
    {
        constexpr int64_t kSecond = 1'000'000'000;
        SeriesStore gpu, cpu;
        EnergyCounter gpuEnergy, cpuEnergy;
        const int64_t t0 = 1000 * kSecond;
        for (int i = 1; i <= 60; ++i)
            gpu.add(t0 + i * kSecond, 300, kSecond);
        gpuEnergy.sample(gpu);
        SensorCard overview(QStringLiteral("Power"), QString(), Category::GpuPower);
        overview.chart()->addSeries({&gpu, Category::GpuPower});
        DetailView::Series g{QStringLiteral("GPU"), &gpu, QStringLiteral("W"), 1};
        g.energy = &gpuEnergy;
        DetailView::Series c{QStringLiteral("CPU"), &cpu, QStringLiteral("W"), 1};
        c.energy = &cpuEnergy;
        c.energyMissing = QStringLiteral("energy_uj is readable by root only");
        DetailView page(&overview, {g, c});
        overview.chart()->setNow(t0 + 60 * kSecond);
        page.resize(900, 700);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));
        page.refresh(t0 + 60 * kSecond);
        QLabel *energy = nullptr, *closed = nullptr;
        for (QLabel *l : page.findChildren<QLabel *>()) {
            if (l->text() == QStringLiteral("5.00 Wh"))    // 300 W for 60 s
                energy = l;
            if (l->text() == QStringLiteral("not readable"))
                closed = l;
        }
        QVERIFY(energy);
        QVERIFY(closed);
        QCOMPARE(closed->toolTip(), c.energyMissing);

        // A range's summary: the energy of each power in it, its mean.
        RangeWindow *w = page.openRange(20, 10);
        QStringList shown;
        for (QLabel *l : w->findChildren<QLabel *>())
            shown << l->text();
        QVERIFY(shown.contains(QStringLiteral("3000 J")));     // 300 W for 10 s
        QVERIFY(shown.contains(QStringLiteral("300.0 W")));
        QVERIFY(shown.contains(QStringLiteral("not readable")));
        delete w;
    }

    // A page with frames: the summary says what a frame cost, GPU, CPU
    // package and both, and only where frames came.
    void summaryWithEnergyPerFrame()
    {
        constexpr int64_t kSecond = 1'000'000'000;
        SeriesStore fps, gpu, cpu;
        const int64_t t0 = 1000 * kSecond;
        // Frames for the last 30 s only: 60 fps at 240 W GPU, 60 W CPU.
        for (int i = 1; i <= 60; ++i) {
            fps.add(t0 + i * kSecond, i > 30 ? 60.0 : std::nan(""), kSecond);
            gpu.add(t0 + i * kSecond, 240, kSecond);
            cpu.add(t0 + i * kSecond, 60, kSecond);
        }
        SensorCard overview(QStringLiteral("Frames"), QString(), Category::Fps);
        overview.chart()->addSeries({&fps, Category::Fps});
        DetailView page(&overview, {{QStringLiteral("FPS"), &fps, QStringLiteral("fps"), 0}});
        overview.chart()->setNow(t0 + 60 * kSecond);
        RangeEnergy energy;
        energy.frames = &fps;
        energy.gpu = &gpu;
        energy.cpu = &cpu;
        page.setRangeEnergy(energy);
        auto texts = [](QWidget *w) {
            QStringList out;
            for (QLabel *l : w->findChildren<QLabel *>()) {
                if (l->isVisibleTo(w))
                    out << l->text();
            }
            return out;
        };
        RangeWindow *w = page.openRange(20, 10);
        QStringList shown = texts(w);
        QVERIFY(shown.contains(QStringLiteral("Energy per frame")));
        QVERIFY(shown.contains(QStringLiteral("4.00 J")));      // 240 W / 60 fps
        QVERIFY(shown.contains(QStringLiteral("1.00 J")));      // 60 W / 60 fps
        QVERIFY(shown.contains(QStringLiteral("5.00 J")));      // both
        QVERIFY(shown.contains(QStringLiteral("0.200")));       // fps/W of both
        // Before the frames: no table.
        QVERIFY(w->setRange(50, 40));
        QVERIFY(!texts(w).contains(QStringLiteral("Energy per frame")));
        delete w;

        // Without the CPU's power: the GPU alone, no sum, and why.
        energy.cpu = nullptr;
        energy.cpuHint = QStringLiteral("No CPU package power: not readable.");
        page.setRangeEnergy(energy);
        w = page.openRange(20, 10);
        shown = texts(w);
        QVERIFY(shown.contains(QStringLiteral("4.00 J")));
        QVERIFY(!shown.contains(QStringLiteral("Sum")));
        QVERIFY(shown.contains(energy.cpuHint));
        delete w;
    }

    // A page without a DetailView (the Bottleneck page) gets the same
    // range windows from its Crosshair: two charts and a strip, the
    // summary from the source's series and strip.
    void crosshairRangesOnAnyPage()
    {
        constexpr int64_t kSecond = 1'000'000'000;
        SeriesStore share, wait, verdict;
        const int64_t t0 = 1000 * kSecond;
        for (int i = 1; i <= 60; ++i) {
            share.add(t0 + i * kSecond, i > 30 ? 90 : 40, kSecond);
            wait.add(t0 + i * kSecond, 5, kSecond);
            verdict.add(t0 + i * kSecond, i > 30 ? 1 : 0, kSecond);
        }
        QWidget page;
        auto *top = new ChartWidget(&page), *bottom = new ChartWidget(&page);
        top->setGeometry(0, 0, 600, 200);
        bottom->setGeometry(0, 210, 600, 100);
        top->addSeries({&share, Category::GpuBusy});
        auto *strip = new StateStrip(top, {{QStringLiteral("GPU bound"), &verdict, Category::GpuBusy,
                                             StateStrip::Row::Kind::Share}}, &page);
        strip->setGeometry(0, 320, 600, strip->height());
        top->setNow(t0 + 60 * kSecond);
        bottom->setNow(t0 + 60 * kSecond);
        Crosshair crosshair(top, [](double) { return QString(); }, &page);
        crosshair.addChart(top);
        crosshair.addChart(bottom);
        crosshair.addStrip(strip);
        crosshair.enableRanges({QStringLiteral("Bottleneck"), top,
                                {{QStringLiteral("GPU share"), &share, QStringLiteral("%"), 1},
                                 {QStringLiteral("Present wait"), &wait, QStringLiteral("%"), 1}},
                                strip});
        page.resize(600, 340);
        page.show();
        QVERIFY(QTest::qWaitForWindowExposed(&page));

        // Dragged on the lower chart.
        QTest::mousePress(bottom, Qt::LeftButton, {}, QPoint(300, 50));
        QTest::mouseMove(bottom, QPoint(580, 50));
        QTest::mouseRelease(bottom, Qt::LeftButton, {}, QPoint(580, 50));
        QCOMPARE(crosshair.rangeWindows().size(), size_t(1));
        RangeWindow *w = crosshair.rangeWindows().front();
        QVERIFY(w->setRange(20, 0));
        auto shows = [](QWidget *window, const QString &text) {
            for (QLabel *l : window->findChildren<QLabel *>()) {
                if (l->text() == text)
                    return true;
            }
            return false;
        };
        QVERIFY(shows(w, QStringLiteral("90.0")));
        QVERIFY(shows(w, QStringLiteral("5.0")));
        QVERIFY(shows(w, QStringLiteral("GPU bound")));
        QVERIFY(shows(w, QStringLiteral("100 %")));
        delete w;
        QVERIFY(crosshair.rangeWindows().empty());
    }
};

QTEST_MAIN(TestDetailView)
#include "test_detailview.moc"
