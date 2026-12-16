// SPDX-License-Identifier: MIT
#include "tintedicon.h"

#include <QIconEngine>
#include <QPainter>
#include <QPixmap>
#include <QPixmapCache>

namespace {

// Tints when a pixmap is asked for, not before: a set of pixmaps made at
// one device pixel ratio is wrong at another, and the icon theme can have
// different artwork for the sizes in between (Breeze's camera-photo is a
// monochrome outline up to 22 px and a full-colour camera from 24 px on,
// which tinted becomes a filled block).
class TintedIconEngine : public QIconEngine
{
public:
    TintedIconEngine(const QIcon &icon, const QColor &off, const QColor &on, const QColor &disabled)
        : m_icon(icon), m_off(off), m_on(on.isValid() ? on : off), m_disabled(disabled.isValid() ? disabled : off)
    {
    }

    QIconEngine *clone() const override { return new TintedIconEngine(*this); }
    QString key() const override { return QStringLiteral("gpuwatch-tinted"); }
    bool isNull() override { return m_icon.isNull(); }
    QString iconName() override { return m_icon.name(); }

    QSize actualSize(const QSize &size, QIcon::Mode, QIcon::State) override
    {
        return m_icon.actualSize(size);
    }

    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override { return m_icon.availableSizes(); }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        const QColor color = mode == QIcon::Disabled ? m_disabled : state == QIcon::On ? m_on : m_off;
        // With the theme's name: a theme icon keeps its cache key when
        // the theme changes.
        const QString cacheKey = QStringLiteral("gpuwatch-tinted-%1-%2-%3x%4@%5-%6")
                                     .arg(QIcon::themeName())
                                     .arg(m_icon.cacheKey())
                                     .arg(size.width())
                                     .arg(size.height())
                                     .arg(scale)
                                     .arg(color.rgba(), 8, 16, QLatin1Char('0'));
        QPixmap pm;
        if (QPixmapCache::find(cacheKey, &pm))
            return pm;
        // Always the Normal, Off pixmap of the source: its own Disabled
        // one is greyed, which the tint would undo anyway.
        pm = m_icon.pixmap(size, scale, QIcon::Normal, QIcon::Off);
        if (pm.isNull())
            return pm;
        QPainter p(&pm);
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(QRectF(QPointF(0, 0), pm.deviceIndependentSize()), color);
        p.end();
        QPixmapCache::insert(cacheKey, pm);
        return pm;
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override
    {
        const qreal scale = painter->device()->devicePixelRatio();
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, scale));
    }

private:
    QIcon m_icon;
    QColor m_off, m_on, m_disabled;
};

} // namespace

QIcon tintedIcon(const QIcon &icon, const QColor &off, const QColor &on, const QColor &disabled)
{
    if (icon.isNull())
        return icon;
    return QIcon(new TintedIconEngine(icon, off, on, disabled));
}
