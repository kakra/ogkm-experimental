// SPDX-License-Identifier: MIT
#include "sensorcard.h"

#include <algorithm>

#include <QEnterEvent>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include <cmath>
#include <functional>

#include "chartwidget.h"
#include "theme.h"

namespace sensorcard {

// The key above a value: a short line in the series colour, solid for the
// first series and dotted for the second (as their average lines), and a
// short name. Without a name it only keeps its height, so all card headers
// are equally high.
class Key : public QWidget
{
public:
    explicit Key(QWidget *parent)
        : QWidget(parent)
    {
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * 0.8);
        setFont(small);
        setFixedHeight(fontMetrics().height());
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    void set(const QString &name, const QColor &color, bool dotted)
    {
        m_name = name;
        m_color = color;
        m_dotted = dotted;
        updateGeometry();
        update();
    }

    QSize sizeHint() const override
    {
        if (m_name.isEmpty())
            return {0, height()};
        return {kSwatch + kGap + fontMetrics().horizontalAdvance(m_name), height()};
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        if (m_name.isEmpty())
            return;
        QPainter p(this);
        const double w = kSwatch + kGap + fontMetrics().horizontalAdvance(m_name);
        const double x0 = width() - w;  // right aligned, over the value
        QPen pen(m_color, 2.0);
        if (m_dotted) {
            pen.setCapStyle(Qt::RoundCap);
            pen.setDashPattern({0.5, 2});
        }
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(pen);
        const double y = height() / 2.0;
        p.drawLine(QPointF(x0 + 1, y), QPointF(x0 + kSwatch - 1, y));
        p.setPen(Theme::fromPalette(palette()).muted);
        p.drawText(QRectF(x0 + kSwatch + kGap, 0, w - kSwatch - kGap, height()),
                   Qt::AlignVCenter | Qt::AlignLeft, m_name);
    }

private:
    static constexpr int kSwatch = 14;
    static constexpr int kGap = 5;
    QString m_name;
    QColor m_color;
    bool m_dotted = false;
};

// A value with its unit, under a key.
class ValueBlock : public QWidget
{
public:
    ValueBlock(const QColor &color, QWidget *parent)
        : QWidget(parent)
    {
        key = new Key(this);

        value = new QLabel(this);
        QFont big = font();
        big.setPointSizeF(big.pointSizeF() * 1.5);
        big.setBold(true);
        big.setStyleHint(QFont::Monospace);
        big.setFamilies({QStringLiteral("Noto Sans Mono"), QStringLiteral("monospace")});
        value->setFont(big);
        setValueColor(color);
        // A fixed width keeps a new value from changing the layout, which
        // would repaint the whole card.
        value->setMinimumWidth(QFontMetrics(big).horizontalAdvance(QStringLiteral("00000")));
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

        unit = new QLabel(this);

        row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(8);
        row->addStretch();
        row->addWidget(value, 0, Qt::AlignBaseline);
        row->addWidget(unit, 0, Qt::AlignBaseline);

        // A small line under the value: a limit ("370 W cap"), a total
        // ("of 12 GiB"); room for it always, so the cards line up.
        note = new QLabel(this);
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * 0.8);
        note->setFont(small);
        note->setTextFormat(Qt::RichText);
        note->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        note->setFixedHeight(QFontMetrics(small).height());

        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        column->addWidget(key);
        column->addStretch();
        column->addLayout(row);
        column->addWidget(note);
    }

    // Called with true when the mouse or the keyboard focus enters the
    // block, false when it leaves.
    std::function<void(bool)> onHover;

    void setValueColor(const QColor &color)
    {
        value->setForegroundRole(QPalette::WindowText);
        QPalette p = value->palette();
        p.setColor(QPalette::WindowText, color);
        value->setPalette(p);
    }

    void setValue(const QString &v, const QString &u)
    {
        if (value->text() != v)
            value->setText(v);
        if (unit->text() != u)
            unit->setText(u);
    }

    // Tooltip: the description of the series and its average.
    void setDescription(const QString &text)
    {
        description = text;
        updateToolTip();
    }

    void setAverage(const QString &text)
    {
        if (average == text)
            return;
        average = text;
        updateToolTip();
    }

    Key *key;
    QLabel *value;
    QLabel *unit;
    QLabel *note;
    QHBoxLayout *row;

protected:
    void enterEvent(QEnterEvent *) override { hover(true, m_focus); }
    void leaveEvent(QEvent *) override { hover(false, m_focus); }
    void focusInEvent(QFocusEvent *) override { hover(m_mouse, true); }
    void focusOutEvent(QFocusEvent *) override { hover(m_mouse, false); }

private:
    void hover(bool mouse, bool focus)
    {
        const bool before = m_mouse || m_focus;
        m_mouse = mouse;
        m_focus = focus;
        if ((m_mouse || m_focus) != before && onHover)
            onHover(m_mouse || m_focus);
    }

    void updateToolTip()
    {
        QString tip = description;
        if (!average.isEmpty())
            tip += (tip.isEmpty() ? QString() : QStringLiteral("\n")) + average;
        setToolTip(tip);
    }

    QString description;
    QString average;
    bool m_mouse = false;
    bool m_focus = false;
};

} // namespace sensorcard

using sensorcard::ValueBlock;

namespace {
constexpr double kRadius = 10;  // corner radius of a card, logical px
} // namespace

SensorCard::SensorCard(const QString &title, const QString &source, Category category,
                       QWidget *parent)
    : QFrame(parent)
    , m_title(title)
    , m_sourceText(source)
    , m_category(category)
{
    // Background and outline are painted in paintEvent(), the outline
    // snapped to device pixels.
    setFrameShape(QFrame::NoFrame);
    setBackgroundRole(QPalette::Base);
    setAttribute(Qt::WA_OpaquePaintEvent);

    const QColor color = Theme::fromPalette(palette()).color(category);
    auto *dot = m_dot = new QLabel(this);
    dot->setFixedSize(10, 10);

    auto *titleLabel = new QLabel(title, this);
    QFont titleFont = titleLabel->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.25);
    titleFont.setWeight(QFont::DemiBold);
    titleLabel->setFont(titleFont);

    m_source = new QLabel(source, this);
    QFont small = m_source->font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    m_source->setFont(small);

    m_first = new ValueBlock(color, this);

    m_first->row->insertSpacing(1, 12);

    m_second = new ValueBlock(color, this);
    m_second->hide();
    m_third = new ValueBlock(color, this);
    m_third->hide();

    // The title cell spans the key and the value line: the title with its
    // dot, the source small under it, centred against the values.
    auto *titleCell = m_titleCell = new QGridLayout;
    titleCell->setHorizontalSpacing(8);
    titleCell->setVerticalSpacing(0);
    titleCell->addWidget(dot, 0, 0, Qt::AlignVCenter);
    titleCell->addWidget(titleLabel, 0, 1);
    titleCell->addWidget(m_source, 1, 1);
    titleCell->setColumnStretch(1, 1);
    auto *titleColumn = new QVBoxLayout;
    titleColumn->setSpacing(0);
    titleColumn->addStretch();
    titleColumn->addLayout(titleCell);
    titleColumn->addStretch();

    // The values form one right-aligned group with a fixed gap; spare
    // width goes to the title side.
    m_first->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    m_second->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    m_third->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto *header = m_header = new QHBoxLayout;
    header->setSpacing(16);
    header->addLayout(titleColumn, 1);
    header->addWidget(m_third, 0, Qt::AlignBottom);
    header->addWidget(m_second, 0, Qt::AlignBottom);
    header->addWidget(m_first, 0, Qt::AlignBottom);

    m_chart = new ChartWidget(this);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 10);
    layout->setSpacing(8);
    layout->addLayout(header);
    m_extraLabel = new QLabel(this);
    m_extraLabel->setTextFormat(Qt::RichText);
    m_extraLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_extraLabel->setWordWrap(true);
    m_extraLabel->hide();
    layout->addWidget(m_extraLabel);
    layout->addWidget(m_chart, 1);

    setValue(QStringLiteral("–"), QString());
    applyColors();
}

QColor SensorCard::color() const
{
    return Theme::fromPalette(palette()).color(m_category);
}

void SensorCard::applyColors()
{
    if (!m_second)
        return;     // a palette change while the constructor runs
    const Theme theme = Theme::fromPalette(palette());
    m_dot->setStyleSheet(QStringLiteral("background: %1; border-radius: 3px;")
                             .arg(theme.color(m_category).name()));
    m_first->setValueColor(theme.color(m_category));
    if (m_two) {
        m_first->key->set(m_keys[0], theme.color(m_category), false);
        m_second->key->set(m_keys[1], theme.color(m_secondColor), true);
        m_second->setValueColor(theme.color(m_secondColor));
    }
    if (!m_thirdKey.isEmpty()) {
        m_third->key->set(m_thirdKey, theme.color(m_thirdColor), true);
        m_third->setValueColor(theme.color(m_thirdColor));
    }
    const QColor muted = theme.muted;
    for (QLabel *label : {m_source, m_first->unit, m_second->unit, m_third->unit, m_first->note,
                          m_second->note, m_third->note}) {
        // On the Base background of the card a label draws with Text.
        label->setForegroundRole(QPalette::WindowText);
        QPalette p = label->palette();
        if (p.color(QPalette::WindowText) != muted) {
            p.setColor(QPalette::WindowText, muted);
            label->setPalette(p);
        }
    }
}

void SensorCard::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    paintCard(p, this);
}

void paintCard(QPainter &p, const QWidget *widget)
{
    const QRect rect = widget->rect();
    const QPalette palette = widget->palette();
    // Outside the rounded corners: the window background.
    const QWidget *behind = widget->parentWidget() ? widget->parentWidget() : widget;
    const QColor tint = tintOf(widget);
    p.fillRect(rect, tinted(behind->palette().color(behind->backgroundRole()), tint));

    // At a fractional scale the card covers a fractional rectangle of
    // device pixels, and Qt's own frames come out 0 or 2 pixels wide on
    // some edges. Draw the card on the device pixels that lie wholly
    // inside it, with the 1 pixel outline centred on the outermost ones,
    // so the straight edges are exactly one pixel.
    const QTransform device = p.deviceTransform();
    const QRectF r = device.mapRect(QRectF(rect));
    const double x0 = std::ceil(r.left() - 1e-6), y0 = std::ceil(r.top() - 1e-6);
    const double x1 = std::floor(r.right() + 1e-6), y1 = std::floor(r.bottom() + 1e-6);
    const QRectF card(x0, y0, x1 - x0, y1 - y0);
    const double radius = std::round(kRadius * device.m11());
    const QTransform world = p.worldTransform();
    p.setWorldTransform(device.inverted());
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(palette.color(QPalette::Base));
    p.drawRoundedRect(card, radius, radius);
    {
        // The frosted ornament where it lies under the card, inside the
        // frame drawn next.
        p.save();
        QPainterPath inside;
        inside.addRoundedRect(card, radius, radius);
        p.setClipPath(inside);
        p.setWorldTransform(world);
        paintGlass(p, widget, QRectF(rect));
        p.restore();
    }
    // The frame takes the tint more strongly than the background.
    p.setPen(QPen(tinted(Theme::fromPalette(palette).frame, tint, 3.0), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(card.adjusted(0.5, 0.5, -0.5, -0.5), radius - 0.5, radius - 0.5);
}

void SensorCard::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange)
        applyColors();
    QFrame::changeEvent(event);
}

QStringList SensorCard::seriesNames() const
{
    if (!m_two)
        return {m_title};
    return {m_keys[0], m_keys[1]};
}

void SensorCard::reserveValueWidth(const QString &widest)
{
    m_widest = widest;
    for (auto *m : m_mirrors)
        m->reserveValueWidth(widest);
    for (ValueBlock *block : {m_first, m_second, m_third})
        block->value->setMinimumWidth(block->value->fontMetrics().horizontalAdvance(widest));
}

void SensorCard::addMirror(SensorCard *mirror)
{
    m_mirrors.push_back(mirror);
    if (!m_widest.isEmpty())
        mirror->reserveValueWidth(m_widest);
    m_chart->addMirror(mirror->chart());
    if (m_two)
        mirror->setSeriesKeys(m_keys[0], m_keyTips[0], m_keys[1], m_secondColor, m_keyTips[1]);
    mirror->setValue(m_values[0], m_units[0]);
    for (int i = 0; i < 3; ++i)
        mirror->setValueNote(i, m_notes[i]);
    mirror->setAverage(m_averages[0]);
    if (m_two) {
        mirror->setSecondValue(m_values[1], m_units[1]);
        mirror->setSecondAverage(m_averages[1]);
    }
    if (!m_thirdKey.isEmpty()) {
        mirror->setThirdKey(m_thirdKey, m_thirdColor, m_thirdTip);
        mirror->setThirdValue(m_thirdValue, m_thirdUnit);
    }
    mirror->setExtraValues(m_extras);
}

void SensorCard::setExtraValues(const std::vector<Extra> &extras)
{
    for (auto *m : m_mirrors)
        m->setExtraValues(extras);
    if (extras == m_extras)
        return;
    m_extras = extras;
    const Theme theme = Theme::fromPalette(palette());
    QStringList parts;
    for (const Extra &e : m_extras)
        parts << QStringLiteral("<span style=\"color:%1\">&#9679;</span>&nbsp;%2&nbsp;<b>%3</b>&nbsp;%4")
                     .arg(theme.color(e.color).name(), e.key.toHtmlEscaped(), e.value.toHtmlEscaped(),
                          e.unit.toHtmlEscaped());
    m_extraLabel->setText(parts.join(QStringLiteral("&nbsp;&nbsp;&nbsp;")));
    m_extraLabel->setVisible(!m_extras.empty());
}

int SensorCard::valueCount() const
{
    return 1 + (m_two ? 1 : 0) + (m_thirdKey.isEmpty() ? 0 : 1) + int(m_extras.size());
}

void SensorCard::setValue(const QString &value, const QString &unit)
{
    m_values[0] = value;
    m_units[0] = unit;
    for (auto *m : m_mirrors)
        m->setValue(value, unit);
    m_first->setValue(value, unit);
}

void SensorCard::addTitleWidget(QWidget *widget)
{
    // Right after the title; the source line spans below it.
    m_titleCell->removeWidget(m_source);
    m_titleCell->addWidget(m_source, 1, 1, 1, 3);
    m_titleCell->addWidget(widget, 0, 2, Qt::AlignLeft | Qt::AlignVCenter);
    m_titleCell->setColumnStretch(1, 0);
    m_titleCell->setColumnStretch(3, 1);
}

void SensorCard::addHeaderWidget(QWidget *widget)
{
    m_header->addWidget(widget, 0, Qt::AlignVCenter);
}

void SensorCard::setSource(const QString &source)
{
    if (m_sourceText == source)
        return;
    m_sourceText = source;
    m_source->setText(source);
    for (auto *m : m_mirrors)
        m->setSource(source);
}

void SensorCard::setAverage(const QString &text)
{
    m_averages[0] = text;
    for (auto *m : m_mirrors)
        m->setAverage(text);
    // In the tooltip only: the dashed line shows it in the chart, the
    // detail pages' tables have the numbers.
    m_first->setAverage(text);
}

void SensorCard::setValueNote(int value, const QString &text)
{
    m_notes[std::clamp(value, 0, 2)] = text;
    for (auto *m : m_mirrors)
        m->setValueNote(value, text);
    ValueBlock *block = value == 0 ? m_first : value == 1 ? m_second : m_third;
    if (block->note->text() != text)
        block->note->setText(text);
}

void SensorCard::setSeriesKeys(const QString &first, const QString &firstToolTip,
                               const QString &second, Category secondColor,
                               const QString &secondToolTip)
{
    m_two = true;
    m_keys[0] = first;
    m_keys[1] = second;
    m_keyTips[0] = firstToolTip;
    m_keyTips[1] = secondToolTip;
    m_secondColor = secondColor;
    for (auto *m : m_mirrors)
        m->setSeriesKeys(first, firstToolTip, second, secondColor, secondToolTip);
    const Theme theme = Theme::fromPalette(palette());
    m_first->key->set(first, theme.color(m_category), false);
    m_first->setDescription(firstToolTip);
    m_second->key->set(second, theme.color(secondColor), true);
    m_second->setValueColor(theme.color(secondColor));
    m_second->setDescription(secondToolTip);
    m_second->setValue(QStringLiteral("–"), QString());
    // As high as the first block: keys on one line, values on the bottom.
    m_second->setFixedHeight(m_first->sizeHint().height());
    m_second->show();
    // Pointing at a value (or tabbing to it) brings its series forward.
    int index = 0;
    for (ValueBlock *block : {m_first, m_second}) {
        block->setFocusPolicy(Qt::TabFocus);
        block->onHover = [this, index](bool on) { m_chart->setHighlight(on ? index : -1); };
        ++index;
    }
}

void SensorCard::setSecondValue(const QString &value, const QString &unit)
{
    m_values[1] = value;
    m_units[1] = unit;
    for (auto *m : m_mirrors)
        m->setSecondValue(value, unit);
    m_second->setValue(value, unit);
}

void SensorCard::setThirdKey(const QString &key, Category color, const QString &toolTip)
{
    m_thirdKey = key;
    m_thirdColor = color;
    m_thirdTip = toolTip;
    for (auto *m : m_mirrors)
        m->setThirdKey(key, color, toolTip);
    const Theme theme = Theme::fromPalette(palette());
    m_third->key->set(key, theme.color(color), true);
    m_third->setValueColor(theme.color(color));
    m_third->setDescription(toolTip);
    m_third->setValue(QStringLiteral("–"), QString());
    m_third->setFixedHeight(m_first->sizeHint().height());
    m_third->setFocusPolicy(Qt::TabFocus);
    m_third->onHover = [this](bool on) { m_chart->setHighlight(on ? 2 : -1); };
    m_third->show();
}

void SensorCard::setThirdValue(const QString &value, const QString &unit)
{
    m_thirdValue = value;
    m_thirdUnit = unit;
    for (auto *m : m_mirrors)
        m->setThirdValue(value, unit);
    m_third->setValue(value, unit);
}

void SensorCard::setSecondAverage(const QString &text)
{
    m_averages[1] = text;
    for (auto *m : m_mirrors)
        m->setSecondAverage(text);
    m_second->setAverage(text);
}
