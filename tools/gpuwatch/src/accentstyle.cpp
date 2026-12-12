// SPDX-License-Identifier: MIT
#include "accentstyle.h"

#include <QPainter>
#include <QPainterPath>
#include <QStyleFactory>
#include <QStyleOption>
#include <QToolButton>

#include "theme.h"

AccentStyle::AccentStyle()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
}

namespace {

// A button that opens its menu at once and draws the arrow itself, not the
// split kind with its own arrow part.
bool hasInlineArrow(const QStyleOptionToolButton &opt)
{
    return (opt.features & QStyleOptionToolButton::HasMenu)
           && !(opt.features & QStyleOptionToolButton::MenuButtonPopup);
}

} // namespace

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
        const QColor accent = theme.color(Category::Accent);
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
        // Off in the text colour on the header's plates, else muted; the
        // accent's fill and outline tell on from off.
        const QColor off = button->property("gpuwatchPlate").toBool() ? opt.palette.color(QPalette::ButtonText)
                                                                      : theme.muted;
        const QColor text = (opt.state & State_On) ? theme.color(Category::Accent) : off;
        opt.palette.setColor(QPalette::ButtonText, text);
        opt.palette.setColor(QPalette::WindowText, text);
    }
    if (button->property("gpuwatchPlate").toBool()) {
        // Frosted over the ornament, also when off.
        QPainterPath plate;
        plate.addRoundedRect(QRectF(subControlRect(CC_ToolButton, &opt, SC_ToolButton, widget)), 5, 5);
        paintPlate(*painter, widget, plate);
    }
    if (opt.state & (State_On | State_Sunken | State_MouseOver)) {
        QStyleOption panel(opt);
        panel.rect = subControlRect(CC_ToolButton, &opt, SC_ToolButton, widget);
        drawPrimitive(PE_PanelButtonTool, &panel, painter, widget);
    }
    QStyleOptionToolButton label = opt;
    label.state &= ~(State_Sunken | State_On | State_MouseOver | State_Raised);
    label.rect = subControlRect(CC_ToolButton, &opt, SC_ToolButton, widget);
    // The menu arrow of a button with a menu, right of the text in the
    // room sizeFromContents added.
    if (hasInlineArrow(opt)) {
        const int size = pixelMetric(PM_MenuButtonIndicator, &opt, widget);
        QStyleOption arrow(opt);
        arrow.rect = QRect(label.rect.right() - size, label.rect.center().y() - size / 2 + 1, size - 2,
                           size - 2);
        QProxyStyle::drawPrimitive(PE_IndicatorArrowDown, &arrow, painter, widget);
        label.rect.adjust(0, 0, -(size - 2), 0);
    }
    // Dimmed (a choice Auto does not pick) unless checked or under the
    // mouse.
    const bool dim = button->property("gpuwatchDim").toBool() && !(opt.state & (State_On | State_MouseOver));
    painter->save();
    if (dim)
        painter->setOpacity(0.4);
    drawControl(CE_ToolButtonLabel, &label, painter, widget);
    painter->restore();
}

QSize AccentStyle::sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                                    const QWidget *widget) const
{
    QSize s = QProxyStyle::sizeFromContents(type, option, size, widget);
    if (type == CT_ToolButton && qobject_cast<const QToolButton *>(widget)) {
        if (const auto *opt = qstyleoption_cast<const QStyleOptionToolButton *>(option);
            opt && hasInlineArrow(*opt))
            s.rwidth() += pixelMetric(PM_MenuButtonIndicator, opt, widget) - 2;
    }
    return s;
}
