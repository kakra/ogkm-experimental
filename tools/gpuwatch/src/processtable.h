// SPDX-License-Identifier: MIT
#pragma once

#include <QStringList>
#include <QWidget>

#include <vector>

class QGridLayout;
class QLabel;

// A small table of processes beside a detail page's statistics, in their
// style: small muted column heads, tabular figures. The first column is
// left-aligned (the name), the others right-aligned. Rows are set as a
// whole and labels are reused, so updating it every second is cheap.
class ProcessTable : public QWidget
{
public:
    // tip: the first head's tooltip, which says what the table lists.
    ProcessTable(const QStringList &heads, const QString &tip, QWidget *parent = nullptr);

    void setColumnVisible(int column, bool visible);
    // Each row one text per column; none shows emptyText.
    void setRows(const std::vector<QStringList> &rows);
    void setEmptyText(const QString &text);

protected:
    void changeEvent(QEvent *event) override;

private:
    void applyMuted();
    void place();

    QGridLayout *m_grid;
    std::vector<QLabel *> m_heads;
    std::vector<std::vector<QLabel *>> m_rows;
    std::vector<bool> m_visible;
    QLabel *m_empty;
    size_t m_shown = 0;
};
