// SPDX-License-Identifier: MIT
#include "sidebar.h"

#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <cmath>

#include "theme.h"

namespace {

constexpr int kWidth = 200;
constexpr int kCollapsed = 52;
constexpr int kSquare = 12;
constexpr int kRowHeight = 32;
constexpr int kColorRole = Qt::UserRole + 1;

QColor sidebarBackground(const QPalette &palette)
{
    const QColor window = palette.color(QPalette::Window);
    return Theme::fromPalette(palette).dark ? window.lighter(112) : window.darker(103);
}

class EntryDelegate : public QStyledItemDelegate
{
public:
    EntryDelegate(const bool *collapsed, const QWidget *owner, QObject *parent)
        : QStyledItemDelegate(parent)
        , m_collapsed(collapsed)
        , m_owner(owner)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return {kCollapsed, kRowHeight};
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
        const QRectF r = QRectF(option.rect).adjusted(8, 2, -8, -2);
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
        const double x = *m_collapsed ? r.center().x() - kSquare / 2.0 : r.left() + 10;
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawRoundedRect(QRectF(x, r.center().y() - kSquare / 2.0, kSquare, kSquare), 3, 3);
        if (!*m_collapsed) {
            QFont f = option.font;
            if (selected)
                f.setWeight(QFont::DemiBold);
            p->setFont(f);
            p->setPen(theme.text);
            p->drawText(r.adjusted(10 + kSquare + 10, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                        index.data(Qt::DisplayRole).toString());
        }
        p->restore();
    }

private:
    const bool *m_collapsed;
    const QWidget *m_owner;
};

} // namespace

Sidebar::Sidebar(QWidget *parent)
    : QWidget(parent)
{
    m_list = new QListWidget(this);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setItemDelegate(new EntryDelegate(&m_collapsed, this, m_list));
    m_list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setMouseTracking(true);
    m_list->viewport()->setAutoFillBackground(false);
    m_list->setAutoFillBackground(false);
    m_list->setAttribute(Qt::WA_TranslucentBackground);
    m_list->viewport()->setAttribute(Qt::WA_TranslucentBackground);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && onSelect)
            onSelect(row);
    });

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 12, 1, 12);
    layout->addWidget(m_list);
    setFixedWidth(kWidth);
}

int Sidebar::collapsedWidth()
{
    return kCollapsed;
}

int Sidebar::addEntry(const QString &name, int category)
{
    auto *item = new QListWidgetItem(name, m_list);
    item->setData(kColorRole, category);
    item->setToolTip(name);
    return m_list->count() - 1;
}

void Sidebar::setCurrent(int index)
{
    if (m_list->currentRow() != index)
        m_list->setCurrentRow(index);
}

int Sidebar::current() const
{
    return m_list->currentRow();
}

QString Sidebar::entryName(int index) const
{
    const QListWidgetItem *item = m_list->item(index);
    return item ? item->text() : QString();
}

void Sidebar::setCollapsed(bool collapsed)
{
    if (m_collapsed == collapsed)
        return;
    m_collapsed = collapsed;
    setFixedWidth(collapsed ? kCollapsed : kWidth);
    m_list->viewport()->update();
}

void Sidebar::setTopLeftRadius(double radius)
{
    if (m_radius == radius)
        return;
    m_radius = radius;
    update();
}

void Sidebar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (m_radius > 0) {
        // The window's rounded corner: leave the outside transparent.
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        path.addRoundedRect(QRectF(rect()).adjusted(0, 0, 0, m_radius), m_radius, m_radius);
        path.addRect(QRectF(rect()).adjusted(m_radius, 0, 0, 0));
        path.addRect(QRectF(rect()).adjusted(0, m_radius, 0, 0));
        p.setRenderHint(QPainter::Antialiasing);
        p.fillPath(path.simplified(), sidebarBackground(palette()));
        p.setRenderHint(QPainter::Antialiasing, false);
    } else {
        p.fillRect(rect(), sidebarBackground(palette()));
    }
    // The divider on the last device pixel column inside the widget.
    const QTransform device = p.deviceTransform();
    const QRectF r = device.mapRect(QRectF(rect()));
    const int x = int(std::floor(r.right() + 1e-6)) - 1;
    const int y0 = int(std::ceil(r.top() - 1e-6)), y1 = int(std::floor(r.bottom() + 1e-6));
    p.setWorldTransform(device.inverted());
    p.fillRect(QRect(x, y0, 1, y1 - y0), Theme::fromPalette(palette()).frame);
}
