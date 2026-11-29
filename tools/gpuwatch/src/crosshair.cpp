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
