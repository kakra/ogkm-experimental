// SPDX-License-Identifier: MIT
#include "processtable.h"

#include "theme.h"

#include <QEvent>
#include <QGridLayout>
#include <QLabel>

ProcessTable::ProcessTable(const QStringList &heads, const QString &tip, QWidget *parent)
    : QWidget(parent)
    , m_visible(size_t(heads.size()), true)
{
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
        l->setAlignment(c == 0 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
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
            l->setAlignment(c == 0 ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignRight | Qt::AlignVCenter);
            l->hide();
            m_grid->addWidget(l, r, int(c));
            cells.push_back(l);
        }
        m_rows.push_back(std::move(cells));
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
}

void ProcessTable::setEmptyText(const QString &text)
{
    if (m_empty->text() != text)
        m_empty->setText(text);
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
