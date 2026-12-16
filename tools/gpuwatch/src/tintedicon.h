// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QIcon>

// A monochrome theme icon in our colours, so it reads on a palette the
// icon theme does not follow: `off` for QIcon::Off (and for a button that
// is not checkable), `on` for QIcon::On, `disabled` for QIcon::Disabled.
// An invalid `on` or `disabled` colour falls back to `off`.
//
// The pixmaps are tinted when they are asked for, at the size and device
// pixel ratio they are drawn at, from the pixmap the icon itself gives
// for them; the theme's artwork for that size is what gets tinted.
QIcon tintedIcon(const QIcon &icon, const QColor &off, const QColor &on = QColor(),
                 const QColor &disabled = QColor());
