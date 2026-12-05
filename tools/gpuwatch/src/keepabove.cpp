// SPDX-License-Identifier: MIT
#include "keepabove.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QTimer>
#include <QWidget>

#include "kwinscript.h"

KeepAbove::KeepAbove(QWidget *window)
    : QObject(window)
    , m_window(window)
{
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("xcb")) {
        m_backend = Backend::X11;
    } else if (platform.startsWith(QLatin1String("wayland")) && KWinScript::isAvailable()) {
        m_backend = Backend::KWin;
    }
}

void KeepAbove::set(bool on)
{
    switch (m_backend) {
    case Backend::X11: {
        // Changing the flags hides the window; show it again.
        const bool visible = m_window->isVisible();
        m_window->setWindowFlag(Qt::WindowStaysOnTopHint, on);
        if (visible)
            m_window->show();
        break;
    }
    case Backend::KWin:
        setKWin(on);
        break;
    case Backend::None:
        break;
    }
}

void KeepAbove::setKWin(bool on)
{
    // A one-off script that sets keepAbove on our window, matched by pid,
    // unloaded again once KWin has run it.
    const qint64 pid = QCoreApplication::applicationPid();
    const QString name = QStringLiteral("gpuwatch-keepabove-%1").arg(pid);
    KWinScript::load(name,
                     QStringLiteral("for (const w of workspace.windowList())\n"
                                    "    if (w.pid == %1)\n"
                                    "        w.keepAbove = %2;\n")
                         .arg(pid)
                         .arg(on ? QStringLiteral("true") : QStringLiteral("false")),
                     this);
    QTimer::singleShot(2000, this, [name]() { KWinScript::unload(name); });
}
