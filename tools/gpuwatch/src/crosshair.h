// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QPoint>

#include <functional>
#include <vector>

class ChartWidget;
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

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void track(QWidget *widget);
    void apply();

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
};
