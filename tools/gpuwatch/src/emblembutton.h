// SPDX-License-Identifier: MIT
#pragma once

#include <QAbstractButton>
#include <QColor>
#include <QIcon>
#include <QImage>
#include <QPixmap>

class QVariantAnimation;

// The emblem in the header's left corner, in the colour of the GPU's
// vendor; a toggle. Up it shows as drawn; down a glow of the vendor's
// colour lies around it, fading in and out; under the mouse a faint one.
// Without an emblem (a GPU of no known vendor) it shows the fallback icon
// instead, with a tool button's box.
class EmblemButton : public QAbstractButton
{
public:
    // Room for the glow on each side of the emblem.
    static constexpr int kGlow = 6;

    explicit EmblemButton(QWidget *parent = nullptr);

    // The original artwork; cropped to its opaque part.
    void setEmblem(const QImage &image, const QColor &glow);
    void setFallbackIcon(const QIcon &icon);
    // The emblem's side in logical px, without the glow's room.
    void setSide(int side);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    // The emblem and its glow for the current size.
    void prepare(qreal dpr);

    QImage m_emblem;
    QColor m_glowColor;
    QIcon m_fallback;
    int m_side = 28;
    QPixmap m_scaled, m_glow;
    bool m_hover = false;
    double m_on = 0;     // 0 up .. 1 down, animated
    QVariantAnimation *m_fade = nullptr;
};
