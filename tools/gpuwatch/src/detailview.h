// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QPoint>
#include <QString>
#include <QWidget>

#include <cstdint>
#include <utility>
#include <vector>

#include "statestrip.h"
#include "trend.h"

class ChartWidget;
class Crosshair;
class EnergyCounter;
struct RangeEnergy;
class RangeWindow;
class QGridLayout;
class QVBoxLayout;
class QButtonGroup;
class QHBoxLayout;
class QLabel;
class QStackedWidget;
class QTimer;
class SensorCard;
class SeriesStore;

// The detail page of one category: the card's header and chart in large,
// mirrored from the overview card, and a table of min, max and mean of
// each series over the last 10 s, minute and quarter hour.
class DetailView : public QWidget
{
public:
    struct Series
    {
        QString name;
        const SeriesStore *store = nullptr;
        QString unit;
        int decimals = 0;
        bool counter = false;   // counts per sample: shown as rate per second
        double scale = 1.0;     // stored value * scale = shown value
        QString group = QString();  // the table it goes in, with this heading
        // Which way is better, for the row's colour when its means show a
        // trend (see trend::judge); °C rows are lower-is-better unless set.
        trend::Direction direction = trend::Direction::Neutral;
        // A counter's parts, each with its own events per sample: the
        // crosshair's tooltip lists those with events under the series.
        std::vector<std::pair<QString, const SeriesStore *>> parts = {};
        // A power (W): its energy since the start, in a column of its
        // group's table, and in a range's summary. Where its reading is
        // closed, energyMissing says why, in place of the figure.
        const EnergyCounter *energy = nullptr;
        QString energyMissing = QString();
        // Groups with the same stack share one table, each under its
        // heading, one below the other, with the windows' header once at
        // the top and their figures in the same columns. Empty: the
        // group has a table of its own.
        QString stack = QString();
    };

    DetailView(SensorCard *overview, std::vector<Series> series, QWidget *parent = nullptr);

    SensorCard *card() const { return m_card; }
    ChartWidget *mainChart() const;
    const std::vector<Series> &series() const { return m_series; }

    // A reference chart option under the main chart: the series `only`
    // (all if empty) of another card's chart, on the same time axis. The
    // first option added is shown first; chips switch between them, and
    // the choice stays for the session. value describes the series whose
    // current value the reference line shows.
    // An experimental one has a small amber "*" after its name; tip is
    // the name's tooltip.
    void addReference(const QString &label, SensorCard *source, std::vector<int> only,
                      const Series &value, const QString &tip = QString(), bool experimental = false);
    // Shows or hides the reference option of this label; a hidden one
    // shown is replaced by the first shown, the panel goes without any.
    void setReferenceShown(const QString &label, bool shown);
    // Shows or hides the table of a group of series, and its series in
    // the crosshair's tooltip.
    void setGroupShown(const QString &group, bool shown);
    // Makes the heading of a group a switch that folds its rows away and
    // back; the choice stays for the next run.
    void setGroupCollapsible(const QString &group);
    // Whether the rows of a collapsible group are folded away.
    bool isGroupCollapsed(const QString &group) const;

    // A widget left of the table, at its top, e.g. a list that belongs
    // to the page; the table's height then holds the page's layout while
    // the widget changes.
    void setBesideTable(QWidget *widget);

    // State bands in the main chart's card, under its time axis (see
    // StateStrip).
    void addStateStrip(std::vector<StateStrip::Row> rows);

    // Updates the table; cheap when the page is hidden.
    void refresh(int64_t now_ns);

    // Updates the current value of the reference; also cheap when hidden.
    void refreshLive(int64_t now_ns);
    // Holds the page at this time (its charts, strips and table), e.g. at
    // the end of the process it shows; 0 lets it go on.
    void freezeAt(int64_t now_ns);
    // Removes the crosshair and its tooltip, e.g. before a screenshot.
    void clearCrosshair();
    // The state strip, if one was added.
    StateStrip *stateStrip() const { return m_strip; }
    // Marks a time range (ages in s before now) and opens its summary
    // window, as dragging over the chart or the strip does (see
    // Crosshair::enableRanges()).
    RangeWindow *openRange(double oldest, double newest);
    // What a frame cost, in the summaries of a page with frames (see
    // RangeWindow); for windows opened after.
    void setRangeEnergy(const RangeEnergy &energy);
    // The summary windows of this page that are open.
    const std::vector<RangeWindow *> &rangeWindows() const;

protected:
    void changeEvent(QEvent *event) override;

private:
    QVBoxLayout *m_layout;
    QHBoxLayout *m_tableRow = nullptr;
    SensorCard *m_card;
    std::vector<Series> m_series;
    std::vector<std::vector<QLabel *>> m_cells;  // per series: 9 values
    std::vector<QLabel *> m_energyCells;          // per series, null without
    std::vector<QLabel *> m_names;                // per series
    // Per series: the colour's verdict, and since when it is steady again
    // (0 while it holds): the colour fades back to the text's over
    // kTrendFade then; the other colour replaces it at once.
    std::vector<trend::Verdict> m_verdicts;
    std::vector<int64_t> m_steadySince;
    // Colours the row of series i for its verdict, faded at now_ns.
    void colorRow(size_t i, int64_t now_ns);
    // Cells whose shown value changed light up and fade out.
    QTimer *m_flashTimer = nullptr;
    std::vector<QLabel *> m_mutedLabels;          // table headings

    struct Reference
    {
        QString label;
        Series value;
        Category color;
        ChartWidget *chart;
        QString tip;
        bool experimental = false;
        bool shown = true;
    };
    // The chips while more than one option shows; the name of the shown one.
    void updateChips();
    void showReferenceName();
    // A group's widgets in its table: the heading (none without a
    // name) and the rows' names and cells.
    struct Group
    {
        QString name;
        QWidget *table = nullptr;
        QGridLayout *grid = nullptr;
        QWidget *heading = nullptr;
        std::vector<QWidget *> rows;
        bool shown = true;
        bool collapsed = false;
    };
    std::vector<Group> m_groups;
    QWidget *m_tables = nullptr;
    // Shows the group's heading and rows for its state, and its table
    // while any of its groups shows.
    void applyGroup(Group &group);
    // Whether series s is in a hidden or folded group, so not listed in
    // the crosshair's tooltip.
    bool groupOff(const Series &s) const;
    StateStrip *m_strip = nullptr;
    QWidget *m_refPanel = nullptr;
    QLabel *m_refName = nullptr;
    QLabel *m_refValue = nullptr;
    QHBoxLayout *m_chips = nullptr;
    QButtonGroup *m_chipGroup = nullptr;
    QStackedWidget *m_refCharts = nullptr;
    std::vector<Reference> m_refs;
    int m_ref = -1;
    // Shows reference index; remember keeps the choice for the next run.
    void showReference(int index, bool remember = true);

    // The crosshair over the main chart, the reference charts and the
    // strip (see Crosshair); its chart tooltip from describe().
    QString describe(double age) const;
    Crosshair *m_crosshair = nullptr;
    int64_t m_frozen = 0;
};
