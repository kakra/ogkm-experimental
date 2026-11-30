// SPDX-License-Identifier: MIT
#include "statusleds.h"

#include <QEvent>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QToolTip>

#include <cmath>

namespace {

constexpr double kDot = 8;      // LED diameter
constexpr double kDotGap = 5;   // between LED and label
constexpr double kItemGap = 12; // between items
constexpr double kPillPad = 8;  // inside a pill, left and right
constexpr double kPillGap = 8;  // between pills

// Shorter labels, or none, sit closer together.
double itemGap(LabelMode mode)
{
    switch (mode) {
    case LabelMode::Full:
        return kItemGap;
    case LabelMode::Short:
        return kItemGap * 2 / 3;
    case LabelMode::None:
        break;
    }
    return kItemGap / 2;
}

} // namespace

StatusLeds::StatusLeds(QWidget *parent)
    : QWidget(parent)
{
    // The hint is the width with short labels; spare room goes here and
    // brings the full labels back.
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

int StatusLeds::addLed(const QString &label, const QString &shortLabel, Category color,
                       int group)
{
    Item item;
    item.text = label;
    item.shortText = shortLabel;
    item.color = color;
    item.group = group;
    m_items.push_back(item);
    relayout();
    return int(m_items.size()) - 1;
}

int StatusLeds::addBadge()
{
    Item item;
    item.badge = true;
    item.visible = false;
    item.group = m_nextBadgeGroup--;    // a pill of its own
    m_items.push_back(item);
    relayout();
    return int(m_items.size()) - 1;
}

void StatusLeds::setLevel(int led, Activity::Level level)
{
    Item &item = m_items[size_t(led)];
    if (item.level == level)
        return;
    item.level = level;
    if (item.visible)
        update(QRectF(item.x, 0, item.width, height()).toAlignedRect());
}

void StatusLeds::setLedVisible(int led, bool visible)
{
    if (m_items[size_t(led)].visible == visible)
        return;
    m_items[size_t(led)].visible = visible;
    relayout();
}

void StatusLeds::setBadge(int badge, const QString &text)
{
    Item &item = m_items[size_t(badge)];
    const bool visible = !text.isEmpty();
    if (item.text == text && item.visible == visible)
        return;
    const bool resize = item.visible != visible
                        || QFontMetricsF(font()).horizontalAdvance(item.text)
                               != QFontMetricsF(font()).horizontalAdvance(text);
    item.text = text;
    item.visible = visible;
    if (resize)
        relayout();
    else
        update(QRectF(item.x, 0, item.width, height()).toAlignedRect());
}

void StatusLeds::setToolTipProvider(std::function<QString(int)> provider)
{
    m_toolTip = std::move(provider);
}

QString StatusLeds::label(const Item &item) const
{
    if (item.badge)
        return item.text;
    switch (m_mode) {
    case LabelMode::Full:
        return item.text;
    case LabelMode::Short:
        return item.shortText;
    case LabelMode::None:
        break;
    }
    return {};
}

double StatusLeds::itemWidth(const Item &item, LabelMode mode) const
{
    if (!item.visible)
        return 0;
    const QFontMetricsF fm(font());
    if (item.badge)
        return fm.horizontalAdvance(item.text);
    if (mode == LabelMode::None)
        return kDot;
    return kDot + kDotGap
           + fm.horizontalAdvance(mode == LabelMode::Full ? item.text : item.shortText);
}

double StatusLeds::layout(LabelMode mode, std::vector<Pill> *pills)
{
    if (pills)
        pills->clear();
    double x = 0;
    double pillStart = 0;
    bool pillBox = false;
    bool open = false;
    int group = 0;
    for (size_t index = 0; index < m_items.size(); ++index) {
        Item &item = m_items[index];
        const double w = itemWidth(item, mode);
        // With labels every LED has a pill of its own; the dots alone
        // share one per group, which keeps the minimum width small.
        const int itemGroup = mode == LabelMode::None ? item.group : int(index);
        if (pills) {
            item.x = x;
            item.width = w;
        }
        if (!item.visible)
            continue;
        if (!open || itemGroup != group) {
            if (open) {
                x += kPillPad;
                if (pills)
                    pills->push_back({pillStart, x, pillBox});
                x += kPillGap;
            }
            pillStart = x;
            pillBox = item.badge;
            x += kPillPad;
            open = true;
            group = itemGroup;
        } else {
            x += itemGap(mode);
        }
        if (pills)
            item.x = x;
        x += w;
    }
    if (open) {
        x += kPillPad;
        if (pills)
            pills->push_back({pillStart, x, pillBox});
    }
    return x;
}

double StatusLeds::totalWidth(LabelMode mode) const
{
    return const_cast<StatusLeds *>(this)->layout(mode, nullptr);
}

void StatusLeds::place()
{
    layout(m_mode, &m_pills);
}

void StatusLeds::relayout()
{
    m_mode = chooseLabelMode(width(), totalWidth(LabelMode::Full), totalWidth(LabelMode::Short));
    place();
    updateGeometry();
    update();
}

void StatusLeds::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    const LabelMode mode =
        chooseLabelMode(width(), totalWidth(LabelMode::Full), totalWidth(LabelMode::Short));
    if (mode == m_mode)
        return;
    m_mode = mode;
    place();
    update();
}

QSize StatusLeds::sizeHint() const
{
    return QSize(int(std::ceil(totalWidth(LabelMode::Short))), QFontMetrics(font()).height() + 8);
}

QSize StatusLeds::minimumSizeHint() const
{
    return QSize(int(std::ceil(totalWidth(LabelMode::None))), QFontMetrics(font()).height() + 8);
}

int StatusLeds::itemAt(const QPoint &pos) const
{
    for (size_t i = 0; i < m_items.size(); ++i) {
        const Item &item = m_items[i];
        if (item.visible && pos.x() >= item.x && pos.x() < item.x + item.width + kItemGap / 2)
            return int(i);
    }
    return -1;
}

void StatusLeds::mouseReleaseEvent(QMouseEvent *event)
{
    const int i = itemAt(event->position().toPoint());
    if (event->button() == Qt::LeftButton && i >= 0 && onClick)
        onClick(i);
    QWidget::mouseReleaseEvent(event);
}

bool StatusLeds::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int i = itemAt(help->pos());
        const QString text = i >= 0 && m_toolTip ? m_toolTip(i) : QString();
        if (text.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    if (event->type() == QEvent::FontChange)
        relayout();
    return QWidget::event(event);
}

void StatusLeds::paintEvent(QPaintEvent *)
{
    const Theme theme = Theme::fromPalette(palette());
    const QColor background = palette().color(QPalette::Window);
    QPainter p(this);
    for (const Pill &pill : m_pills)
        paintPill(p, this, QRectF(pill.left, 0, pill.right - pill.left, height()), pill.box ? 3 : -1);
    p.setRenderHint(QPainter::Antialiasing);
    const double cy = height() / 2.0;
    for (const auto &item : m_items) {
        if (!item.visible)
            continue;
        if (item.badge) {
            p.setPen(theme.text);
            p.drawText(QRectF(item.x, 0, item.width, height()), Qt::AlignCenter, item.text);
            continue;
        }
        QColor dot = theme.color(item.color);
        QColor text = theme.text;
        switch (item.level) {
        case Activity::Level::On:
            break;
        case Activity::Level::Afterglow: {
            // Half way between the LED colour and the background.
            dot = QColor::fromRgbF((dot.redF() + background.redF()) / 2,
                                   (dot.greenF() + background.greenF()) / 2,
                                   (dot.blueF() + background.blueF()) / 2);
            break;
        }
        case Activity::Level::Off:
            dot = theme.muted;
            dot.setAlphaF(0.35);
            text = theme.muted;
            break;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        p.drawEllipse(QRectF(item.x, cy - kDot / 2, kDot, kDot));
        if (m_mode == LabelMode::None)
            continue;
        p.setPen(text);
        p.drawText(QRectF(item.x + kDot + kDotGap, 0, item.width - kDot - kDotGap, height()),
                   Qt::AlignVCenter | Qt::AlignLeft, label(item));
    }
}

void paintPill(QPainter &p, const QWidget *widget, const QRectF &rect, double radiusLogical)
{
    const Theme theme = Theme::fromPalette(widget->palette());
    const QColor window = widget->palette().color(QPalette::Window);
    const QColor fill = theme.dark ? window.lighter(118) : window.darker(104);

    // Snap to the device pixels wholly inside the rect, the outline
    // centred on the outermost ones.
    p.save();
    const QTransform device = p.deviceTransform();
    const QRectF r = device.mapRect(rect);
    const double x0 = std::ceil(r.left() - 1e-6), y0 = std::ceil(r.top() - 1e-6);
    const double x1 = std::floor(r.right() + 1e-6), y1 = std::floor(r.bottom() + 1e-6);
    const QRectF pill(x0, y0, x1 - x0, y1 - y0);
    const double radius = radiusLogical < 0 ? pill.height() / 2
                                            : std::round(radiusLogical * device.m11());
    p.setWorldTransform(device.inverted());
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRoundedRect(pill, radius, radius);
    p.setPen(QPen(theme.frame, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), radius - 0.5, radius - 0.5);
    p.restore();
}


namespace {
constexpr double kSourceGap = 14;   // between sources with names
}

StatusSources::StatusSources(QWidget *parent)
    : QWidget(parent)
{
    // May be squeezed until updateStatusLayout() switches to LEDs alone.
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    setMouseTracking(true);
}

void StatusSources::mouseMoveEvent(QMouseEvent *event)
{
    const int i = sourceAt(event->position().x());
    const bool link = i >= 0 && !m_sources[size_t(i)].settings.isEmpty() && clicked;
    if (link)
        setCursor(Qt::PointingHandCursor);
    else
        unsetCursor();
    QWidget::mouseMoveEvent(event);
}

void StatusSources::mouseReleaseEvent(QMouseEvent *event)
{
    const int i = event->button() == Qt::LeftButton ? sourceAt(event->position().x()) : -1;
    if (i >= 0 && !m_sources[size_t(i)].settings.isEmpty() && clicked)
        clicked(m_sources[size_t(i)].settings);
    QWidget::mouseReleaseEvent(event);
}

void StatusSources::setSources(const std::vector<Source> &sources)
{
    bool same = sources.size() == m_sources.size();
    for (size_t i = 0; same && i < sources.size(); ++i)
        same = sources[i].name == m_sources[i].name && sources[i].state == m_sources[i].state
               && sources[i].toolTip == m_sources[i].toolTip && sources[i].settings == m_sources[i].settings;
    if (same)
        return;
    const bool resize = sources.size() != m_sources.size();
    m_sources = sources;
    if (resize)
        updateGeometry();
    update();
}

double StatusSources::width(bool names) const
{
    const QFontMetricsF fm(font());
    double w = 0;
    for (const auto &s : m_sources) {
        if (w > 0)
            w += names ? kSourceGap : kItemGap / 2;
        w += kDot + (names ? kDotGap + fm.horizontalAdvance(s.name) : 0);
    }
    return w;
}

void StatusSources::setShowNames(bool show)
{
    if (m_names == show)
        return;
    m_names = show;
    updateGeometry();
    update();
}

QSize StatusSources::sizeHint() const
{
    return QSize(int(std::ceil(width(m_names))), QFontMetrics(font()).height() + 8);
}

QSize StatusSources::minimumSizeHint() const
{
    return QSize(int(std::ceil(width(false))), QFontMetrics(font()).height() + 8);
}

int StatusSources::sourceAt(double pos) const
{
    const QFontMetricsF fm(font());
    const bool names = showNames();
    double x = QWidget::width() - width(names);
    for (size_t i = 0; i < m_sources.size(); ++i) {
        const double w = kDot + (names ? kDotGap + fm.horizontalAdvance(m_sources[i].name) : 0);
        const double gap = names ? kSourceGap : kItemGap / 2;
        if (pos >= x - gap / 2 && pos < x + w + gap / 2)
            return int(i);
        x += w + gap;
    }
    return -1;
}

bool StatusSources::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        auto *help = static_cast<QHelpEvent *>(event);
        const int i = sourceAt(help->pos().x());
        if (i < 0) {
            QToolTip::hideText();
        } else {
            const Source &s = m_sources[size_t(i)];
            const QString state = s.state == State::Ok         ? tr("available")
                                  : s.state == State::Missing  ? tr("not available")
                                  : s.state == State::Disabled ? tr("disabled")
                                                               : tr("failing");
            QString text = QStringLiteral("%1: %2").arg(s.name, state);
            if (!s.toolTip.isEmpty())
                text += QLatin1Char('\n') + s.toolTip;
            if (!s.settings.isEmpty() && clicked)
                text += QLatin1Char('\n') + tr("Click for the settings.");
            QToolTip::showText(help->globalPos(), text, this);
        }
        return true;
    }
    return QWidget::event(event);
}

void StatusSources::paintEvent(QPaintEvent *)
{
    const Theme theme = Theme::fromPalette(palette());
    const QFontMetricsF fm(font());
    const bool names = showNames();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double cy = height() / 2.0;
    // Right-aligned, next to the self CPU text.
    double x = QWidget::width() - width(names);
    for (const auto &s : m_sources) {
        QColor dot;
        switch (s.state) {
        case State::Ok:
            dot = theme.color(Category::Utilization);
            break;
        case State::Missing:
            dot = theme.muted;
            dot.setAlphaF(0.45);
            break;
        case State::Failing:
        case State::Disabled:
            dot = theme.color(Category::Pressure);
            break;
        }
        p.setPen(Qt::NoPen);
        p.setBrush(dot);
        p.drawEllipse(QRectF(x, cy - kDot / 2, kDot, kDot));
        x += kDot;
        if (names) {
            const double w = fm.horizontalAdvance(s.name);
            p.setPen(s.state == State::Missing ? theme.muted : theme.text);
            p.drawText(QRectF(x + kDotGap, 0, w + 1, height()), Qt::AlignVCenter | Qt::AlignLeft,
                       s.name);
            x += kDotGap + w + kSourceGap;
        } else {
            x += kItemGap / 2;
        }
    }
}
