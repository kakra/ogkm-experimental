// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>

class QWidget;

// Keeps a window above the others where the platform allows it: the
// WindowStaysOnTopHint on X11 (and XWayland), a one-off KWin script over
// D-Bus on Wayland under KWin, where xdg-shell has no way to ask. The
// backend is chosen once; others (e.g. Hyprland or Sway IPC) belong here.
class KeepAbove : public QObject
{
public:
    explicit KeepAbove(QWidget *window);

    bool isAvailable() const { return m_backend != Backend::None; }
    void set(bool on);

private:
    enum class Backend { None, X11, KWin };

    void setKWin(bool on);

    QWidget *m_window;
    Backend m_backend = Backend::None;
};
