// SPDX-License-Identifier: MIT
#include "crosshair.h"

#include <QMouseEvent>
#include <QTimer>
#include <QToolTip>

#include <algorithm>
#include <cmath>

#include "chartwidget.h"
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

bool Crosshair::eventFilter(QObject *watched, QEvent *event)
{
    auto *widget = qobject_cast<QWidget *>(watched);
    if (event->type() == QEvent::MouseMove && widget && widget->width() > 0) {
        auto *move = static_cast<QMouseEvent *>(event);
        // Charts and strips span the same x range.
        const double x = std::clamp(move->position().x() / widget->width(), 0.0, 1.0);
        m_age = m_axis->timeAxis().ageOf(x);
        m_global = move->globalPosition().toPoint();
        if (!m_timer->isActive())
            m_timer->start();
    } else if (event->type() == QEvent::Leave) {
        m_timer->stop();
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
    QToolTip::showText(m_global, m_describe(m_age), m_parent);
}

void Crosshair::clear()
{
    for (ChartWidget *c : m_charts)
        c->setCrosshair(std::nan(""));
    for (StateStrip *s : m_strips)
        s->setCrosshair(std::nan(""));
    QToolTip::hideText();
}
