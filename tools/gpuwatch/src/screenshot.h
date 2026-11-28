// SPDX-License-Identifier: MIT
#pragma once

#include <QDateTime>
#include <QImage>
#include <QPalette>
#include <QPixmap>
#include <QString>

// A page grab with a thin footer in the window colours that says what it
// shows, e.g. "gpuwatch · GPU 0 · GeForce RTX 3080 Ti · driver 620.73.04 ·
// 2026-11-28 00:10:05", so a screenshot in a bug report describes itself.
QImage composeScreenshot(const QPixmap &page, const QString &footer, const QPalette &palette);

// "gpuwatch-<page>-YYYYMMDD-HHMMSS.png", the page name in lower case with
// dashes for spaces.
QString screenshotFileName(const QString &page, const QDateTime &time);
