// SPDX-License-Identifier: MIT
#include "windowgeometry.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QWidget>

#include <vector>

#include "kwinscript.h"
#include "windowplacement.h"

namespace {

const QString kGeometry = QStringLiteral("window/geometry");
const QString kSize = QStringLiteral("window/size");
const QString kPosition = QStringLiteral("window/position");
const QString kMaximized = QStringLiteral("window/maximized");
const QString kPath = QStringLiteral("/org/ogkm/gpuwatch/Window");

std::vector<WindowPlacement::Rect> screenRects()
{
    std::vector<WindowPlacement::Rect> rects;
    for (const QScreen *s : QGuiApplication::screens()) {
        const QRect g = s->geometry();
        rects.push_back({g.x(), g.y(), g.width(), g.height()});
    }
    return rects;
}

} // namespace

WindowGeometry::WindowGeometry(QWidget *window)
    : QObject(window)
    , m_window(window)
{
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) {
        m_backend = Backend::SizeOnly;
        QDBusConnection bus = QDBusConnection::sessionBus();
        if (KWinScript::isAvailable()
            && bus.registerObject(kPath, this, QDBusConnection::ExportScriptableSlots))
            m_backend = Backend::KWin;
    }
    // Moving and resizing come in bursts; save once they have settled.
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(500);
    connect(m_saveTimer, &QTimer::timeout, this, &WindowGeometry::save);
    m_window->installEventFilter(this);
}

WindowGeometry::~WindowGeometry()
{
    if (!m_scriptName.isEmpty())
        KWinScript::unload(m_scriptName);
}

void WindowGeometry::restore(const QSize &defaultSize)
{
    QSettings settings;
    if (m_backend == Backend::Qt) {
        if (!m_window->restoreGeometry(settings.value(kGeometry).toByteArray()))
            m_window->resize(defaultSize);
        return;
    }

    const std::vector<WindowPlacement::Rect> screens = screenRects();
    const QSize kept = settings.value(kSize).toSize();
    const auto size = WindowPlacement::fitSize(kept.width(), kept.height(), screens);
    m_window->resize(size ? QSize(size->width, size->height) : defaultSize);
    const bool maximized = settings.value(kMaximized, false).toBool();

    std::optional<WindowPlacement::Rect> place;
    if (m_backend == Backend::KWin && size && settings.contains(kPosition)) {
        const QPoint p = settings.value(kPosition).toPoint();
        place = WindowPlacement::fitOnScreen({p.x(), p.y(), size->width, size->height}, screens);
        if (place)
            m_window->resize(place->width, place->height);
    }
    if (maximized) {
        if (place)
            m_maximizeWhenPlaced = true;
        else
            m_window->setWindowState(m_window->windowState() | Qt::WindowMaximized);
    }
    if (m_backend == Backend::KWin)
        startScript(bool(place), place ? QPoint(place->x, place->y) : QPoint());
}

void WindowGeometry::startScript(bool moveTo, const QPoint &position)
{
    const qint64 pid = QCoreApplication::applicationPid();
    m_scriptName = QStringLiteral("gpuwatch-geometry-%1").arg(pid);
    const WindowPlacement::ScriptTarget target{
        QDBusConnection::sessionBus().baseService().toStdString(), kPath.toStdString(),
        "org.ogkm.gpuwatch.Window", "framePosition"};
    std::optional<WindowPlacement::Rect> to;
    if (moveTo)
        to = WindowPlacement::Rect{position.x(), position.y(), 0, 0};
    if (!KWinScript::load(m_scriptName, QString::fromStdString(WindowPlacement::kwinScript(pid, to, target)),
                          this)) {
        m_scriptName.clear();
        m_backend = Backend::SizeOnly;
    }
    if (m_maximizeWhenPlaced) {
        if (m_scriptName.isEmpty()) {
            m_maximizeWhenPlaced = false;
            m_window->setWindowState(m_window->windowState() | Qt::WindowMaximized);
        } else {
            // Should the script not report, maximised all the same.
            QTimer::singleShot(3000, this, [this]() { framePosition(QString()); });
        }
    }
}

void WindowGeometry::framePosition(const QString &position)
{
    int x = 0;
    int y = 0;
    if (WindowPlacement::parsePosition(position.toStdString(), x, y)) {
        m_position = QPoint(x, y);
        m_havePosition = true;
        m_saveTimer->start();
    }
    if (m_maximizeWhenPlaced) {
        m_maximizeWhenPlaced = false;
        m_window->showMaximized();
    }
}

void WindowGeometry::save()
{
    m_saveTimer->stop();
    const Qt::WindowStates state = m_window->windowState();
    // Fullscreen is for the moment; the geometry before it stays kept.
    if (state & Qt::WindowFullScreen)
        return;
    QSettings settings;
    if (m_backend == Backend::Qt) {
        settings.setValue(kGeometry, m_window->saveGeometry());
        return;
    }
    // Not yet maximised as kept: that is still to come.
    settings.setValue(kMaximized, bool(state & Qt::WindowMaximized) || m_maximizeWhenPlaced);
    // Maximised, the size and place it returns to are those kept.
    if (state & Qt::WindowMaximized)
        return;
    settings.setValue(kSize, m_window->size());
    if (m_havePosition)
        settings.setValue(kPosition, m_position);
}

bool WindowGeometry::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window) {
        switch (event->type()) {
        case QEvent::Move:
        case QEvent::Resize:
        case QEvent::WindowStateChange:
            if (m_window->isVisible())
                m_saveTimer->start();
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
}
