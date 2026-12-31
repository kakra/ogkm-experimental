// SPDX-License-Identifier: MIT
#include "sizehistogram.h"

#include "sensorcard.h"
#include "theme.h"

#include <QEvent>
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>

#include <algorithm>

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

    double most = 0;
    for (const Bucket &b : m_buckets)
        most = std::max(most, b.bytes);
    const double bw = plot.width() / count();
    const QColor bar = theme.color(Category::MemFree);
    p.setPen(QPen(theme.grid, 1));
    p.drawLine(QPointF(plot.left(), plot.bottom() + 0.5), QPointF(plot.right(), plot.bottom() + 0.5));
    for (size_t i = 0; i < m_buckets.size(); ++i) {
        const double x = plot.left() + double(i) * bw;
        if (m_buckets[i].count && most > 0) {
            // At least a sliver for a size with pieces, so it shows.
            const double h = std::max(1.5, plot.height() * m_buckets[i].bytes / most);
            p.fillRect(QRectF(x + bw * 0.15, plot.bottom() - h, bw * 0.7, h), bar);
        }
        p.setPen(theme.muted);
        p.drawText(QRectF(x, plot.bottom() + 2, bw, fm.height()), Qt::AlignCenter, m_buckets[i].label);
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
