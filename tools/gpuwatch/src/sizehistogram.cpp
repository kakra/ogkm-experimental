// SPDX-License-Identifier: MIT
#include "sizehistogram.h"

#include "sensorcard.h"
#include "theme.h"

#include <QEvent>
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>
#include <cmath>

QString formatBytes(double bytes)
{
    const double m = bytes / (1024.0 * 1024.0);
    if (m >= 1024)
        return QStringLiteral("%1 GiB").arg(m / 1024, 0, 'f', 2);
    if (m >= 10)
        return QStringLiteral("%1 MiB").arg(m, 0, 'f', 0);
    if (m >= 1)
        return QStringLiteral("%1 MiB").arg(m, 0, 'f', 2);
    return QStringLiteral("%1 KiB").arg(bytes / 1024, 0, 'f', 0);
}

SizeHistogram::SizeHistogram(QWidget *parent)
    : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMouseTracking(true);
}

void SizeHistogram::setTitle(const QString &title, const QString &pieces, const QString &note)
{
    m_title = title;
    m_pieces = pieces;
    m_note = note;
    update();
}

void SizeHistogram::setBuckets(std::vector<Bucket> buckets)
{
    const bool resized = buckets.size() != m_buckets.size();
    m_buckets = std::move(buckets);
    if (resized)
        updateGeometry();
    update();
}

void SizeHistogram::setMarks(std::vector<Mark> marks)
{
    m_marks = std::move(marks);
    update();
}

void SizeHistogram::setSeries(std::vector<Series> series, bool logScale)
{
    m_series = std::move(series);
    m_log = logScale;
    update();
}

int SizeHistogram::count() const
{
    return std::max<int>(int(m_buckets.size()), 1);
}

QSize SizeHistogram::sizeHint() const
{
    return {count() * 48 + 40, 80};
}

QSize SizeHistogram::minimumSizeHint() const
{
    return {count() * 30 + 40, 80};
}

QRectF SizeHistogram::plot() const
{
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    const QFontMetrics fm(small);
    return QRectF(14, 10 + fm.height() + 4, width() - 28, height() - 10 - 8 - 2 * fm.height() - 6);
}

void SizeHistogram::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    // paintCard() leaves the painter in device pixels.
    p.save();
    paintCard(p, this);
    p.restore();
    const Theme theme = Theme::fromPalette(palette());
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    p.setFont(small);
    const QFontMetrics fm(small);
    const QRectF plot = this->plot();
    const QRectF top(14, 10, width() - 28, fm.height());

    p.setPen(theme.muted);
    p.drawText(top, Qt::AlignLeft | Qt::AlignVCenter, m_title);

    // A bar's height: linear, or log10(1 + value) for values far apart.
    auto scaled = [this](double v) { return m_log ? std::log10(1 + std::max(v, 0.0)) : v; };
    double most = 0;
    for (const Bucket &b : m_buckets) {
        if (m_series.empty())
            most = std::max(most, b.bytes);
        for (double v : b.values)
            most = std::max(most, scaled(v));
    }
    const double bw = plot.width() / count();
    p.setPen(QPen(theme.grid, 1));
    p.drawLine(QPointF(plot.left(), plot.bottom() + 0.5), QPointF(plot.right(), plot.bottom() + 0.5));
    for (size_t i = 0; i < m_buckets.size(); ++i) {
        const double x = plot.left() + double(i) * bw;
        const Bucket &b = m_buckets[i];
        if (m_series.empty()) {
            if (b.count && most > 0) {
                // At least a sliver for a size with pieces, so it shows.
                const double h = std::max(1.5, plot.height() * b.bytes / most);
                p.fillRect(QRectF(x + bw * 0.15, plot.bottom() - h, bw * 0.7, h), theme.color(Category::MemFree));
            }
        } else {
            // A group of thin bars in 70 % of the class's width.
            const double each = bw * 0.7 / double(m_series.size());
            for (size_t k = 0; k < m_series.size() && k < b.values.size(); ++k) {
                if (b.values[k] <= 0 || most <= 0)
                    continue;
                const double h = std::max(1.5, plot.height() * scaled(b.values[k]) / most);
                p.fillRect(QRectF(x + bw * 0.15 + double(k) * each, plot.bottom() - h, std::max(1.0, each - 1), h),
                           theme.color(m_series[k].color));
            }
        }
        p.setPen(theme.muted);
        p.drawText(QRectF(x, plot.bottom() + 2, bw, fm.height()), Qt::AlignCenter, b.label);
    }

    // The series' key, right in the top line.
    if (!m_series.empty()) {
        const int box = fm.ascent() - 2;
        double right = top.right();
        for (auto it = m_series.rbegin(); it != m_series.rend(); ++it) {
            const double w = fm.horizontalAdvance(it->name);
            p.setPen(theme.muted);
            p.drawText(QRectF(right - w, top.top(), w, top.height()), Qt::AlignRight | Qt::AlignVCenter, it->name);
            p.fillRect(QRectF(right - w - 4 - box, top.top() + (top.height() - box) / 2.0, box, box),
                       theme.color(it->color));
            right -= w + 4 + box + 14;
        }
        return;
    }

    // The marks, on the same log scale as the sizes.
    if (!m_marks.empty()) {
        const QColor mark = theme.color(Category::EventFailure);
        QString labels;
        for (const Mark &m : m_marks) {
            const double x = plot.left() + std::clamp(m.position, 0.0, double(count())) * bw;
            p.setPen(QPen(mark, 1.5, Qt::DashLine));
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            labels += (labels.isEmpty() ? QString() : QStringLiteral(" · ")) + m.text;
        }
        p.setPen(mark);
        p.drawText(top, Qt::AlignRight | Qt::AlignVCenter, labels);
    } else if (!m_note.isEmpty()
               && fm.horizontalAdvance(m_title) + 24 + fm.horizontalAdvance(m_note) <= top.width()) {
        // Only where it fits beside the title; else in the last bar's tooltip.
        p.setPen(theme.muted);
        p.drawText(top, Qt::AlignRight | Qt::AlignVCenter, m_note);
    }
}

bool SizeHistogram::event(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(e);
        const QRectF plot = this->plot();
        const int i = int((help->pos().x() - plot.left()) / (plot.width() / count()));
        if (i < 0 || size_t(i) >= m_buckets.size() || plot.width() <= 0) {
            QToolTip::hideText();
            return true;
        }
        const Bucket &b = m_buckets[size_t(i)];
        if (!b.tip.isEmpty()) {
            QToolTip::showText(help->globalPos(), b.tip, this);
            return true;
        }
        const QString noun = m_pieces.left(1).toUpper() + m_pieces.mid(1);
        QString text = tr("<b>%1 of %2</b><br>%3 %4, %5 free")
                           .arg(noun, b.range)
                           .arg(b.count)
                           .arg(m_pieces, formatBytes(b.bytes));
        if (size_t(i) + 1 == m_buckets.size() && !m_note.isEmpty())
            text += QStringLiteral("<br>") + m_note;
        QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    return QWidget::event(e);
}
