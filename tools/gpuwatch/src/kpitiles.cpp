// SPDX-License-Identifier: MIT
#include "kpitiles.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <ctime>

#include "sensorcard.h"
#include "theme.h"

namespace {

int64_t monotonicNow()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

// Red over the other colours.
int severity(Category color)
{
    return color == Category::Pressure ? 1 : 0;
}

} // namespace

KpiTile::KpiTile(const QString &label, const QString &toolTip, QWidget *parent)
    : QWidget(parent)
    , m_toolTip(toolTip)
{
    setToolTip(toolTip);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 10, 14, 10);
    layout->setSpacing(2);

    m_label = new QLabel(label, this);
    m_value = new QLabel(QStringLiteral("–"), this);
    QFont big = font();
    big.setPointSizeF(big.pointSizeF() * 1.5);
    big.setBold(true);
    big.setStyleHint(QFont::Monospace);
    big.setFamilies({QStringLiteral("Noto Sans Mono"), QStringLiteral("monospace")});
    m_value->setFont(big);
    m_unit = new QLabel(this);
    m_detail = new QLabel(this);
    QFont small = m_detail->font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    m_detail->setFont(small);
    m_label->setFont(small);

    auto *valueRow = new QHBoxLayout;
    valueRow->setSpacing(4);
    valueRow->addWidget(m_value, 0, Qt::AlignBaseline);
    valueRow->addWidget(m_unit, 0, Qt::AlignBaseline);
    valueRow->addStretch(1);
    layout->addWidget(m_label);
    layout->addLayout(valueRow);
    layout->addWidget(m_detail);
    for (QLabel *l : {m_label, m_value, m_unit, m_detail}) {
        // On the card's Base background a label would draw with Text.
        l->setForegroundRole(QPalette::WindowText);
        l->setTextFormat(Qt::PlainText);
    }
    // One width for all: room for "00000 cores" and a detail line such
    // as a thread name or "needs 1000 frames".
    const int value = QFontMetrics(big).horizontalAdvance(QStringLiteral("00000"))
                      + QFontMetrics(font()).horizontalAdvance(QStringLiteral(" cores"));
    const int detail = QFontMetrics(small).horizontalAdvance(QStringLiteral("needs 1000 frames"));
    setFixedWidth(std::max(value, detail) + 36);
    m_fade = new QTimer(this);
    m_fade->setInterval(33);
    connect(m_fade, &QTimer::timeout, this, &KpiTile::animate);
    applyColors();
}

void KpiTile::setValue(const QString &value, const QString &unit, const QString &detail)
{
    if (m_value->text() != value)
        m_value->setText(value);
    if (m_unit->text() != unit)
        m_unit->setText(unit);
    const QString elided = m_detail->fontMetrics().elidedText(detail, Qt::ElideRight, width() - 28);
    if (m_detail->text() != elided)
        m_detail->setText(elided);
    m_detail->setToolTip(elided != detail ? detail : QString());
}

void KpiTile::setWarning(int64_t now_ns, bool on)
{
    setWarning(now_ns, on, m_warnColor);
}

void KpiTile::setWarning(int64_t now_ns, bool on, Category color)
{
    // The other colours end where this one holds.
    auto it = std::find_if(m_warnings.begin(), m_warnings.end(), [color](const Warning &w) { return w.color == color; });
    if (it == m_warnings.end() && on) {
        const auto at = std::find_if(m_warnings.begin(), m_warnings.end(),
                                     [color](const Warning &w) { return severity(w.color) > severity(color); });
        it = m_warnings.insert(at, Warning{color, Glow()});
    }
    const Warning *held = on ? &*it : nullptr;
    for (Warning &w : m_warnings)
        w.glow.update(now_ns, &w == held);
    animate();
}

void KpiTile::setDetails(const QString &text)
{
    // Rich text details (a table) take the fixed text along as rich text.
    const bool rich = text.startsWith(QLatin1Char('<'));
    const QString fixed = rich ? QStringLiteral("<p>%1</p>").arg(m_toolTip.toHtmlEscaped().replace(
                                     QLatin1Char('\n'), QStringLiteral("<br>")))
                               : m_toolTip;
    const QString tip = text.isEmpty() ? m_toolTip : fixed + (rich ? QString() : QStringLiteral("\n\n")) + text;
    if (toolTip() != tip)
        setToolTip(tip);
}

void KpiTile::setWarnColor(Category color)
{
    m_warnColor = color;
}

void KpiTile::animate()
{
    applyColors();
    const int64_t now = monotonicNow();
    const bool fading = std::any_of(m_warnings.begin(), m_warnings.end(),
                                    [now](const Warning &w) { return w.glow.fading(now); });
    if (fading && !m_fade->isActive())
        m_fade->start();
    else if (!fading)
        m_fade->stop();
}

void KpiTile::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    paintCard(p, this);
}

void KpiTile::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        applyColors();
}

void KpiTile::applyColors()
{
    if (!m_detail)
        return;
    const Theme theme = Theme::fromPalette(palette());
    auto set = [](QLabel *label, const QColor &color) {
        QPalette p = label->palette();
        if (p.color(QPalette::WindowText) != color) {
            p.setColor(QPalette::WindowText, color);
            label->setPalette(p);
        }
    };
    set(m_label, theme.muted);
    set(m_unit, theme.muted);
    set(m_detail, theme.muted);
    // Each warning colour mixed in by its strength, the most severe last.
    const int64_t now = monotonicNow();
    QColor c = theme.text;
    for (const Warning &w : m_warnings) {
        const QColor b = theme.color(w.color);
        const float t = float(std::clamp(w.glow.level(now), 0.0, 1.0));
        c = QColor::fromRgbF(c.redF() + t * (b.redF() - c.redF()), c.greenF() + t * (b.greenF() - c.greenF()),
                             c.blueF() + t * (b.blueF() - c.blueF()));
    }
    set(m_value, c);
}

FlowLayout::FlowLayout(QWidget *parent, int spacing)
    : QLayout(parent)
    , m_spacing(spacing)
{
}

FlowLayout::~FlowLayout()
{
    for (QLayoutItem *item : m_items)
        delete item;
}

void FlowLayout::addItem(QLayoutItem *item)
{
    m_items.push_back(item);
}

int FlowLayout::count() const
{
    return int(m_items.size());
}

QLayoutItem *FlowLayout::itemAt(int index) const
{
    return index >= 0 && index < count() ? m_items[size_t(index)] : nullptr;
}

QLayoutItem *FlowLayout::takeAt(int index)
{
    if (index < 0 || index >= count())
        return nullptr;
    QLayoutItem *item = m_items[size_t(index)];
    m_items.erase(m_items.begin() + index);
    return item;
}

Qt::Orientations FlowLayout::expandingDirections() const
{
    return {};
}

bool FlowLayout::hasHeightForWidth() const
{
    return true;
}

int FlowLayout::heightForWidth(int width) const
{
    return arrange(QRect(0, 0, width, 0), false);
}

void FlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

QSize FlowLayout::sizeHint() const
{
    return minimumSize();
}

QSize FlowLayout::minimumSize() const
{
    QSize size;
    for (const QLayoutItem *item : m_items)
        size = size.expandedTo(item->minimumSize());
    const QMargins m = contentsMargins();
    return size + QSize(m.left() + m.right(), m.top() + m.bottom());
}

int FlowLayout::arrange(const QRect &rect, bool apply) const
{
    const QRect area = rect.marginsRemoved(contentsMargins());
    int x = area.x(), y = area.y(), rowHeight = 0;
    for (QLayoutItem *item : m_items) {
        if (item->isEmpty())
            continue;
        const QSize hint = item->sizeHint();
        if (x > area.x() && x + hint.width() > area.right() + 1) {
            x = area.x();
            y += rowHeight + m_spacing;
            rowHeight = 0;
        }
        if (apply)
            item->setGeometry(QRect(QPoint(x, y), hint));
        x += hint.width() + m_spacing;
        rowHeight = std::max(rowHeight, hint.height());
    }
    return y + rowHeight - rect.y() + contentsMargins().bottom();
}
