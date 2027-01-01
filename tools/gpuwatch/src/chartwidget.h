// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QString>
#include <QWidget>

#include <cmath>
#include <cstdint>
#include <vector>

#include "theme.h"
#include "timeaxis.h"

class SeriesStore;

// Time over which charts and cards average, in ns.
constexpr int64_t kAverageWindow = 10'000'000'000LL;

// One series drawn by a ChartWidget. The store is owned elsewhere.
struct ChartSeries
{
    enum class Kind { Gauge, Counter };

    const SeriesStore *store = nullptr;
    Category category = Category::GpuClock;   // colour, from the current theme
    Kind kind = Kind::Gauge;
    bool rightAxis = false;     // gauge on the right range
};

// A chart on the logarithmic time axis: gauges as min..max band with the
// average line, counters as bars of the sum per bucket. Empty buckets are
// gaps. Newest on the right, with a marker on the current value. The
// bands lie under all lines.
class ChartWidget : public QWidget
{
    Q_OBJECT

public:
    explicit ChartWidget(QWidget *parent = nullptr);

    void addSeries(const ChartSeries &series);
    // Fixed range; lo == hi picks it from the visible values, from zero
    // up if fromZero, else from about the lowest value.
    void setRange(double lo, double hi, const QString &unit, bool fromZero = false);
    void setRightRange(double lo, double hi, const QString &unit, bool fromZero = false);
    // The left range on a log scale from floor (> 0) up to the next 1, 2,
    // 5 step above the values in view, at least least; lines and labels at
    // the marks in it. Values at or below the floor lie on the bottom.
    // Off (floor 0) for a linear range.
    void setLogScale(double floor, double least = 0, std::vector<double> marks = {});
    bool logScale() const { return m_logFloor > 0; }
    void setTimeAxis(const TimeAxis &axis);
    // Time of "now" (CLOCK_MONOTONIC ns); schedules a repaint.
    void setNow(int64_t now_ns);
    // Holds the chart at this time, e.g. the end of a process it shows:
    // later setNow() calls only pass on to the mirrors. 0 lets it go on.
    void freezeAt(int64_t now_ns);
    bool isFrozen() const { return m_frozen != 0; }
    // Wide antialiased lines and bands; off draws a 1 px antialiased line
    // and plain bands, several times cheaper.
    void setSmooth(bool smooth);
    // Dashed line per series at the mean of the last kAverageWindow.
    void setShowAverage(bool show);
    // Brings one series forward: the others are dimmed and its average
    // line is drawn instead of the first series'. -1 for none.
    void setHighlight(int series);
    // A vertical line at this age (s), NaN for none.
    void setCrosshair(double age);
    double crosshair() const { return m_crosshair; }
    // Marked time ranges (see RangeMark), drawn over the plot.
    void setRangeMarks(std::vector<RangeMark> marks);

    // Another chart that shows the same data, e.g. on a detail page: it
    // gets the series (only those listed in `only`, all if empty), the
    // ranges, the time axis, "now" and the drawing options of this one.
    void addMirror(ChartWidget *mirror, std::vector<int> only = {});

    const std::vector<ChartSeries> &series() const { return m_series; }
    const TimeAxis &timeAxis() const { return m_axis; }
    QString unit() const { return m_left.unit; }
    int64_t now() const { return m_now; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    struct Range
    {
        double lo = 0, hi = 0;
        QString unit;
        bool fromZero = false;
    };

    Range resolved(const Range &r, bool right) const;
    // Background, grid, range labels and time ticks: drawn once into an
    // image and redrawn only when the size, the position on the device
    // pixels, a range or the palette change. device is the transform of
    // the widget painter.
    void updateStaticLayer(const Range &left, const Range &right, const QTransform &device);

    std::vector<ChartSeries> m_series;
    Range m_left, m_right;
    double m_logFloor = 0, m_logLeast = 0;
    std::vector<double> m_logMarks;
    bool m_haveRight = false;
    TimeAxis m_axis;
    int64_t m_now = 0;
    int64_t m_frozen = 0;
    bool m_smooth = false;
    bool m_showAverage = true;
    int m_highlight = -1;
    double m_crosshair = std::nan("");
    std::vector<RangeMark> m_marks;
    struct Mirror
    {
        ChartWidget *chart;
        std::vector<int> only;
        bool shows(int index) const;
    };
    std::vector<Mirror> m_mirrors;

    // The static layer in device pixels, aligned to the backing store:
    // m_static draws it (device pixel ratio set), m_staticView shares its
    // pixels with ratio 1 for the blit, m_staticOrigin is where it goes.
    QImage m_static, m_staticView;
    QPoint m_staticOrigin;
    QString m_staticKey;
    // What a repaint puts on the widget: the static layer with the
    // card's ornament and the bands, which are written into its pixels
    // (fillBand). As large as m_static, and with a view for the blit.
    QImage m_frame, m_frameView;
};
