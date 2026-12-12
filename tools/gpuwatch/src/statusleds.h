// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <utility>
#include <vector>

#include "activity.h"
#include "labelmode.h"
#include "theme.h"

// Indicator LEDs and text badges for the status bar, painted by one widget
// so an update is cheap. It only repaints when a level, a visibility, a
// badge text or the label mode changes; tooltips are built when asked for.
// The LEDs show full labels, short labels or none, whatever fits; the size
// hint is that of the short labels, the minimum that of the LEDs alone.
// With labels each LED and each badge sits in a pill of its own; the
// dots alone share one pill per group.
class StatusLeds : public QWidget
{
public:
    explicit StatusLeds(QWidget *parent = nullptr);

    // LEDs of the same group share a pill when they show no labels.
    int addLed(const QString &label, const QString &shortLabel, Category color, int group = 0);
    int addBadge();
    void setLevel(int led, Activity::Level level);
    void setLedVisible(int led, bool visible);
    void setBadge(int badge, const QString &text);
    QString shortLabel(int led) const { return m_items[size_t(led)].shortText; }
    // Tooltip of an LED or a badge; badges are numbered after the LEDs.
    void setToolTipProvider(std::function<QString(int item)> provider);
    // Called with the item that was clicked.
    std::function<void(int item)> onClick;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    LabelMode labelMode() const { return m_mode; }
    // Width with full labels, for deciding what else in the bar shrinks.
    double fullWidth() const { return totalWidth(LabelMode::Full); }

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    struct Item
    {
        QString text;
        QString shortText;
        bool badge = false;
        Category color = Category::GpuClock;
        Activity::Level level = Activity::Level::Off;
        bool visible = true;
        int group = 0;
        double x = 0, width = 0;
    };

    struct Pill
    {
        double left, right;
        bool box;   // a badge: a slightly rounded box, not a pill
    };
    // Lays the visible items out in their pills with the labels of a mode
    // and returns the total width; stores positions and pills if asked.
    double layout(LabelMode mode, std::vector<Pill> *pills);
    double totalWidth(LabelMode mode) const;
    double itemWidth(const Item &item, LabelMode mode) const;
    QString label(const Item &item) const;
    // After a change of the items: new size hints, mode and positions.
    void relayout();
    void place();
    int itemAt(const QPoint &pos) const;

    std::vector<Item> m_items;
    std::vector<Pill> m_pills;
    int m_nextBadgeGroup = -1;
    LabelMode m_mode = LabelMode::Full;
    std::function<QString(int)> m_toolTip;
};

// A pill as in the status bar: full radius (or radius logical px), a fill
// one step off the window colour and a 1 px outline, its straight edges on
// whole device pixels.
void paintPill(QPainter &p, const QWidget *widget, const QRectF &rect, double radius = -1);

// The data sources at the right of the status bar: a small LED and the
// name each, green when the source works, grey when it is missing, red
// when it fails while running. Narrow, it shows the LEDs alone; the names
// and details are in the tooltips.
class StatusSources : public QWidget
{
public:
    // Disabled: there, but closed to gpuwatch (e.g. root only).
    enum class State { Ok, Missing, Failing, Disabled };
    struct Source
    {
        QString name;
        State state = State::Missing;
        QString toolTip;
        QString settings;       // the settings section a click shows, if any
    };
    // A click on a source with a settings section.
    std::function<void(const QString &section)> clicked;

    explicit StatusSources(QWidget *parent = nullptr);
    void setSources(const std::vector<Source> &sources);
    // Names next to the LEDs, or the LEDs alone (names in the tooltips).
    void setShowNames(bool show);
    double fullWidth() const { return width(true); }
    double compactWidth() const { return width(false); }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool event(QEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    double width(bool names) const;
    bool showNames() const { return m_names; }
    int sourceAt(double x) const;

    std::vector<Source> m_sources;
    bool m_names = true;
};

