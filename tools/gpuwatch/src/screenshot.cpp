// SPDX-License-Identifier: MIT
#include "screenshot.h"

#include <QFont>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QPainter>

#include <cmath>

#include "theme.h"

QImage composeScreenshot(const QPixmap &page, const QString &footer, const QPalette &palette)
{
    const qreal dpr = page.devicePixelRatio();
    QFont font = QGuiApplication::font();
    font.setPointSizeF(font.pointSizeF() * 0.85);
    const int footerHeight = int(std::ceil((QFontMetrics(font).height() + 12) * dpr));

    QImage image(page.width(), page.height() + footerHeight, QImage::Format_RGB32);
    image.setDevicePixelRatio(1.0);
    image.fill(palette.color(QPalette::Window));
    QPainter p(&image);
    // 1:1 in device pixels, at the grab's full resolution.
    QImage pixels = page.toImage();
    pixels.setDevicePixelRatio(1.0);
    p.drawImage(0, 0, pixels);
    // The footer: a hairline, then the text in the muted colour.
    const Theme theme = Theme::fromPalette(palette);
    p.fillRect(QRect(0, page.height(), image.width(), 1), theme.frame);
    p.scale(dpr, dpr);
    p.setFont(font);
    p.setPen(theme.muted);
    const QRectF text(12, page.height() / dpr, image.width() / dpr - 24, footerHeight / dpr);
    p.drawText(text, Qt::AlignVCenter | Qt::AlignLeft, footer);
    return image;
}

QString screenshotFileName(const QString &page, const QDateTime &time)
{
    QString name = page.toLower();
    name.replace(QLatin1Char(' '), QLatin1Char('-'));
    return QStringLiteral("gpuwatch-%1-%2.png").arg(name, time.toString(QStringLiteral("yyyyMMdd-HHmmss")));
}
