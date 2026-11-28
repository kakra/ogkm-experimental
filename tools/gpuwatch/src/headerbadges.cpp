// SPDX-License-Identifier: MIT
#include "headerbadges.h"

#include <QEvent>
#include <QHelpEvent>
#include <QPainter>
#include <QToolTip>

#include <cmath>

#include "theme.h"

namespace {

constexpr double kPad = 6;      // inside a box
constexpr double kLabelGap = 5; // label to box
constexpr double kGap = 14;     // between badges, and before the first
constexpr double kRadius = 4;   // logical px

} // namespace

HeaderBadges::HeaderBadges(QWidget *parent)
    : QWidget(parent)
{
    // Takes what is left; shows less when that is little.
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
}

int HeaderBadges::addBadge(const QString &label)
{
    m_badges.push_back({label, QString(), QString()});
    updateGeometry();
    return int(m_badges.size()) - 1;
}

void HeaderBadges::setValue(int badge, const QString &value, const QString &toolTip)
{
    Badge &b = m_badges[size_t(badge)];
    if (b.value == value && b.toolTip == toolTip)
        return;
    const bool resize = b.value.size() != value.size();
    b.value = value;
    b.toolTip = toolTip;
    if (resize)
        updateGeometry();
    update();
}

double HeaderBadges::totalWidth(Mode mode) const
{
    if (mode == Mode::None)
        return 0;
    const QFontMetricsF fm(font());
    double w = 0;
    for (const Badge &b : m_badges) {
        if (b.value.isEmpty())
            continue;
        w += kGap;
        if (mode == Mode::Full)
            w += fm.horizontalAdvance(b.label) + kLabelGap;
        w += fm.horizontalAdvance(b.value) + 2 * kPad;
    }
    return w;
}

HeaderBadges::Mode HeaderBadges::mode() const
{
    if (width() >= totalWidth(Mode::Full))
        return Mode::Full;
    if (width() >= totalWidth(Mode::Values))
        return Mode::Values;
    return Mode::None;
}

void HeaderBadges::place(Mode mode)
{
    const QFontMetricsF fm(font());
    double x = 0;
    for (Badge &b : m_badges) {
        b.x = b.width = 0;
        if (b.value.isEmpty() || mode == Mode::None)
            continue;
        x += kGap;
        b.x = x;
        if (mode == Mode::Full)
            x += fm.horizontalAdvance(b.label) + kLabelGap;
        x += fm.horizontalAdvance(b.value) + 2 * kPad;
        b.width = x - b.x;
    }
}

QSize HeaderBadges::sizeHint() const
{
    return QSize(int(std::ceil(totalWidth(Mode::Full))), QFontMetrics(font()).height() + 8);
}

QSize HeaderBadges::minimumSizeHint() const
{
    return QSize(0, QFontMetrics(font()).height() + 8);
}

bool HeaderBadges::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        place(mode());
        for (const Badge &b : m_badges) {
            if (b.width > 0 && help->pos().x() >= b.x && help->pos().x() < b.x + b.width) {
                QToolTip::showText(help->globalPos(), b.toolTip, this);
                return true;
            }
        }
        QToolTip::hideText();
        return true;
    }
    return QWidget::event(event);
}

void HeaderBadges::paintEvent(QPaintEvent *)
{
    const Mode m = mode();
    if (m == Mode::None)
        return;
    place(m);
    const Theme theme = Theme::fromPalette(palette());
    const QFontMetricsF fm(font());
    QPainter p(this);
    const QTransform device = p.deviceTransform();
    const double boxHeight = fm.height() + 6;
    const double top = (height() - boxHeight) / 2;
    for (const Badge &b : m_badges) {
        if (b.width <= 0)
            continue;
        double x = b.x;
        if (m == Mode::Full) {
            const double lw = fm.horizontalAdvance(b.label);
            p.setPen(theme.muted);
            p.drawText(QRectF(x, 0, lw + 1, height()), Qt::AlignVCenter | Qt::AlignLeft, b.label);
            x += lw + kLabelGap;
        }
        const double vw = fm.horizontalAdvance(b.value) + 2 * kPad;
        // The box on whole device pixels, its 1 px outline centred on the
        // outermost ones.
        const QRectF r = device.mapRect(QRectF(x, top, vw, boxHeight));
        const QRectF box(std::ceil(r.left() - 1e-6), std::ceil(r.top() - 1e-6),
                         std::floor(r.right() + 1e-6) - std::ceil(r.left() - 1e-6),
                         std::floor(r.bottom() + 1e-6) - std::ceil(r.top() - 1e-6));
        const double radius = std::round(kRadius * device.m11());
        p.save();
        p.setWorldTransform(device.inverted());
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(theme.frame, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), radius - 0.5, radius - 0.5);
        p.restore();
        p.setPen(theme.text);
        p.drawText(QRectF(x, top, vw, boxHeight), Qt::AlignCenter, b.value);
    }
}
