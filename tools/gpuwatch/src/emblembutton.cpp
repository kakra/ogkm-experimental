// SPDX-License-Identifier: MIT
#include "emblembutton.h"

#include <QEnterEvent>
#include <QPainter>
#include <QRadialGradient>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kFadeMs = 180;

// The bounding square of the pixels at least half opaque, centred on them.
QImage cropToEmblem(const QImage &source)
{
    const QImage image = source.convertToFormat(QImage::Format_ARGB32);
    int left = image.width(), top = image.height(), right = -1, bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(line[x]) < 128)
                continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    if (right < 0)
        return image;
    const int side = std::max(right - left, bottom - top) + 1;
    const int cx = (left + right + 1) / 2, cy = (top + bottom + 1) / 2;
    return image.copy(cx - side / 2, cy - side / 2, side, side);
}

} // namespace

EmblemButton::EmblemButton(QWidget *parent)
    : QAbstractButton(parent)
{
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_fade = new QVariantAnimation(this);
    m_fade->setDuration(kFadeMs);
    m_fade->setEasingCurve(QEasingCurve::InOutQuad);
    connect(m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        m_on = v.toDouble();
        update();
    });
    connect(this, &QAbstractButton::toggled, this, [this](bool on) {
        m_fade->stop();
        m_fade->setStartValue(m_on);
        m_fade->setEndValue(on ? 1.0 : 0.0);
        // Not when set while hidden, e.g. by another GPU's view.
        if (isVisible())
            m_fade->start();
        else
            m_on = on ? 1 : 0;
    });
}

void EmblemButton::setEmblem(const QImage &image, const QColor &glow)
{
    m_emblem = image.isNull() ? QImage() : cropToEmblem(image);
    m_glowColor = glow;
    m_scaled = m_glow = QPixmap();
    update();
}

void EmblemButton::setFallbackIcon(const QIcon &icon)
{
    m_fallback = icon;
    update();
}

void EmblemButton::setSide(int side)
{
    if (m_side == side)
        return;
    m_side = side;
    m_scaled = m_glow = QPixmap();
    updateGeometry();
    update();
}

QSize EmblemButton::sizeHint() const
{
    return {m_side + 2 * kGlow, m_side + 2 * kGlow};
}

QSize EmblemButton::minimumSizeHint() const
{
    return sizeHint();
}

void EmblemButton::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    update();
    QAbstractButton::enterEvent(event);
}

void EmblemButton::leaveEvent(QEvent *event)
{
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void EmblemButton::prepare(qreal dpr)
{
    if (!m_scaled.isNull() && m_scaled.devicePixelRatio() == dpr)
        return;
    // Downscaled by area averaging, as the corner ornament.
    const int px = int(std::round(m_side * dpr));
    const QImage scaled = m_emblem.scaled(px, px, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_scaled = QPixmap::fromImage(scaled);
    m_scaled.setDevicePixelRatio(dpr);
    // The glow: the emblem's shape in the vendor's colour, blurred by
    // scaling it down to a quarter and up again, twice.
    const int margin = int(std::round(kGlow * dpr));
    QImage shape(px + 2 * margin, px + 2 * margin, QImage::Format_ARGB32_Premultiplied);
    shape.fill(Qt::transparent);
    {
        QPainter p(&shape);
        p.drawImage(margin, margin, scaled);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(shape.rect(), m_glowColor);
    }
    const QSize full = shape.size();
    for (int i = 0; i < 2; ++i)
        shape = shape.scaled(std::max(1, full.width() / 4), std::max(1, full.height() / 4), Qt::IgnoreAspectRatio,
                             Qt::SmoothTransformation)
                    .scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_glow = QPixmap::fromImage(shape);
    m_glow.setDevicePixelRatio(dpr);
}

void EmblemButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRect box(kGlow, kGlow, m_side, m_side);
    if (m_emblem.isNull()) {
        // A tool button's look: a faint box when down or under the mouse.
        if (isChecked() || m_hover) {
            QColor back = palette().color(QPalette::WindowText);
            back.setAlphaF(isChecked() ? 0.16f : 0.08f);
            p.setPen(Qt::NoPen);
            p.setBrush(back);
            p.drawRoundedRect(QRectF(box), 4, 4);
        }
        const int icon = std::min(m_side, 22);
        m_fallback.paint(&p, QRect(box.center().x() - icon / 2 + 1, box.center().y() - icon / 2 + 1, icon, icon));
        return;
    }
    prepare(devicePixelRatioF());
    // The glow behind it: full while down, faint under the mouse. Drawn
    // twice at full strength, as the blur thins it.
    const double glow = std::min(1.0, m_on + (m_hover ? 0.35 : 0));
    if (glow > 0 && m_glowColor.isValid()) {
        p.setOpacity(glow);
        p.drawPixmap(0, 0, m_glow);
        if (glow > 0.5) {
            p.setOpacity((glow - 0.5) * 2);
            p.drawPixmap(0, 0, m_glow);
        }
        p.setOpacity(1);
    }
    p.drawPixmap(box.topLeft(), m_scaled);
}
