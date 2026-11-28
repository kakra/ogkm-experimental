// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QWidget>

#include <functional>

class QListWidget;

// The page list on the left: a small rounded square in the category colour
// and the name of each page, the current one on a rounded fill. On a
// background one step off the window colour with a 1 px divider on the
// right. Collapsed it shows the squares only.
class Sidebar : public QWidget
{
public:
    explicit Sidebar(QWidget *parent = nullptr);

    // category: a Category for the colour square, -1 for a muted one.
    int addEntry(const QString &name, int category = -1);
    void setCurrent(int index);
    int current() const;
    QString entryName(int index) const;
    void setCollapsed(bool collapsed);
    // Rounds the top left corner of the background (logical px), for a
    // window without server-side decorations.
    void setTopLeftRadius(double radius);
    bool isCollapsed() const { return m_collapsed; }
    // Called with the index when the user picks an entry.
    std::function<void(int)> onSelect;

    // Width when collapsed, for the window's minimum width.
    static int collapsedWidth();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QListWidget *m_list;
    bool m_collapsed = false;
    double m_radius = 0;
};
