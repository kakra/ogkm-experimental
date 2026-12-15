// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

#include <cmath>
#include <cstdint>
#include <vector>

#include "seriesstore.h"
#include "theme.h"

class ChartWidget;
class DriverCounters;
class QPainter;
class SeriesStore;

// Thin bands on the time axis of a chart, one per state: the share of
// time a kind of clock event reason was active, the performance state or the PCIe
// link; or one per counter file, marking when its counters counted (an
// event strip). Every row is drawn, empty where it has nothing in view, so the
// strip keeps its height; rows without a source are not given to it.
class StateStrip : public QWidget
{
public:
    struct Part;
    struct Row
    {
        enum class Kind {
            Share,      // 0..1 per bucket: colour at that opacity
            PState,     // performance state: the lower, the stronger
            Link,       // gen * 100 + width: the faster, the stronger
            Stack,      // shares of exclusive states (setStack), stacked in one row
            Events,     // events per sample: marked where a bucket has any (eventStrength)
        };
        QString name;
        const SeriesStore *store = nullptr;
        Category color = Category::GpuClock;
        Kind kind = Kind::Share;
        // A Share row of several states (a group of reasons), store being
        // the first one's: each a store of 0/1 per sample. A bucket shows
        // the largest share, in the colour of the most severe state that
        // was active (mostSevere); the tooltip lists them. Or the counters
        // of an Events row, summed in store, each with its events per
        // sample: a bucket takes the colour of the most severe counter
        // that counted.
        std::vector<Part> parts = {};
        // Instead of parts: parts kept elsewhere that grow while the strip
        // shows them, e.g. the nodes of PipeWire that had xruns.
        const std::vector<Part> *source = nullptr;
    };
    // One state of a Stack row: a store of 0/1 per sample, whose bucket
    // mean is the state's share of that time. Or one state or counter of
    // a grouped row, with its rank (the higher, the more severe).
    struct Part
    {
        QString name;
        const SeriesStore *store = nullptr;
        Category color = Category::GpuClock;
        int rank = 0;
    };

    // Draws on the time axis and "now" of chart.
    StateStrip(const ChartWidget *chart, std::vector<Row> rows, QWidget *parent = nullptr);

    // Its height is that of all rows from the start, so it never changes
    // the layout of its page.
    bool isEmpty() const { return m_visible.empty(); }
    // A vertical line at this age (s), NaN for none.
    void setCrosshair(double age);
    double crosshair() const { return m_crosshair; }
    // Marked time ranges, drawn over the rows (without their numbers).
    void setRangeMarks(std::vector<RangeMark> marks);
    // Text for the row at y and the state at age (s), for a tooltip.
    QString describe(double age) const;
    // The strip's own tooltip while the mouse is over it, as rich text:
    // per state an LED (filled in its colour where it was active at age
    // (s), else an empty circle), its name and its share or value; empty
    // where there is no data.
    QString toolTipAt(double age) const;
    // A summary of the time from oldest to newest age (s) before the
    // chart's now: per row a line with its name and what it held, and
    // below it (part) a line per state or counter that was active, in
    // their colours. Share rows give the share of time, a group its
    // largest; PState and Link the range of values; Events rows the
    // events, a partly covered bucket in proportion; Stack rows the share
    // of each state. "–" where a row has no data in the range.
    struct SummaryLine
    {
        QString name;
        QString value;
        Category color = Category::GpuClock;
        bool part = false;      // a state or counter of the row above
        bool active = false;    // it was active or counted in the range
    };
    std::vector<SummaryLine> summary(double oldest, double newest) const;
    // The rows' names, in order; for a frame around a summary.
    const std::vector<Row> &rows() const { return m_rows; }

    // The states of a Stack row, bottom to top. Their stores must take
    // their samples together, so their buckets line up.
    void setStack(size_t row, std::vector<Part> parts);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    const ChartWidget *m_chart;
    std::vector<Row> m_rows;
    std::vector<size_t> m_visible;
    double m_crosshair = std::nan("");
    std::vector<RangeMark> m_marks;
    std::vector<std::vector<Part>> m_stacks;   // per row
    void paintStack(QPainter &p, const Theme &theme, size_t row, int y);
};

// The event strip's rows: one per counter file of the driver that exists
// (VRAM pressure, Driver fixes), its counters as parts, coloured and
// ranked by eventClass(), without the Info ones. None without the files.
std::vector<StateStrip::Row> eventRows(const DriverCounters &counters);
