// SPDX-License-Identifier: MIT
#pragma once

#include <QProxyStyle>

// The platform style with flat tool buttons and a clear "on" state for
// checkable ones (Smooth, pause, pin, reference chips): on is a
// rounded fill at about 25 % and a 1 px outline in the accent colour with
// the text in it too; off is transparent with muted text (the header's, on
// their frosted plates, in the text colour); under the mouse
// a subtle fill. The platform's slightly darker "on" button is hard to
// tell from "off" on a dark palette.
//
// The base is always Fusion: styles like KDE's Union draw buttons and the
// status bar in the colours of the desktop's scheme and ignore the
// application palette, which breaks gpuwatch's own light and dark schemes
// (light buttons with white icons, a white status bar). Fusion follows the
// palette, the system's in the automatic scheme.
class AccentStyle : public QProxyStyle
{
public:
    AccentStyle();

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget = nullptr) const override;
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex *option,
                            QPainter *painter, const QWidget *widget = nullptr) const override;
    // Room for the menu arrow of a button that opens its menu at once:
    // Qt reserves it only for the split kind, so the arrow sat on the text.
    QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                           const QWidget *widget = nullptr) const override;
};
