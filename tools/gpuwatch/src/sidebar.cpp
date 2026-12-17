// SPDX-License-Identifier: MIT
#include "sidebar.h"

#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTimer>
#include <QListWidget>
#include <QPainter>
#include <QToolTip>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "theme.h"

namespace {

constexpr int kWidth = 224;
constexpr int kCollapsed = 52;
constexpr int kSquare = 12;
constexpr int kRowHeight = 32;
constexpr int kInset = 8;          // of the selection box from the sidebar's edges
// A bottom entry (Settings): its box a full row high and further in, as
// far from the window's bottom as from the sides.
constexpr int kBottomInset = 12;
static_assert(Sidebar::kMinBottomRowHeight == kRowHeight + 2 * kBottomInset);
constexpr int kColorRole = Qt::UserRole + 1;
constexpr int kEntryRole = Qt::UserRole + 2;     // index for onSelect
constexpr int kIconRole = Qt::UserRole + 3;      // an icon instead of the square
constexpr int kGroupRole = Qt::UserRole + 4;     // the first entry of a group
constexpr int kMarkRole = Qt::UserRole + 5;      // a mark after the name ("*")
// Above the first entry of a group: room with a short line in it.
constexpr int kGroupGap = 9;

// A small gear, where the icon theme has none: teeth around a ring.
QIcon gearIcon()
{
    QPixmap pm(64, 64);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(32, 32);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::black);
    for (int i = 0; i < 8; ++i) {
        p.drawRoundedRect(QRectF(-6, -30, 12, 14), 2, 2);
        p.rotate(45);
    }
    QPainterPath ring;
    ring.addEllipse(QPointF(0, 0), 21, 21);
    ring.addEllipse(QPointF(0, 0), 9, 9);
    p.drawPath(ring);
    return QIcon(pm);
}
constexpr int kStatusLine = 17;
constexpr double kStatusDot = 6;

// With the sidebar collapsed: the up to three lit states an entry's
// icon shows as small LEDs, critical before routine, then the most
// recently active.
std::vector<size_t> iconLeds(const std::vector<Sidebar::Status> &status)
{
    std::vector<size_t> lit;
    for (size_t i = 0; i < status.size(); ++i) {
        if (status[i].shown && status[i].level != Activity::Level::Off)
            lit.push_back(i);
    }
    std::stable_sort(lit.begin(), lit.end(), [&](size_t a, size_t b) {
        if (status[a].priority != status[b].priority)
            return status[a].priority > status[b].priority;
        return status[a].lastActiveNs > status[b].lastActiveNs;
    });
    if (lit.size() > 3)
        lit.resize(3);
    return lit;
}

int statusLines(size_t n)
{
    return n == 0 ? 0 : n <= 4 ? int(n) : int((n + 1) / 2);
}

int groupGap(const QModelIndex &index)
{
    return index.data(kGroupRole).toBool() ? kGroupGap : 0;
}

// The part of an entry's row below its group's gap, inset to its box.
QRectF entryBox(const QRect &row, const QModelIndex &index)
{
    return QRectF(row).adjusted(8, 2 + groupGap(index), -8, -2);
}

QColor sidebarBackground(const QPalette &palette)
{
    const QColor window = palette.color(QPalette::Window);
    return Theme::fromPalette(palette).dark ? window.lighter(112) : window.darker(103);
}

class EntryDelegate : public QStyledItemDelegate
{
public:
    EntryDelegate(const bool *collapsed, const Sidebar *owner, QObject *parent)
        : QStyledItemDelegate(parent)
        , m_collapsed(collapsed)
        , m_owner(owner)
    {
    }

    const std::vector<Sidebar::Status> *statusOf(const QModelIndex &index) const
    {
        return *m_collapsed ? nullptr : m_owner->status(index.data(kEntryRole).toInt());
    }

    static size_t shownCount(const std::vector<Sidebar::Status> &status)
    {
        return size_t(std::count_if(status.begin(), status.end(), [](const Sidebar::Status &s) { return s.visible(); }));
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override
    {
        // The bottom entries (negative indices) as high as set for them.
        if (index.data(kEntryRole).toInt() < 0 && m_owner->bottomRowHeight() > 0)
            return {kCollapsed, m_owner->bottomRowHeight()};
        const auto *status = statusOf(index);
        const size_t n = status ? shownCount(*status) : 0;
        return {kCollapsed, groupGap(index) + kRowHeight + (n ? statusLines(n) * kStatusLine + 4 : 0)};
    }

    // Where status LED i of an entry is drawn, in the row rect r.
    static QRectF statusRect(const QRectF &r, size_t count, size_t i)
    {
        const double left = r.left() + 10 + kSquare + 10;
        const bool two = count > 4;
        const double column = two ? (r.right() - left) / 2 : r.right() - left;
        const size_t row = two ? i / 2 : i, col = two ? i % 2 : 0;
        return {left + double(col) * column, r.top() + kRowHeight - 4 + double(row) * kStatusLine, column,
                double(kStatusLine)};
    }

    bool helpEvent(QHelpEvent *event, QAbstractItemView *view, const QStyleOptionViewItem &option,
                   const QModelIndex &index) override
    {
        // Collapsed: the icon's tooltip lists the entry's states.
        if (*m_collapsed && event->type() == QEvent::ToolTip) {
            const int entry = index.data(kEntryRole).toInt();
            const auto *all = m_owner->status(entry);
            QString rows;
            if (all) {
                const Theme theme = Theme::fromPalette(m_owner->palette());
                for (const Sidebar::Status &s : *all) {
                    if (!s.shown)
                        continue;
                    const bool lit = s.level != Activity::Level::Off;
                    rows += QStringLiteral("<tr><td style=\"color:%1\">%2</td><td>&nbsp;%3</td></tr>")
                                .arg(lit ? theme.color(s.color).name() : theme.muted.name(),
                                     lit ? QStringLiteral("&#9679;") : QStringLiteral("&#9675;"),
                                     s.shortText.toHtmlEscaped());
                }
            }
            const QString name = index.data(Qt::DisplayRole).toString().toHtmlEscaped();
            QToolTip::showText(event->globalPos(),
                               rows.isEmpty() ? name
                                              : QStringLiteral("<b>%1</b><table cellspacing=\"0\" cellpadding=\"1\">%2</table>")
                                                    .arg(name, rows),
                               view);
            return true;
        }
        const auto *status = statusOf(index);
        if (status && m_owner->statusToolTip) {
            const QRectF r = entryBox(option.rect, index);
            const size_t n = shownCount(*status);
            for (size_t i = 0, slot = 0; i < status->size(); ++i) {
                if (!(*status)[i].visible())
                    continue;
                if (statusRect(r, n, slot++).contains(event->pos())) {
                    QToolTip::showText(event->globalPos(),
                                       m_owner->statusToolTip(index.data(kEntryRole).toInt(), int(i)), view);
                    return true;
                }
            }
        }
        return QStyledItemDelegate::helpEvent(event, view, option, index);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override
    {
        // The sidebar's palette, not the view's: a style sheet or a
        // platform theme can leave the view with stale text colours after
        // the colour scheme changes.
        const QPalette palette = m_owner->palette();
        const Theme theme = Theme::fromPalette(palette);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        // A bottom entry (Settings) a little higher than the others, as far
        // from the window's bottom as from the sides; the top one as far
        // from the top through the layout's margin.
        QRectF r = entryBox(option.rect, index);
        if (const int gap = groupGap(index)) {
            QColor line = theme.muted;
            line.setAlphaF(0.35);
            p->setPen(QPen(line, 1));
            const double y = option.rect.top() + gap / 2.0 + 1.5;
            p->drawLine(QPointF(r.left() + 10, y), QPointF(r.right() - 10, y));
        }
        if (index.data(kEntryRole).toInt() < 0) {
            r = QRectF(option.rect).adjusted(kBottomInset, 0, -kBottomInset, -kBottomInset);
            r.setTop(r.bottom() - kRowHeight);
        }
        const bool selected = option.state & QStyle::State_Selected;
        if (selected || (option.state & QStyle::State_MouseOver)) {
            QColor fill = theme.text;
            fill.setAlphaF(selected ? 0.10 : 0.05);
            p->setPen(Qt::NoPen);
            p->setBrush(fill);
            p->drawRoundedRect(r, 6, 6);
        }
        if (option.state & QStyle::State_HasFocus) {
            QColor focus = palette.color(QPalette::Highlight);
            p->setPen(QPen(focus, 1));
            p->setBrush(Qt::NoBrush);
            p->drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        }
        const int category = index.data(kColorRole).toInt();
        const QColor color = category < 0 ? theme.muted : theme.color(Category(category));
        // The entry itself in the top row; its status LEDs below.
        // A bottom entry (Settings) fills its row, a little larger.
        const bool bottom = index.data(kEntryRole).toInt() < 0;
        const QRectF top = bottom ? r : QRectF(r.left(), r.top(), r.width(), kRowHeight - 4);
        const double x = *m_collapsed ? r.center().x() - kSquare / 2.0 : r.left() + 10;
        const QIcon icon = index.data(kIconRole).value<QIcon>();
        if (!icon.isNull()) {
            // In the text colour, a little larger than the square.
            const int size = kSquare + (bottom ? 10 : 4);
            const qreal dpr = p->device()->devicePixelRatioF();
            QPixmap pm = icon.pixmap(QSize(size, size), dpr);
            {
                QPainter tint(&pm);
                tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                tint.fillRect(pm.rect(), theme.text);
            }
            p->drawPixmap(QPointF(x - (size - kSquare) / 2.0, top.center().y() - size / 2.0), pm);
        } else {
            p->setPen(Qt::NoPen);
            p->setBrush(color);
            p->drawRoundedRect(QRectF(x, top.center().y() - kSquare / 2.0, kSquare, kSquare), 3, 3);
        }
        if (!*m_collapsed) {
            QFont f = option.font;
            if (bottom)
                f.setPointSizeF(f.pointSizeF() * 1.25);
            if (selected)
                f.setWeight(QFont::DemiBold);
            p->setFont(f);
            p->setPen(theme.text);
            const QRectF text = top.adjusted(10 + kSquare + 10, 0, 0, 0);
            const QString name = index.data(Qt::DisplayRole).toString();
            p->drawText(text, Qt::AlignVCenter | Qt::AlignLeft, name);
            const QString mark = index.data(kMarkRole).toString();
            if (!mark.isEmpty()) {
                // Muted and raised, as a footnote sign.
                const int after = QFontMetrics(f).horizontalAdvance(name) + 1;
                p->setPen(theme.muted);
                p->drawText(text.adjusted(after, -QFontMetrics(f).ascent() / 3, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                            mark);
            }
        }
        // Collapsed: up to three small LEDs under the icon.
        if (*m_collapsed) {
            if (const auto *all = m_owner->status(index.data(kEntryRole).toInt())) {
                const std::vector<size_t> leds = iconLeds(*all);
                const double d = 4, gap = 3;
                double lx = r.center().x() - (double(leds.size()) * d + double(leds.size() - 1) * gap) / 2;
                const double ly = top.center().y() + kSquare / 2.0 + 3;
                const QColor background = palette.color(QPalette::Window);
                for (size_t i : leds) {
                    QColor dot = theme.color((*all)[i].color);
                    if ((*all)[i].level == Activity::Level::Afterglow)
                        dot = QColor::fromRgbF((dot.redF() + background.redF()) / 2, (dot.greenF() + background.greenF()) / 2,
                                               (dot.blueF() + background.blueF()) / 2);
                    p->setPen(Qt::NoPen);
                    p->setBrush(dot);
                    p->drawEllipse(QRectF(lx, ly, d, d));
                    lx += d + gap;
                }
            }
        }
        if (const auto *status = statusOf(index)) {
            QFont small = option.font;
            small.setPointSizeF(small.pointSizeF() * 0.8);
            p->setFont(small);
            const QColor background = palette.color(QPalette::Window);
            const size_t n = shownCount(*status);
            for (size_t i = 0, slot = 0; i < status->size(); ++i) {
                const Sidebar::Status &s = (*status)[i];
                if (!s.visible())
                    continue;
                const QRectF cell = statusRect(r, n, slot++);
                QColor dot = theme.color(s.color), text = theme.text;
                if (s.level == Activity::Level::Afterglow) {
                    dot = QColor::fromRgbF((dot.redF() + background.redF()) / 2, (dot.greenF() + background.greenF()) / 2,
                                           (dot.blueF() + background.blueF()) / 2);
                } else if (s.level == Activity::Level::Off) {
                    dot = theme.muted;
                    dot.setAlphaF(0.35);
                    text = theme.muted;
                }
                p->setPen(Qt::NoPen);
                p->setBrush(dot);
                p->drawEllipse(QRectF(cell.left(), cell.center().y() - kStatusDot / 2, kStatusDot, kStatusDot));
                p->setPen(text);
                p->drawText(cell.adjusted(kStatusDot + 5, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, s.shortText);
            }
        }
        p->restore();
    }

private:
    const bool *m_collapsed;
    const Sidebar *m_owner;
};

int64_t nowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

// "+N active" above the bottom entries: lit LEDs out of sight, in the
// colour of the most important; a click scrolls to the first.
class OverflowChip : public QLabel
{
public:
    explicit OverflowChip(QWidget *parent)
        : QLabel(parent)
    {
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * 0.85);
        setFont(small);
        setAlignment(Qt::AlignCenter);
        setCursor(Qt::PointingHandCursor);
        setContentsMargins(8, 2, 8, 2);
        hide();
    }
    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
    }
    void paintEvent(QPaintEvent *event) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor fill = palette().color(QPalette::WindowText);
        fill.setAlphaF(0.08f);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), height() / 2.0, height() / 2.0);
        p.end();
        QLabel::paintEvent(event);
    }
};

Sidebar::Sidebar(QWidget *parent)
    : QWidget(parent)
{
    auto makeList = [this]() {
        auto *list = new QListWidget(this);
        list->setFrameShape(QFrame::NoFrame);
        list->setItemDelegate(new EntryDelegate(&m_collapsed, this, list));
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setMouseTracking(true);
        list->viewport()->setAutoFillBackground(false);
        list->setAutoFillBackground(false);
        list->setAttribute(Qt::WA_TranslucentBackground);
        list->viewport()->setAttribute(Qt::WA_TranslucentBackground);
        return list;
    };
    m_list = makeList();
    m_bottom = makeList();
    m_bottom->setFixedHeight(kRowHeight + 2);
    m_bottom->hide();
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0)
            return;
        m_bottom->setCurrentRow(-1);
        if (onSelect)
            onSelect(row);
    });
    connect(m_bottom, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0)
            return;
        m_list->setCurrentRow(-1);
        if (onSelect)
            onSelect(m_list->count() + row);
    });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, kInset - 2, 1, 12);
    layout->addWidget(m_list, 1);
    m_overflow = new OverflowChip(this);
    m_overflow->onClick = [this]() {
        // A lit LED is never given way for long: lay out now, then scroll.
        fit();
        if (QListWidgetItem *row = m_list->item(m_overflowEntry))
            m_list->scrollToItem(row, QAbstractItemView::PositionAtCenter);
        updateOverflow();
    };
    layout->addWidget(m_overflow, 0, Qt::AlignHCenter);
    layout->addWidget(m_bottom);
    setFixedWidth(kWidth);
    connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() { updateOverflow(); });
    // Layout changes come bundled, and not while the mouse is here.
    auto *timer = new QTimer(this);
    timer->setInterval(500);
    connect(timer, &QTimer::timeout, this, [this]() {
        if (m_gate.due(nowNs(), m_hovered)) {
            fit();
            updateOverflow();
        }
    });
    timer->start();
}

void Sidebar::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    QWidget::enterEvent(event);
}

void Sidebar::leaveEvent(QEvent *event)
{
    m_hovered = false;
    QWidget::leaveEvent(event);
}

void Sidebar::updateOverflow()
{
    if (m_collapsed && m_status.empty())
        return;
    const QRect viewport = m_list->viewport()->rect();
    const Theme theme = Theme::fromPalette(palette());
    int count = 0, firstEntry = -1, best = -1;
    QColor color;
    QString rows;
    for (const auto &[entry, status] : m_status) {
        const QListWidgetItem *row = m_list->item(entry);
        if (!row)
            continue;
        const QRectF r = entryBox(m_list->visualItemRect(row), m_list->indexFromItem(row));
        const size_t n = size_t(std::count_if(status.begin(), status.end(), [](const Status &s) { return s.visible(); }));
        for (size_t i = 0, slot = 0; i < status.size(); ++i) {
            const Status &s = status[i];
            bool inSight = false;
            if (m_collapsed) {
                // In sight as one of the icon's LEDs, if its row is.
                const std::vector<size_t> leds = iconLeds(status);
                inSight = std::find(leds.begin(), leds.end(), i) != leds.end()
                          && viewport.intersects(m_list->visualItemRect(row));
            } else if (s.visible()) {
                inSight = viewport.contains(EntryDelegate::statusRect(r, n, slot).toRect());
                ++slot;
            }
            if (s.level == Activity::Level::Off || inSight || !s.shown)
                continue;
            ++count;
            if (firstEntry < 0)
                firstEntry = entry;
            if (s.priority > best) {
                best = s.priority;
                color = theme.color(s.color);
            }
            rows += QStringLiteral("<tr><td style=\"color:%1\">&#9679;</td><td>&nbsp;%2</td><td>&nbsp;%3</td></tr>")
                        .arg(theme.color(s.color).name(), s.shortText.toHtmlEscaped(), row->text().toHtmlEscaped());
        }
    }
    m_overflowEntry = firstEntry;
    if (count == 0) {
        m_overflow->hide();
        return;
    }
    m_overflow->setText(m_collapsed ? QStringLiteral("+%1").arg(count) : tr("+%1 active").arg(count));
    QPalette pal = m_overflow->palette();
    pal.setColor(QPalette::WindowText, color);
    m_overflow->setPalette(pal);
    m_overflow->setToolTip(QStringLiteral("<table cellspacing=\"0\" cellpadding=\"1\">%1</table>").arg(rows));
    m_overflow->show();
}

int Sidebar::collapsedWidth()
{
    return kCollapsed;
}

double Sidebar::squareLeft()
{
    // The entry's box is inset by 8, the square by 10 in it.
    return 8 + 10;
}

int Sidebar::addEntry(const QString &name, int category)
{
    auto *item = new QListWidgetItem(name, m_list);
    item->setData(kColorRole, category);
    item->setData(kEntryRole, m_list->count() - 1);
    item->setData(kGroupRole, std::exchange(m_groupNext, false) && m_list->count() > 1);
    item->setToolTip(name);
    return m_list->count() - 1;
}

void Sidebar::setMark(int index, const QString &mark, const QString &toolTip)
{
    if (QListWidgetItem *item = m_list->item(index)) {
        item->setData(kMarkRole, mark);
        item->setToolTip(toolTip.isEmpty() ? item->text() : item->text() + mark + QLatin1Char('\n') + toolTip);
        m_list->viewport()->update();
    }
}

void Sidebar::startGroup()
{
    m_groupNext = true;
}

int Sidebar::addBottomEntry(const QString &name, int category)
{
    auto *item = new QListWidgetItem(name, m_bottom);
    item->setData(kColorRole, category);
    item->setData(kEntryRole, -1 - (m_bottom->count() - 1));
    item->setToolTip(name);
    m_bottom->show();
    return m_list->count() + m_bottom->count() - 1;
}

void Sidebar::setStatus(int entry, std::vector<Status> items)
{
    for (Status &s : items)
        s.shownNext = s.shown;
    m_status[entry] = std::move(items);
    // New row heights.
    m_list->doItemsLayout();
    m_list->viewport()->update();
    fit();
    updateOverflow();
}

void Sidebar::setStatusLevel(int entry, int item, Activity::Level level, int64_t lastActiveNs)
{
    auto it = m_status.find(entry);
    if (it == m_status.end() || item < 0 || size_t(item) >= it->second.size())
        return;
    Status &s = it->second[size_t(item)];
    s.lastActiveNs = lastActiveNs;
    if (s.level == level)
        return;
    const bool lit = s.level != Activity::Level::Off, nowLit = level != Activity::Level::Off;
    s.level = level;
    // Lighting or going dark may move LEDs: with the next layout.
    if (lit != nowLit)
        m_gate.request();
    if (QListWidgetItem *row = m_list->item(entry))
        m_list->viewport()->update(m_list->visualItemRect(row));
}

void Sidebar::setStatusShown(int entry, int item, bool shown)
{
    auto it = m_status.find(entry);
    if (it == m_status.end() || item < 0 || size_t(item) >= it->second.size()
        || it->second[size_t(item)].shownNext == shown)
        return;
    // Not yet: a LED drawn before its row has grown lands in the next
    // entry's row.
    it->second[size_t(item)].shownNext = shown;
    m_gate.request();
}

int Sidebar::addBottomEntry(const QString &name, const QIcon &icon)
{
    const int index = addBottomEntry(name, -1);
    QIcon use = icon.isNull() ? gearIcon() : icon;
    m_bottom->item(m_bottom->count() - 1)->setData(kIconRole, use);
    return index;
}

void Sidebar::fit()
{
    // LEDs shown or hidden since the last layout, together with their
    // rows' new heights below.
    bool changed = false;
    for (auto &[entry, status] : m_status) {
        for (Status &s : status) {
            changed = changed || s.shown != s.shownNext;
            s.shown = s.shownNext;
        }
    }
    if (m_collapsed) {
        // The icons' LEDs only, the rows keep their height.
        if (changed)
            m_list->viewport()->update();
        return;
    }
    auto total = [this]() {
        int height = 0;
        for (int row = 0; row < m_list->count(); ++row) {
            height += kRowHeight + (m_list->item(row)->data(kGroupRole).toBool() ? kGroupGap : 0);
            if (const auto *status = this->status(row)) {
                const size_t n = size_t(std::count_if(status->begin(), status->end(),
                                                      [](const Status &s) { return s.visible(); }));
                height += n ? statusLines(n) * kStatusLine + 4 : 0;
            }
        }
        return height;
    };
    std::vector<std::pair<int, size_t>> refs;
    std::vector<statusfit::Item> items;
    for (auto &[entry, status] : m_status) {
        for (size_t i = 0; i < status.size(); ++i) {
            Status &s = status[i];
            changed = changed || s.fitHidden;
            s.fitHidden = false;
            if (!s.shown)
                continue;
            refs.push_back({entry, i});
            items.push_back({s.priority, s.level != Activity::Level::Off, s.lastActiveNs});
        }
    }
    const int available = m_list->viewport()->height();
    int height = total();
    if (height > available) {
        for (size_t k : statusfit::hideOrder(items, nowNs())) {
            m_status[refs[k].first][refs[k].second].fitHidden = true;
            changed = true;
            height = total();
            if (height <= available)
                break;
        }
    }
    m_list->setVerticalScrollBarPolicy(height > available ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    if (changed) {
        m_list->doItemsLayout();
        m_list->viewport()->update();
    }
}

void Sidebar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fit();
    updateOverflow();
}

void Sidebar::setBottomRowHeight(int height)
{
    m_bottomRowHeight = height;
    m_bottom->setFixedHeight(height * std::max(m_bottom->count(), 1));
    // Flush with the window's bottom, where the status bar beside ends.
    QMargins margins = layout()->contentsMargins();
    margins.setBottom(0);
    layout()->setContentsMargins(margins);
    m_bottom->doItemsLayout();
}

const std::vector<Sidebar::Status> *Sidebar::status(int entry) const
{
    auto it = m_status.find(entry);
    return it == m_status.end() || it->second.empty() ? nullptr : &it->second;
}

void Sidebar::setCurrent(int index)
{
    if (index >= m_list->count()) {
        if (m_bottom->currentRow() != index - m_list->count())
            m_bottom->setCurrentRow(index - m_list->count());
        return;
    }
    if (m_list->currentRow() != index)
        m_list->setCurrentRow(index);
}

int Sidebar::current() const
{
    return m_bottom->currentRow() >= 0 ? m_list->count() + m_bottom->currentRow() : m_list->currentRow();
}

QString Sidebar::entryName(int index) const
{
    const QListWidgetItem *item =
        index >= m_list->count() ? m_bottom->item(index - m_list->count()) : m_list->item(index);
    return item ? item->text() : QString();
}

void Sidebar::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;
    setFixedWidth(collapsed ? kCollapsed : kWidth);
    // The status rows hide while collapsed.
    fit();
    updateOverflow();
    m_list->doItemsLayout();
    m_list->viewport()->update();
    m_bottom->viewport()->update();
}

void Sidebar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), sidebarBackground(palette()));
    // The dividers on the last device pixel column inside the widget and
    // on its first row.
    const QTransform device = p.deviceTransform();
    const QRectF r = device.mapRect(QRectF(rect()));
    const int x = int(std::floor(r.right() + 1e-6)) - 1;
    const int y0 = int(std::ceil(r.top() - 1e-6)), y1 = int(std::floor(r.bottom() + 1e-6));
    p.setWorldTransform(device.inverted());
    const QColor frame = Theme::fromPalette(palette()).frame;
    p.fillRect(QRect(x, y0, 1, y1 - y0), frame);
    // And on the first row, under the header that spans the window.
    if (m_topDivider) {
        const int x0 = int(std::ceil(r.left() - 1e-6));
        p.fillRect(QRect(x0, y0, x - x0, 1), frame);
    }
}

void Sidebar::setTopDivider(bool on)
{
    if (m_topDivider == on)
        return;
    m_topDivider = on;
    update();
}
