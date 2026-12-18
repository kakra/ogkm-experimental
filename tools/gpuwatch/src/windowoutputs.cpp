// SPDX-License-Identifier: MIT
#include "windowoutputs.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDateTime>

#include "displayoutputs.h"
#include "kwinscript.h"
#include "windowplacement.h"

namespace {

const QString kPath = QStringLiteral("/org/ogkm/gpuwatch/Outputs");

} // namespace

WindowOutputs::WindowOutputs(display::Outputs &outputs, QObject *parent)
    : QObject(parent)
    , m_outputs(outputs)
{
    QDBusConnection bus = QDBusConnection::sessionBus();
    m_available = KWinScript::isAvailable() && bus.registerObject(kPath, this, QDBusConnection::ExportScriptableSlots);
    m_scriptName = QStringLiteral("gpuwatch-outputs-%1").arg(QCoreApplication::applicationPid());
}

WindowOutputs::~WindowOutputs()
{
    if (m_available)
        KWinScript::unload(m_scriptName);
}

WindowOutputs *WindowOutputs::of(display::Outputs &outputs)
{
    static WindowOutputs *one = new WindowOutputs(outputs, QCoreApplication::instance());
    return one;
}

void WindowOutputs::ask(int64_t pid)
{
    if (!m_available || pid <= 0)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (pid == m_askedPid && now - m_askedMs < kIntervalMs)
        return;
    m_askedPid = pid;
    m_askedMs = now;
    const WindowPlacement::ScriptTarget target{QDBusConnection::sessionBus().baseService().toStdString(),
                                               kPath.toStdString(), "org.ogkm.gpuwatch.Outputs", "windowOutputs"};
    if (!KWinScript::load(m_scriptName, QString::fromStdString(WindowPlacement::outputsScript({pid}, target)), this))
        m_available = false;
}

void WindowOutputs::windowOutputs(const QString &report)
{
    KWinScript::unload(m_scriptName);
    m_outputs.setWindows(display::parseWindows(report.toStdString()));
}
