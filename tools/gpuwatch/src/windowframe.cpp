// SPDX-License-Identifier: MIT
#include "windowframe.h"

#include <QApplication>
#include <QEnterEvent>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWindow>

#include <algorithm>
#include <cmath>

#include "theme.h"

namespace {

constexpr int kResizeMargin = 6;        // logical px; 12 in the corners

// The device rectangle of whole pixels inside a widget's rectangle.
QRectF innerPixels(const QTransform &device, const QRectF &rect)
{
    const QRectF r = device.mapRect(rect);
    const double x0 = std::ceil(r.left() - 1e-6), y0 = std::ceil(r.top() - 1e-6);
    const double x1 = std::floor(r.right() + 1e-6), y1 = std::floor(r.bottom() + 1e-6);
    return QRectF(x0, y0, x1 - x0, y1 - y0);
}

// A rectangle with rounded top corners only.
QPainterPath topRounded(const QRectF &r, double radius)
{
    QPainterPath path;
    path.moveTo(r.left(), r.bottom());
    path.lineTo(r.left(), r.top() + radius);
    path.arcTo(QRectF(r.left(), r.top(), 2 * radius, 2 * radius), 180, -90);
    path.lineTo(r.right() - radius, r.top());
    path.arcTo(QRectF(r.right() - 2 * radius, r.top(), 2 * radius, 2 * radius), 90, -90);
    path.lineTo(r.right(), r.bottom());
    return path;
}

// Draws the window border over everything, not taking any input.
class Overlay : public QWidget
{
public:
    explicit Overlay(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        const QTransform device = p.deviceTransform();
        const QRectF px = innerPixels(device, QRectF(rect()));
        const double radius = std::round(WindowFrame::kRadius * device.m11());
        p.setWorldTransform(device.inverted());
        p.setRenderHint(QPainter::Antialiasing);
        // The outline centred on the outermost pixels: straight edges are
        // exactly one pixel; the bottom edge is closed separately.
        const QRectF line = px.adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath path = topRounded(line, radius - 0.5);
        path.closeSubpath();
        p.setPen(QPen(Theme::fromPalette(palette()).frame, 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
};

// An invisible strip or corner along the window edge that resizes the
// window through the compositor. Its own widget, so the cursor shape is
// always right and the press always reaches it, whatever lies below.
class Grip : public QWidget
{
public:
    Grip(Qt::Edges edges, QWidget *window)
        : QWidget(window)
        , m_edges(edges)
    {
        setAttribute(Qt::WA_NoSystemBackground);
        const bool diagonal = (edges & (Qt::LeftEdge | Qt::RightEdge)) && (edges & (Qt::TopEdge | Qt::BottomEdge));
        if (diagonal)
            setCursor(edges == (Qt::LeftEdge | Qt::TopEdge) || edges == (Qt::RightEdge | Qt::BottomEdge)
                          ? Qt::SizeFDiagCursor
                          : Qt::SizeBDiagCursor);
        else
            setCursor(edges & (Qt::LeftEdge | Qt::RightEdge) ? Qt::SizeHorCursor : Qt::SizeVerCursor);
    }

    Qt::Edges edges() const { return m_edges; }

protected:
    void paintEvent(QPaintEvent *) override {}
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && window()->windowHandle())
            window()->windowHandle()->startSystemResize(m_edges);
    }

private:
    Qt::Edges m_edges;
};

} // namespace

Separator::Separator(QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(3, 20);
}

QSize Separator::sizeHint() const
{
    return {3, 20};
}

void Separator::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QTransform device = p.deviceTransform();
    const QRectF r = device.mapRect(QRectF(rect()));
    // The pixel column at the centre, whole rows top to bottom.
    const int x = int(std::floor(r.center().x()));
    const int y0 = int(std::ceil(r.top() - 1e-6)), y1 = int(std::floor(r.bottom() + 1e-6));
    p.setWorldTransform(device.inverted());
    p.fillRect(QRect(x, y0, 1, y1 - y0), Theme::fromPalette(palette()).frame);
}

WindowButton::WindowButton(Kind kind, QWidget *parent)
    : QAbstractButton(parent)
    , m_kind(kind)
{
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::ArrowCursor);
}

void WindowButton::setKind(Kind kind)
{
    m_kind = kind;
    update();
}

QSize WindowButton::sizeHint() const
{
    return {28, 28};
}

void WindowButton::enterEvent(QEnterEvent *event)
{
    m_hover = true;
    update();
    QAbstractButton::enterEvent(event);
}

void WindowButton::leaveEvent(QEvent *event)
{
    m_hover = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void WindowButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const Theme theme = Theme::fromPalette(palette());
    QColor glyph = palette().color(QPalette::ButtonText);
    const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
    const double side = std::min(r.width(), r.height());
    const QRectF circle(r.center().x() - side / 2, r.center().y() - side / 2, side, side);
    {
        // Frosted over the ornament, as the header's other buttons.
        QPainterPath plate;
        plate.addEllipse(circle);
        paintPlate(p, this, plate);
    }
    if (m_hover || isDown() || hasFocus()) {
        QColor fill;
        if (m_kind == Kind::Close) {
            fill = QColor(QStringLiteral("#da4453"));
            glyph = Qt::white;
        } else {
            fill = theme.text;
            fill.setAlphaF(isDown() ? 0.18 : 0.10);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawEllipse(circle);
    }
    p.setPen(QPen(glyph, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    const QPointF c = circle.center();
    const double g = 4.5;   // half size of the glyph
    switch (m_kind) {
    case Kind::Minimize:
        p.drawLine(QPointF(c.x() - g, c.y() + 1), QPointF(c.x() + g, c.y() + 1));
        break;
    case Kind::Maximize:
        p.drawRect(QRectF(c.x() - g, c.y() - g, 2 * g, 2 * g));
        break;
    case Kind::Restore:
        p.drawRect(QRectF(c.x() - g, c.y() - g + 2, 2 * g - 2, 2 * g - 2));
        p.drawPolyline(QPolygonF{{c.x() - g + 2, c.y() - g}, {c.x() + g, c.y() - g},
                                 {c.x() + g, c.y() + g - 2}});
        break;
    case Kind::Close:
        p.drawLine(QPointF(c.x() - g, c.y() - g), QPointF(c.x() + g, c.y() + g));
        p.drawLine(QPointF(c.x() - g, c.y() + g), QPointF(c.x() + g, c.y() - g));
        break;
    }
}

WindowFrame::WindowFrame(QMainWindow *window, std::vector<QWidget *> dragAreas)
    : QObject(window)
    , m_window(window)
    , m_dragAreas(std::move(dragAreas))
{
    m_overlay = new Overlay(window);
    for (Qt::Edges edges : {Qt::Edges(Qt::LeftEdge), Qt::Edges(Qt::RightEdge), Qt::Edges(Qt::TopEdge),
                            Qt::Edges(Qt::BottomEdge), Qt::LeftEdge | Qt::TopEdge,
                            Qt::RightEdge | Qt::TopEdge, Qt::LeftEdge | Qt::BottomEdge,
                            Qt::RightEdge | Qt::BottomEdge})
        m_grips.push_back(new Grip(edges, window));
    window->installEventFilter(this);
    for (QWidget *area : m_dragAreas)
        area->installEventFilter(this);
    updateOverlay();
}

void WindowFrame::addDragAreas(const std::vector<QWidget *> &areas)
{
    for (QWidget *area : areas) {
        m_dragAreas.push_back(area);
        area->installEventFilter(this);
    }
}

bool WindowFrame::isFramed() const
{
    return !(m_window->windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen));
}

void WindowFrame::updateOverlay()
{
    m_overlay->setGeometry(m_window->rect());
    m_overlay->setVisible(isFramed());
    m_overlay->raise();
    // Grips: kResizeMargin px along the edges, twice that in the corners,
    // above everything else.
    const int m = kResizeMargin;
    const int w = m_window->width(), h = m_window->height(), c = 2 * m;
    for (QWidget *widget : m_grips) {
        auto *grip = static_cast<Grip *>(widget);
        const Qt::Edges e = grip->edges();
        QRect r;
        if (e == Qt::LeftEdge)
            r = QRect(0, c, m, h - 2 * c);
        else if (e == Qt::RightEdge)
            r = QRect(w - m, c, m, h - 2 * c);
        else if (e == Qt::TopEdge)
            r = QRect(c, 0, w - 2 * c, m);
        else if (e == Qt::BottomEdge)
            r = QRect(c, h - m, w - 2 * c, m);
        else
            r = QRect(e & Qt::LeftEdge ? 0 : w - c, e & Qt::TopEdge ? 0 : h - c, c, c);
        grip->setGeometry(r);
        grip->setVisible(isFramed());
        grip->raise();
    }
}

bool WindowFrame::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_window) {
        if (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange
            || event->type() == QEvent::ChildAdded)
            updateOverlay();
        return false;
    }

    auto *widget = qobject_cast<QWidget *>(watched);
    if (!widget)
        return false;

    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        // Not moved on the press: on Wayland the compositor then takes the
        // pointer, and the second click of a double click never comes.
        auto *press = static_cast<QMouseEvent *>(event);
        if (press->button() == Qt::LeftButton
            && std::find(m_dragAreas.begin(), m_dragAreas.end(), widget) != m_dragAreas.end()
            && m_window->windowHandle() && !m_window->isFullScreen()) {
            m_pressed = widget;
            m_pressAt = press->globalPosition();
            return true;
        }
        break;
    }
    case QEvent::MouseMove: {
        auto *move = static_cast<QMouseEvent *>(event);
        if (widget == m_pressed && (move->buttons() & Qt::LeftButton)
            && (move->globalPosition() - m_pressAt).manhattanLength() >= QApplication::startDragDistance()) {
            m_pressed = nullptr;
            if (m_window->windowHandle())
                m_window->windowHandle()->startSystemMove();
            return true;
        }
        break;
    }
    case QEvent::MouseButtonRelease:
        if (widget == m_pressed)
            m_pressed = nullptr;
        break;
    case QEvent::MouseButtonDblClick: {
        auto *click = static_cast<QMouseEvent *>(event);
        if (click->button() == Qt::LeftButton
            && std::find(m_dragAreas.begin(), m_dragAreas.end(), widget) != m_dragAreas.end()
            && !m_window->isFullScreen()) {
            if (m_window->isMaximized())
                m_window->showNormal();
            else
                m_window->showMaximized();
            return true;
        }
        break;
    }
    default:
        break;
    }
    return false;
}
