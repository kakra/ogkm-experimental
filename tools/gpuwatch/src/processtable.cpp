// SPDX-License-Identifier: MIT
#include "processtable.h"

#include "theme.h"

#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>

#include <algorithm>

namespace {

// Room for a row's tint left and right of its text, and above and below.
constexpr int kTintPad = 6;
constexpr int kTintRise = 2;

} // namespace

ProcessTable::ProcessTable(const QStringList &heads, const QString &tip, QWidget *parent)
    : QWidget(parent)
    , m_visible(size_t(heads.size()), true)
    , m_alignment(size_t(heads.size()), Qt::AlignRight)
{
    if (!m_alignment.empty())
        m_alignment.front() = Qt::AlignLeft;
    // As the tables of DetailView.
    m_grid = new QGridLayout(this);
    m_grid->setContentsMargins(0, 4, 0, 4);
    m_grid->setHorizontalSpacing(18);
    m_grid->setVerticalSpacing(6);
    QFont head = font();
    head.setPointSizeF(head.pointSizeF() * 0.85);
    for (int c = 0; c < heads.size(); ++c) {
        auto *l = new QLabel(heads[c], this);
        l->setFont(head);
        l->setAlignment(alignment(size_t(c)));
        m_grid->addWidget(l, 0, c);
        m_heads.push_back(l);
    }
    if (!m_heads.empty())
        m_heads.front()->setToolTip(tip);
    m_empty = new QLabel(this);
    m_empty->setToolTip(tip);
    m_grid->addWidget(m_empty, 1, 0, 1, int(heads.size()));
    m_grid->setColumnStretch(int(heads.size()), 1);
    applyMuted();
}

void ProcessTable::setColumnVisible(int column, bool visible)
{
    if (column < 0 || size_t(column) >= m_visible.size() || m_visible[size_t(column)] == visible)
        return;
    m_visible[size_t(column)] = visible;
    m_heads[size_t(column)]->setVisible(visible);
    for (size_t r = 0; r < m_shown; ++r)
        m_rows[r][size_t(column)]->setVisible(visible);
    place();
}

void ProcessTable::place()
{
    // The shown columns side by side: a hidden column would still take
    // the grid's spacing.
    int position = 0;
    for (size_t c = 0; c < m_heads.size(); ++c) {
        std::vector<QLabel *> column{m_heads[c]};
        for (const auto &row : m_rows)
            column.push_back(row[c]);
        for (QLabel *l : column)
            m_grid->removeWidget(l);
        if (!m_visible[c])
            continue;
        m_grid->addWidget(m_heads[c], 0, position);
        for (size_t r = 0; r < m_rows.size(); ++r)
            m_grid->addWidget(m_rows[r][c], int(r) + 2, position);
        ++position;
    }
    for (int c = 0; c <= int(m_heads.size()); ++c)
        m_grid->setColumnStretch(c, c == position ? 1 : 0);
}

void ProcessTable::setRows(const std::vector<QStringList> &rows)
{
    QFont figures = font();
    figures.setFeature(QFont::Tag("tnum"), 1);
    while (m_rows.size() < rows.size()) {
        const int r = int(m_rows.size()) + 2;   // under the heads and the empty text
        std::vector<QLabel *> cells;
        for (size_t c = 0; c < m_heads.size(); ++c) {
            auto *l = new QLabel(this);
            if (c > 0)
                l->setFont(figures);
            l->setAlignment(alignment(c));
            l->hide();
            m_grid->addWidget(l, r, int(c));
            cells.push_back(l);
        }
        m_rows.push_back(std::move(cells));
        applyColor(m_rows.size() - 1);
        place();
    }
    for (size_t r = 0; r < m_rows.size(); ++r) {
        const bool shown = r < rows.size();
        for (size_t c = 0; c < m_heads.size(); ++c) {
            QLabel *l = m_rows[r][c];
            if (shown && l->text() != rows[r].value(int(c)))
                l->setText(rows[r].value(int(c)));
            l->setVisible(shown && m_visible[c]);
        }
    }
    m_shown = rows.size();
    m_empty->setVisible(rows.empty());
    if (!m_tints.empty())
        update();   // the tints follow the rows
}

void ProcessTable::setEmptyText(const QString &text)
{
    if (m_empty->text() != text)
        m_empty->setText(text);
}

Qt::Alignment ProcessTable::alignment(size_t column) const
{
    return m_alignment[column] | Qt::AlignVCenter;
}

void ProcessTable::setColumnAlignment(int column, Qt::Alignment alignment)
{
    if (column < 0 || size_t(column) >= m_alignment.size())
        return;
    m_alignment[size_t(column)] = alignment & Qt::AlignHorizontal_Mask;
    m_heads[size_t(column)]->setAlignment(this->alignment(size_t(column)));
    for (const auto &row : m_rows)
        row[size_t(column)]->setAlignment(this->alignment(size_t(column)));
}

void ProcessTable::setRowColor(size_t row, const QColor &color)
{
    if (m_colors.size() <= row)
        m_colors.resize(row + 1);
    if (m_colors[row] == color)
        return;
    m_colors[row] = color;
    applyColor(row);
}

void ProcessTable::applyColor(size_t row)
{
    if (row >= m_rows.size())
        return;
    const QColor color = row < m_colors.size() ? m_colors[row] : QColor();
    for (QLabel *l : m_rows[row]) {
        if (!color.isValid()) {
            // The table's palette again, and its changes with it.
            if (l->testAttribute(Qt::WA_SetPalette))
                l->setPalette(QPalette());
            continue;
        }
        QPalette p = l->palette();
        if (p.color(QPalette::WindowText) != color) {
            p.setColor(QPalette::WindowText, color);
            l->setPalette(p);
        }
    }
}

void ProcessTable::reserveRowTints()
{
    m_grid->setContentsMargins(kTintPad, 4, kTintPad, 4);
}

void ProcessTable::setRowTint(size_t row, const QColor &color)
{
    if (m_tints.size() <= row)
        m_tints.resize(row + 1);
    if (m_tints[row] == color)
        return;
    m_tints[row] = color;
    update();
}

void ProcessTable::paintEvent(QPaintEvent *event)
{
    QWidget::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    for (size_t r = 0; r < std::min({m_tints.size(), m_rows.size(), m_shown}); ++r) {
        if (!m_tints[r].isValid())
            continue;
        // From the first shown column to the last, the cells' height.
        QRect band;
        for (size_t c = 0; c < m_rows[r].size(); ++c) {
            if (m_visible[c])
                band = band.united(m_rows[r][c]->geometry());
        }
        if (band.isEmpty())
            continue;
        p.setBrush(m_tints[r]);
        p.drawRoundedRect(QRectF(band.adjusted(-kTintPad, -kTintRise, kTintPad, kTintRise)), 4, 4);
    }
}

void ProcessTable::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        applyMuted();
}

void ProcessTable::applyMuted()
{
    const QColor muted = Theme::fromPalette(palette()).muted;
    for (QLabel *l : m_heads) {
        QPalette p = l->palette();
        if (p.color(QPalette::WindowText) != muted) {
            p.setColor(QPalette::WindowText, muted);
            l->setPalette(p);
        }
    }
}
