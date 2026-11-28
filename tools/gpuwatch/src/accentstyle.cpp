// SPDX-License-Identifier: MIT
#include "accentstyle.h"

#include <QPainter>
#include <QStyleFactory>
#include <QStyleOption>
#include <QToolButton>

#include "theme.h"

AccentStyle::AccentStyle()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
}

void AccentStyle::drawPrimitive(PrimitiveElement element, const QStyleOption *option,
                                QPainter *painter, const QWidget *widget) const
{
    if (element != PE_PanelButtonTool) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }
    const Theme theme = Theme::fromPalette(option->palette);
    const QRectF r = QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    if (option->state & State_On) {
        const QColor accent = theme.color(Category::Clock);
        QColor fill = accent;
        fill.setAlphaF(0.25);
        painter->setPen(QPen(accent, 1));
        painter->setBrush(fill);
        painter->drawRoundedRect(r, 4, 4);
    } else if (option->state & (State_MouseOver | State_Sunken)) {
        QColor fill = theme.text;
        fill.setAlphaF(option->state & State_Sunken ? 0.16 : 0.08);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(r, 4, 4);
    }
    painter->restore();
}

void AccentStyle::drawComplexControl(ComplexControl control, const QStyleOptionComplex *option,
                                     QPainter *painter, const QWidget *widget) const
{
    const auto *button = qobject_cast<const QToolButton *>(widget);
    if (control != CC_ToolButton || !button) {
        QProxyStyle::drawComplexControl(control, option, painter, widget);
        return;
    }
    // Flat: the panel only when on, pressed or under the mouse.
    QStyleOptionToolButton opt = *qstyleoption_cast<const QStyleOptionToolButton *>(option);
    const Theme theme = Theme::fromPalette(opt.palette);
    if (button->isCheckable()) {
        const QColor text = (opt.state & State_On) ? theme.color(Category::Clock) : theme.muted;
        opt.palette.setColor(QPalette::ButtonText, text);
        opt.palette.setColor(QPalette::WindowText, text);
    }
    if (opt.state & (State_On | State_Sunken | State_MouseOver)) {
        QStyleOption panel(opt);
        panel.rect = subControlRect(CC_ToolButton, &opt, SC_ToolButton, widget);
        drawPrimitive(PE_PanelButtonTool, &panel, painter, widget);
    }
    QStyleOptionToolButton label = opt;
    label.state &= ~(State_Sunken | State_On | State_MouseOver | State_Raised);
    label.rect = subControlRect(CC_ToolButton, &opt, SC_ToolButton, widget);
    // The menu arrow of a button with a menu, as the style draws it.
    if (opt.features & QStyleOptionToolButton::HasMenu) {
        QStyleOption arrow(opt);
        const int size = pixelMetric(PM_MenuButtonIndicator, &opt, widget);
        arrow.rect = QRect(label.rect.right() - size + 2, label.rect.bottom() - size + 2, size - 4,
                           size - 4);
        QProxyStyle::drawPrimitive(PE_IndicatorArrowDown, &arrow, painter, widget);
    }
    drawControl(CE_ToolButtonLabel, &label, painter, widget);
}
