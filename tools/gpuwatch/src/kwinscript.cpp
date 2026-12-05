// SPDX-License-Identifier: MIT
#include "kwinscript.h"

#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QTemporaryFile>
#include <QTimer>

namespace {

const QString kService = QStringLiteral("org.kde.KWin");

QDBusInterface scripting()
{
    return QDBusInterface(kService, QStringLiteral("/Scripting"), QStringLiteral("org.kde.kwin.Scripting"));
}

} // namespace

namespace KWinScript {

bool isAvailable()
{
    const QDBusConnection bus = QDBusConnection::sessionBus();
    return bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(kService);
}

bool load(const QString &name, const QString &text, QObject *owner)
{
    auto *file = new QTemporaryFile(QDir::tempPath() + QStringLiteral("/%1-XXXXXX.js").arg(name), owner);
    if (!file->open()) {
        delete file;
        return false;
    }
    file->write(text.toUtf8());
    file->flush();
    unload(name);
    const QDBusReply<int> id = scripting().call(QStringLiteral("loadScript"), file->fileName(), name);
    const bool ok = id.isValid() && id.value() >= 0;
    if (ok)
        QDBusInterface(kService, QStringLiteral("/Scripting/Script%1").arg(id.value()),
                       QStringLiteral("org.kde.kwin.Script"))
            .call(QStringLiteral("run"));
    QTimer::singleShot(2000, file, [file]() { delete file; });
    return ok;
}

void unload(const QString &name)
{
    scripting().call(QStringLiteral("unloadScript"), name);
}

} // namespace KWinScript
