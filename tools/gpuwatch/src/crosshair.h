// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QPoint>

#include <functional>
#include <memory>
#include <vector>

#include "theme.h"

class ChartWidget;
class RangeWindow;
struct RangeEnergy;
struct RangeSource;
class QTimer;
class QWidget;
class StateStrip;

// A crosshair across charts and strips on one time axis, as on the detail
// pages: moving the mouse over any of them draws a vertical line at that
// age in all, and a tooltip: over a chart from describe(age), over a strip
// the strip's own (StateStrip::toolTipAt). Set at most every 16 ms. The
// widgets' own tooltips are suppressed, so only one shows at a time.
class Crosshair : public QObject
{
public:
    Crosshair(const ChartWidget *axis, std::function<QString(double age)> describe, QWidget *parent);

    void addChart(ChartWidget *chart);
    void addStrip(StateStrip *strip);
    void clear();
    // New data: updates the strip's tooltip in place while it shows.
    void refresh();

    // Dragging over a chart or strip marks a time range (a grey dashed
    // band while the button is down; a click marks nothing) and opens its
    // summary (RangeWindow) from source; the bands of the open windows
    // stay on all charts and strips. Off until enabled.
    void enableRanges(const RangeSource &source);
    // The strip of the source, e.g. once the page adds it.
    void setRangeStrip(StateStrip *strip);
    // What a frame cost, for the summaries of a page with frames.
    void setRangeEnergy(const RangeEnergy &energy);
    RangeWindow *openRange(double oldest, double newest);
    const std::vector<RangeWindow *> &rangeWindows() const { return m_windows; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void track(QWidget *widget);
    void apply();
    double ageAt(const QWidget *widget, double x) const;
    void updateMarks();

    const ChartWidget *m_axis;
    std::function<QString(double)> m_describe;
    QWidget *m_parent;
    std::vector<ChartWidget *> m_charts;
    std::vector<StateStrip *> m_strips;
    QTimer *m_timer;
    double m_age = 0;
    QPoint m_global;
    StateStrip *m_onStrip = nullptr;    // the strip under the mouse, if any
    bool m_active = false;

    std::unique_ptr<RangeSource> m_source;  // ranges enabled
    std::vector<RangeWindow *> m_windows;
    bool m_dragging = false;
    double m_dragFrom = 0, m_dragTo = 0;    // ages (s)
    double m_dragX = 0;                     // where it went down, px
};
