// SPDX-License-Identifier: MIT
#include "keepabove.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QWidget>

#include "kwinscript.h"
#include "windowplacement.h"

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

KeepAbove::~KeepAbove()
{
    if (!m_scriptName.isEmpty())
        KWinScript::unload(m_scriptName);
}

void KeepAbove::setKWin(bool on)
{
    // A script that sets keepAbove on our window, matched by pid: at once,
    // or once KWin has the window, which at a start under load comes
    // seconds after the window was shown. It stays loaded until the next
    // change or our end, like WindowGeometry's; load() replaces the one
    // before.
    const qint64 pid = QCoreApplication::applicationPid();
    m_scriptName = QStringLiteral("gpuwatch-keepabove-%1").arg(pid);
    if (!KWinScript::load(m_scriptName, QString::fromStdString(WindowPlacement::keepAboveScript(pid, on)), this))
        m_scriptName.clear();
}
