// SPDX-License-Identifier: MIT
#include "keepabove.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QGuiApplication>
#include <QTemporaryFile>
#include <QTimer>
#include <QWidget>

namespace {

const QString kService = QStringLiteral("org.kde.KWin");

} // namespace

KeepAbove::KeepAbove(QWidget *window)
    : QObject(window)
    , m_window(window)
{
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("xcb")) {
        m_backend = Backend::X11;
    } else if (platform.startsWith(QLatin1String("wayland"))) {
        const QDBusConnection bus = QDBusConnection::sessionBus();
        if (bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(kService))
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
    // A one-off script that sets keepAbove on our window, matched by pid:
    // loaded, run, and unloaded again once KWin has run it.
    auto *file = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/gpuwatch-keepabove-XXXXXX.js"),
                                    this);
    if (!file->open()) {
        delete file;
        return;
    }
    const qint64 pid = QCoreApplication::applicationPid();
    file->write(QStringLiteral("for (const w of workspace.windowList())\n"
                               "    if (w.pid == %1)\n"
                               "        w.keepAbove = %2;\n")
                    .arg(pid)
                    .arg(on ? QStringLiteral("true") : QStringLiteral("false"))
                    .toUtf8());
    file->flush();
    const QString name = QStringLiteral("gpuwatch-keepabove-%1").arg(pid);
    QDBusInterface scripting(kService, QStringLiteral("/Scripting"),
                             QStringLiteral("org.kde.kwin.Scripting"));
    scripting.call(QStringLiteral("unloadScript"), name);
    const QDBusReply<int> id = scripting.call(QStringLiteral("loadScript"), file->fileName(), name);
    if (id.isValid() && id.value() >= 0) {
        QDBusInterface script(kService, QStringLiteral("/Scripting/Script%1").arg(id.value()),
                              QStringLiteral("org.kde.kwin.Script"));
        script.call(QStringLiteral("run"));
    }
    QTimer::singleShot(2000, this, [file, name]() {
        QDBusInterface(kService, QStringLiteral("/Scripting"), QStringLiteral("org.kde.kwin.Scripting"))
            .call(QStringLiteral("unloadScript"), name);
        delete file;
    });
}
