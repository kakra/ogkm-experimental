// SPDX-License-Identifier: MIT
#include "statestrip.h"

#include <QPainter>
#include <QStringList>

#include "chartwidget.h"
#include "seriesstore.h"
#include "theme.h"

namespace {

constexpr int kRow = 6;     // px per row
constexpr int kGap = 1;     // between rows

// Opacity of a bucket's value in a row, 0..1.
double strength(const StateStrip::Row &row, const Bucket &b)
{
    switch (row.kind) {
    case StateStrip::Row::Kind::Share:
        return b.avg();
    case StateStrip::Row::Kind::PState:
        // P0 full, P12 and above faint.
        return std::clamp(1.0 - b.avg() / 12.0, 0.08, 1.0);
    case StateStrip::Row::Kind::Link: {
        const double gen = std::floor(b.last / 100);
        return std::clamp(gen / 5.0, 0.1, 1.0);
    }
    }
    return 0;
}

} // namespace

StateStrip::StateStrip(const ChartWidget *chart, std::vector<Row> rows, QWidget *parent)
    : QWidget(parent)
    , m_chart(chart)
    , m_rows(std::move(rows))
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

bool StateStrip::updateRows()
{
    const double span = m_chart->timeAxis().span;
    const int64_t now = m_chart->now();
    std::vector<size_t> visible;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const Row &row = m_rows[i];
        bool any = false;
        row.store->forEachNewestFirst([&](const Bucket &b, int) {
            if (any || b.empty() || double(now - b.end_ns) / 1e9 > span)
                return;
            // Shares count when nonzero; states always have something.
            any = row.kind != Row::Kind::Share || b.max > 0;
        });
        if (any)
            visible.push_back(i);
    }
    if (visible == m_visible)
        return false;
    m_visible = std::move(visible);
    setFixedHeight(int(m_visible.size()) * (kRow + kGap));
    updateGeometry();
    return true;
}

void StateStrip::setCrosshair(double age)
{
    if (std::isnan(age) && std::isnan(m_crosshair))
        return;
    m_crosshair = age;
    update();
}

QStringList StateStrip::rowNames() const
{
    QStringList names;
    for (size_t i : m_visible)
        names << m_rows[i].name;
    return names;
}

QString StateStrip::describe(double age) const
{
    const int64_t now = m_chart->now();
    QStringList lines;
    for (size_t i : m_visible) {
        const Row &row = m_rows[i];
        const Bucket *b = row.store->bucketAt(now, int64_t(age * 1e9));
        if (!b || b->empty())
            continue;
        switch (row.kind) {
        case Row::Kind::Share:
            if (b->max > 0)
                lines << QStringLiteral("%1 %2 %").arg(row.name).arg(b->avg() * 100, 0, 'f', 0);
            break;
        case Row::Kind::PState:
            lines << QStringLiteral("%1 P%2").arg(row.name).arg(b->last, 0, 'f', 0);
            break;
        case Row::Kind::Link: {
            const int v = int(b->last);
            lines << QStringLiteral("%1 Gen%2 x%3").arg(row.name).arg(v / 100).arg(v % 100);
            break;
        }
        }
    }
    return lines.join(QLatin1Char('\n'));
}

QSize StateStrip::sizeHint() const
{
    return {200, int(m_visible.size()) * (kRow + kGap)};
}

QSize StateStrip::minimumSizeHint() const
{
    return sizeHint();
}

void StateStrip::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const Theme theme = Theme::fromPalette(palette());
    p.fillRect(rect(), palette().color(QPalette::Base));
    const TimeAxis &axis = m_chart->timeAxis();
    const int64_t now = m_chart->now();
    const double w = width();
    int y = 0;
    for (size_t i : m_visible) {
        const Row &row = m_rows[i];
        QColor track = theme.inset;
        p.fillRect(QRectF(0, y, w, kRow), track);
        row.store->forEachNewestFirst([&](const Bucket &b, int) {
            if (b.empty())
                return;
            const double age = double(now - b.end_ns) / 1e9;
            if (age > axis.span)
                return;
            const double s = strength(row, b);
            if (s <= 0)
                return;
            const double x1 = axis.xOf(age) * w;
            const double x0 = axis.xOf(age + double(b.span_ns) / 1e9) * w;
            QColor c = theme.color(row.color);
            c.setAlphaF(s);
            p.fillRect(QRectF(x0, y, std::max(1.0, x1 - x0), kRow), c);
        });
        y += kRow + kGap;
    }
    if (!std::isnan(m_crosshair)) {
        const double x = std::round(axis.xOf(m_crosshair) * w) + 0.5;
        p.setPen(QPen(theme.text, 0));
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
    }
}
