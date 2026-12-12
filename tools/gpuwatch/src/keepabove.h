// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>

class QWidget;

// Keeps a window above the others where the platform allows it: the
// WindowStaysOnTopHint on X11 (and XWayland), a KWin script over D-Bus on
// Wayland under KWin, where xdg-shell has no way to ask; the script waits
// for the window should KWin not have it yet. The backend is chosen once;
// others (e.g. Hyprland or Sway IPC) belong here.
class KeepAbove : public QObject
{
public:
    explicit KeepAbove(QWidget *window);
    ~KeepAbove() override;

    bool isAvailable() const { return m_backend != Backend::None; }
    void set(bool on);

private:
    enum class Backend { None, X11, KWin };

    void setKWin(bool on);

    QWidget *m_window;
    QString m_scriptName;   // the script loaded in KWin, empty for none
    Backend m_backend = Backend::None;
};
