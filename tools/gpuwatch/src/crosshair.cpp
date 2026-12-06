// SPDX-License-Identifier: MIT
#include "crosshair.h"

#include <QMouseEvent>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <cmath>

#include "chartwidget.h"
#include "rangewindow.h"
#include "statestrip.h"

Crosshair::Crosshair(const ChartWidget *axis, std::function<QString(double)> describe, QWidget *parent)
    : QObject(parent)
    , m_axis(axis)
    , m_describe(std::move(describe))
    , m_parent(parent)
{
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, [this]() { apply(); });
}

void Crosshair::track(QWidget *widget)
{
    widget->setMouseTracking(true);
    widget->installEventFilter(this);
}

void Crosshair::addChart(ChartWidget *chart)
{
    m_charts.push_back(chart);
    track(chart);
}

void Crosshair::addStrip(StateStrip *strip)
{
    m_strips.push_back(strip);
    track(strip);
}

double Crosshair::ageAt(const QWidget *widget, double x) const
{
    // Charts and strips span the same x range.
    return m_axis->timeAxis().ageOf(std::clamp(x / widget->width(), 0.0, 1.0));
}

bool Crosshair::eventFilter(QObject *watched, QEvent *event)
{
    auto *widget = qobject_cast<QWidget *>(watched);
    if (m_source && widget && widget->width() > 0) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *press = static_cast<QMouseEvent *>(event);
            if (press->button() == Qt::LeftButton) {
                m_dragging = true;
                m_dragX = press->position().x();
                m_dragFrom = m_dragTo = ageAt(widget, m_dragX);
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease && m_dragging) {
            auto *release = static_cast<QMouseEvent *>(event);
            m_dragging = false;
            // A click without dragging marks nothing.
            if (std::abs(release->position().x() - m_dragX) >= 4) {
                m_dragTo = ageAt(widget, release->position().x());
                openRange(std::max(m_dragFrom, m_dragTo), std::max(0.0, std::min(m_dragFrom, m_dragTo)));
            }
            updateMarks();
            return true;
        } else if (event->type() == QEvent::MouseMove && m_dragging) {
            m_dragTo = ageAt(widget, static_cast<QMouseEvent *>(event)->position().x());
            updateMarks();
        }
    }
    if (event->type() == QEvent::MouseMove && widget && widget->width() > 0) {
        auto *move = static_cast<QMouseEvent *>(event);
        m_age = ageAt(widget, move->position().x());
        m_global = move->globalPosition().toPoint();
        const auto it = std::find(m_strips.begin(), m_strips.end(), widget);
        m_onStrip = it == m_strips.end() ? nullptr : *it;
        m_active = true;
        if (!m_timer->isActive())
            m_timer->start();
    } else if (event->type() == QEvent::Leave) {
        m_timer->stop();
        m_active = false;
        m_onStrip = nullptr;
        clear();
    } else if (event->type() == QEvent::ToolTip) {
        return true;    // the crosshair's own tooltip
    }
    return QObject::eventFilter(watched, event);
}

void Crosshair::apply()
{
    for (ChartWidget *c : m_charts)
        c->setCrosshair(m_age);
    for (StateStrip *s : m_strips)
        s->setCrosshair(m_age);
    const QString text = m_onStrip ? m_onStrip->toolTipAt(m_age) : m_describe(m_age);
    if (text.isEmpty())
        QToolTip::hideText();
    else
        QToolTip::showText(m_global, text, m_parent);
}

void Crosshair::refresh()
{
    // Over a chart the tooltip stays as it was until the mouse moves.
    if (m_active && m_onStrip && !m_timer->isActive())
        apply();
}

void Crosshair::clear()
{
    for (ChartWidget *c : m_charts)
        c->setCrosshair(std::nan(""));
    for (StateStrip *s : m_strips)
        s->setCrosshair(std::nan(""));
    QToolTip::hideText();
}

void Crosshair::enableRanges(const RangeSource &source)
{
    m_source = std::make_unique<RangeSource>(source);
}

void Crosshair::setRangeStrip(StateStrip *strip)
{
    if (m_source)
        m_source->strip = strip;
}

void Crosshair::setRangeEnergy(const RangeEnergy &energy)
{
    if (m_source)
        m_source->energy = energy;
}

RangeWindow *Crosshair::openRange(double oldest, double newest)
{
    if (!m_source)
        return nullptr;
    auto *w = new RangeWindow(m_source.get(), oldest, newest, m_parent->window());
    m_windows.push_back(w);
    w->onChange([this]() { updateMarks(); });
    connect(w, &QObject::destroyed, this, [this, w]() {
        m_windows.erase(std::remove(m_windows.begin(), m_windows.end(), w), m_windows.end());
        updateMarks();
    });
    w->show();
    updateMarks();
    return w;
}

void Crosshair::updateMarks()
{
    std::vector<RangeMark> marks;
    for (const RangeWindow *w : m_windows)
        marks.push_back(w->mark());
    if (m_dragging && m_dragFrom != m_dragTo)
        marks.push_back({std::max(m_dragFrom, m_dragTo), std::min(m_dragFrom, m_dragTo), 0, true});
    for (ChartWidget *c : m_charts)
        c->setRangeMarks(marks);
    for (StateStrip *s : m_strips)
        s->setRangeMarks(marks);
}
