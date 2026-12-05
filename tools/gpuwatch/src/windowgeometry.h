// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QPoint>
#include <QSize>
#include <QString>

class QTimer;
class QWidget;

// Keeps the window's size and position from one start to the next, in
// QSettings under window/. On X11 Qt knows both (saveGeometry). On
// Wayland a client only knows its size: under KWin a script that stays
// loaded while gpuwatch runs moves the window to its kept position at
// the start and reports the frame's position back over D-Bus, to the
// framePosition() method on gpuwatch's own bus connection. Elsewhere on
// Wayland the size and maximised state are kept and the compositor
// places the window.
class WindowGeometry : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.ogkm.gpuwatch.Window")

public:
    explicit WindowGeometry(QWidget *window);
    ~WindowGeometry() override;

    // Before the window is first shown: the kept geometry, else the
    // default size.
    void restore(const QSize &defaultSize);
    // What changed since the last save, now; at the end.
    void save();

public slots:
    // From the KWin script: "x y" of the frame.
    Q_SCRIPTABLE void framePosition(const QString &position);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Backend { Qt, KWin, SizeOnly };

    void startScript(bool moveTo, const QPoint &position);

    QWidget *m_window;
    Backend m_backend = Backend::Qt;
    QTimer *m_saveTimer = nullptr;
    QString m_scriptName;
    QPoint m_position;          // the frame's, as KWin last reported it
    bool m_havePosition = false;
    // Kept maximised: shown normal at the kept place first, so the place
    // is where it returns to, then maximised there.
    bool m_maximizeWhenPlaced = false;
};
