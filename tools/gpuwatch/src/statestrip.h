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
class QPainter;
class SeriesStore;

// Thin bands on the time axis of a chart, one per state: the share of
// time a clock event reason was active, the performance state or the PCIe
// link. Only rows with something to show in the visible span are drawn.
class StateStrip : public QWidget
{
public:
    struct Row
    {
        enum class Kind {
            Share,      // 0..1 per bucket: colour at that opacity
            PState,     // performance state: the lower, the stronger
            Link,       // gen * 100 + width: the faster, the stronger
            Stack,      // shares of exclusive states (setStack), stacked in one row
        };
        QString name;
        const SeriesStore *store = nullptr;
        Category color = Category::Clock;
        Kind kind = Kind::Share;
    };
    // One state of a Stack row: a store of 0/1 per sample, whose bucket
    // mean is the state's share of that time.
    struct Part
    {
        QString name;
        const SeriesStore *store = nullptr;
        Category color = Category::Clock;
    };

    // Draws on the time axis and "now" of chart.
    StateStrip(const ChartWidget *chart, std::vector<Row> rows, QWidget *parent = nullptr);

    // Rechecks which rows have something to show; true if that changed.
    bool updateRows();
    bool isEmpty() const { return m_visible.empty(); }
    // A vertical line at this age (s), NaN for none.
    void setCrosshair(double age);
    // Names of the drawn rows, top to bottom.
    QStringList rowNames() const;
    // Text for the row at y and the state at age (s), for a tooltip.
    QString describe(double age) const;
    // Tooltips of its own, from describe(), where no page drives a
    // crosshair with tooltips.
    void setOwnToolTips(bool on) { m_ownToolTips = on; }
    // The states of a Stack row, bottom to top. Their stores must take
    // their samples together, so their buckets line up.
    void setStack(size_t row, std::vector<Part> parts);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;

private:
    const ChartWidget *m_chart;
    std::vector<Row> m_rows;
    std::vector<size_t> m_visible;
    double m_crosshair = std::nan("");
    bool m_ownToolTips = false;
    std::vector<std::vector<Part>> m_stacks;   // per row
    void paintStack(QPainter &p, const Theme &theme, size_t row, int y);
};
