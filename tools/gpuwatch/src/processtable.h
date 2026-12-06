// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QStringList>
#include <QWidget>

#include <vector>

class QGridLayout;
class QLabel;

// A small table of processes or threads, e.g. beside a detail page's
// statistics, in their style: small muted column heads, tabular figures. The first column is
// left-aligned (the name), the others right-aligned unless set otherwise.
// Rows are set as a whole and labels are reused, so updating it every
// second is cheap.
class ProcessTable : public QWidget
{
public:
    // tip: the first head's tooltip, which says what the table lists.
    ProcessTable(const QStringList &heads, const QString &tip, QWidget *parent = nullptr);

    void setColumnVisible(int column, bool visible);
    // Each row one text per column; none shows emptyText.
    void setRows(const std::vector<QStringList> &rows);
    void setEmptyText(const QString &text);
    // The horizontal alignment of a column's head and cells.
    void setColumnAlignment(int column, Qt::Alignment alignment);
    // The text colour of a row; an invalid colour gives it the table's.
    void setRowColor(size_t row, const QColor &color);
    // Room at both sides for the tints of rows, so a tint that comes and
    // goes leaves the layout alone. Call it before rows are tinted.
    void reserveRowTints();
    // A rounded band behind a row, over all its shown columns; an invalid
    // colour removes it.
    void setRowTint(size_t row, const QColor &color);

protected:
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void applyMuted();
    void applyColor(size_t row);
    void place();
    Qt::Alignment alignment(size_t column) const;

    QGridLayout *m_grid;
    std::vector<QLabel *> m_heads;
    std::vector<std::vector<QLabel *>> m_rows;
    std::vector<bool> m_visible;
    std::vector<Qt::Alignment> m_alignment;     // per column, horizontal
    std::vector<QColor> m_colors;               // per row, text
    std::vector<QColor> m_tints;                // per row
    QLabel *m_empty;
    size_t m_shown = 0;
};
