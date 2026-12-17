// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>
#include <QIcon>
#include <QWidget>

#include <functional>
#include <map>
#include <vector>

#include "activity.h"
#include "statusfit.h"
#include "theme.h"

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
    // A mark after an entry's name, muted and raised ("*" for an
    // experimental page), with a tooltip that explains it; the entry's
    // name stays as it was (entryName()).
    void setMark(int index, const QString &mark, const QString &toolTip);
    // The next entry begins a group: a little room above it, with a short
    // line. Indices are those of the entries alone.
    void startGroup();
    // An entry pinned to the bottom (Settings); its index follows those
    // of addEntry, so add it last.
    int addBottomEntry(const QString &name, int category = -1);
    // The same with an icon in place of the colour square, drawn in the
    // text colour (Settings).
    int addBottomEntry(const QString &name, const QIcon &icon);
    // The height of the bottom entries' rows, e.g. that of a status bar
    // beside them, so both share one bottom line.
    void setBottomRowHeight(int height);
    int bottomRowHeight() const { return m_bottomRowHeight; }
    // The least height of the bottom row: an entry's box with the same
    // room around it as the sides have.
    static constexpr int kMinBottomRowHeight = 56;

    // Small status LEDs indented under an entry, in two columns from five
    // on: a dot in the colour while on, half way while it glows on, muted
    // when off, and the short name. Hidden while collapsed.
    struct Status
    {
        QString shortText;
        Category color = Category::GpuClock;
        Activity::Level level = Activity::Level::Off;
        bool shown = true;      // hidden ones take no room
        int priority = 0;       // statusfit::kRoutine or kCritical
        int64_t lastActiveNs = -1;  // -1: never active
        bool fitHidden = false; // given way for room, see fit()
        // What setStatusShown asked for; shown takes it with the next
        // layout, as its row only then gets the room for it.
        bool shownNext = true;
        bool visible() const { return shown && !fitHidden; }
    };
    void setStatus(int entry, std::vector<Status> items);
    void setStatusLevel(int entry, int item, Activity::Level level, int64_t lastActiveNs = -1);
    // Shows or hides a LED with the next layout (see fit()).
    void setStatusShown(int entry, int item, bool shown);
    // Tooltip of a status LED.
    std::function<QString(int entry, int item)> statusToolTip;
    const std::vector<Status> *status(int entry) const;
    // Where the sidebar is too short for all LEDs, unlit ones give way in
    // the order of statusfit::hideOrder, and come back once there is room
    // or they light; only then does it scroll. Changes of the layout wait
    // while the mouse is over the sidebar and come at most every 3 s
    // (statusfit::LayoutGate); the LEDs' colours change live.
    void fit();
    // Lit LEDs out of sight (given way or scrolled away): the chip above
    // the bottom entries, "+N active".
    void updateOverflow();
    void setCurrent(int index);
    int current() const;
    QString entryName(int index) const;
    void setCollapsed(bool collapsed);
    bool isCollapsed() const { return m_collapsed; }
    // The thin divider on its top row; off where the window draws its own
    // line under the header.
    void setTopDivider(bool on);
    // Called with the index when the user picks an entry.
    std::function<void(int)> onSelect;

    // Width when collapsed, for the window's minimum width.
    static int collapsedWidth();
    // The x of the colour squares' left edge while expanded.
    static double squareLeft();

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QListWidget *m_list;
    QListWidget *m_bottom;
    std::map<int, std::vector<Status>> m_status;
    statusfit::LayoutGate m_gate;
    bool m_hovered = false;
    int m_bottomRowHeight = 0;
    class OverflowChip *m_overflow = nullptr;
    int m_overflowEntry = -1;       // the first lit LED out of sight
    bool m_collapsed = false;
    bool m_topDivider = true;
    bool m_groupNext = false;
};
