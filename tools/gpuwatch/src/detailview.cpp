// SPDX-License-Identifier: MIT
#include "detailview.h"


#include <QButtonGroup>
#include <QEvent>
#include <QFont>
#include <QPainter>
#include <QSettings>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QGridLayout>
#include <QLabel>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <ctime>

#include "chartwidget.h"
#include "crosshair.h"
#include "efficiency.h"
#include "rangewindow.h"
#include "sensorcard.h"
#include "seriesstore.h"
#include "theme.h"

namespace {

constexpr double kSamplesPerSecond = 4;     // counters are summed per sample
constexpr int64_t kSecond = 1'000'000'000;
constexpr int64_t kWindows[] = {10 * kSecond, 60 * kSecond, 900 * kSecond};

QString format(double v, int decimals)
{
    return std::isnan(v) ? QStringLiteral("–") : QString::number(v, 'f', decimals);
}

// A rounded panel like a card, for the reference chart.
class Panel : public QWidget
{
public:
    using QWidget::QWidget;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        paintCard(p, this);
    }
};

// The tables of a detail page: beside each other where they fit, the
// first at the left and the last at the right edge with the spare width
// between them; below each other, all at the right edge, where not.
class Tables : public QWidget
{
public:
    explicit Tables(QWidget *parent)
        : QWidget(parent)
    {
        m_grid = new QGridLayout(this);
        m_grid->setContentsMargins(0, 0, 0, 0);
        m_grid->setHorizontalSpacing(24);
        m_grid->setVerticalSpacing(12);
    }
    void add(QWidget *table)
    {
        m_tables.push_back(table);
        place(true);
    }
    QSize minimumSizeHint() const override
    {
        int width = 0;
        for (QWidget *t : m_tables)
            width = std::max(width, t->minimumSizeHint().width());
        return {width, QWidget::minimumSizeHint().height()};
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        refit();
    }

public:
    // Beside each other or below, for the width and the tables shown.
    void refit()
    {
        int needed = 0, shown = 0;
        for (QWidget *t : m_tables) {
            if (!t->isHidden()) {
                needed += t->sizeHint().width();
                ++shown;
            }
        }
        needed += (shown - 1) * m_grid->horizontalSpacing();
        const bool beside = shown > 1 && needed <= width();
        if (beside != m_beside)
            place(beside);
    }

private:

private:
    void place(bool beside)
    {
        m_beside = beside;
        for (QWidget *t : m_tables)
            m_grid->removeWidget(t);
        for (int c = 0; c < m_grid->columnCount(); ++c)
            m_grid->setColumnStretch(c, 0);
        if (m_tables.size() == 1 || !beside) {
            // At the right edge, one below the other.
            for (size_t i = 0; i < m_tables.size(); ++i)
                m_grid->addWidget(m_tables[i], int(i), 1, Qt::AlignRight | Qt::AlignTop);
            m_grid->setColumnStretch(0, 1);
            return;
        }
        // The first left, the others right, the stretch between.
        m_grid->addWidget(m_tables.front(), 0, 0, Qt::AlignLeft | Qt::AlignTop);
        m_grid->setColumnStretch(1, 1);
        for (size_t i = 1; i < m_tables.size(); ++i)
            m_grid->addWidget(m_tables[i], 0, int(i) + 1, Qt::AlignRight | Qt::AlignTop);
    }

    QGridLayout *m_grid;
    std::vector<QWidget *> m_tables;
    bool m_beside = false;
};

// A table cell that lights up when its value changes and fades back
// over kFade, so a change catches the eye without a lasting mark; at
// most once per kCooldown, so a value that changes all the time doesn't
// blink with every update.
class FlashLabel : public QLabel
{
public:
    static constexpr int64_t kFade = 1'500'000'000LL;
    static constexpr int64_t kCooldown = 5'000'000'000LL;

    using QLabel::QLabel;
    // False within the cooldown, where it doesn't light up.
    bool flash(int64_t now_ns)
    {
        if (m_last && now_ns - m_last < kCooldown)
            return false;
        m_at = m_last = now_ns;
        update();
        return true;
    }
    // Repaints while fading; false once it is done.
    bool fade(int64_t now_ns)
    {
        if (!m_at)
            return false;
        update();
        if (now_ns - m_at >= kFade)
            m_at = 0;
        return m_at != 0;
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (m_at) {
            timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            const int64_t now = int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
            const double t = std::clamp(double(now - m_at) / double(kFade), 0.0, 1.0);
            QColor c = palette().color(QPalette::Highlight);
            c.setAlphaF(0.35 * (1 - t) * (1 - t));     // eases out
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawRoundedRect(QRectF(rect()).adjusted(-4, 0, 2, 0), 3, 3);
        }
        QLabel::paintEvent(event);
    }

private:
    int64_t m_at = 0;
    int64_t m_last = 0;     // when it last lit up
};

// A trend's colour fades back to the text's over this once it ended.
constexpr int64_t kTrendFade = 30'000'000'000LL;

int64_t monotonicNow()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

} // namespace

DetailView::DetailView(SensorCard *overview, std::vector<Series> series, QWidget *parent)
    : QWidget(parent)
    , m_series(std::move(series))
{
    for (Series &s : m_series) {
        if (s.direction == trend::Direction::Neutral && s.unit == QStringLiteral("°C"))
            s.direction = trend::Direction::LowerBetter;
    }
    m_names.resize(m_series.size());
    m_verdicts.assign(m_series.size(), trend::Verdict::Steady);
    m_steadySince.assign(m_series.size(), 0);
    m_flashTimer = new QTimer(this);
    m_flashTimer->setInterval(33);
    connect(m_flashTimer, &QTimer::timeout, this, [this]() {
        const int64_t now = monotonicNow();
        bool any = false;
        for (auto &row : m_cells) {
            for (QLabel *cell : row)
                any = static_cast<FlashLabel *>(cell)->fade(now) || any;
        }
        if (!any)
            m_flashTimer->stop();
    });
    m_card = new SensorCard(overview->title(), overview->source(), overview->category(), this);
    overview->addMirror(m_card);

    // Min, max and mean per series and window, in tabular figures; one
    // table per group of series, side by side where they fit.
    QFont figures = font();
    figures.setFeature(QFont::Tag("tnum"), 1);
    QFont head = font();
    head.setPointSizeF(head.pointSizeF() * 0.85);
    QFont heading = font();
    heading.setBold(true);
    const QColor muted = Theme::fromPalette(palette()).muted;
    // The tables in the order of their first group; the groups of a
    // stack in one table.
    std::vector<QString> groups;
    for (const auto &s : m_series) {
        if (std::find(groups.begin(), groups.end(), s.group) == groups.end())
            groups.push_back(s.group);
    }
    auto stackOf = [&](const QString &group) {
        for (const Series &s : m_series) {
            if (s.group == group)
                return s.stack;
        }
        return QString();
    };
    std::vector<std::vector<QString>> tableGroups;
    std::vector<QString> stacks;    // per table, empty for a group alone
    for (const QString &group : groups) {
        const QString stack = stackOf(group);
        const auto it = stack.isEmpty() ? stacks.end() : std::find(stacks.begin(), stacks.end(), stack);
        if (it == stacks.end()) {
            tableGroups.push_back({group});
            stacks.push_back(stack);
        } else {
            tableGroups[size_t(it - stacks.begin())].push_back(group);
        }
    }
    auto *tables = new Tables(this);
    m_tables = tables;
    m_cells.resize(m_series.size());
    m_energyCells.assign(m_series.size(), nullptr);
    for (const std::vector<QString> &members : tableGroups) {
        auto *table = new QWidget(tables);
        auto *grid = new QGridLayout(table);
        grid->setContentsMargins(14, 4, 14, 4);
        grid->setHorizontalSpacing(18);
        grid->setVerticalSpacing(6);
        auto mutedLabel = [&](const QString &text, Qt::Alignment align) {
            auto *l = new QLabel(text, table);
            l->setFont(head);
            l->setForegroundRole(QPalette::WindowText);
            QPalette p = l->palette();
            p.setColor(QPalette::WindowText, muted);
            l->setPalette(p);
            l->setAlignment(align);
            m_mutedLabels.push_back(l);
            return l;
        };
        auto inTable = [&](const Series &s) {
            return std::find(members.begin(), members.end(), s.group) != members.end();
        };
        // Powers: their energy since the start in a column after the
        // windows.
        const bool energy = std::any_of(m_series.begin(), m_series.end(), [&](const Series &s) {
            return inTable(s) && (s.energy || !s.energyMissing.isEmpty());
        });
        const int span = energy ? 11 : 10;
        int row = 0;
        for (size_t g = 0; g < members.size(); ++g) {
            const QString &group = members[g];
            Group entry;
            entry.name = group;
            entry.table = table;
            entry.grid = grid;
            // A gap above the groups after the first.
            if (g > 0)
                grid->addItem(new QSpacerItem(0, 8), row++, 0);
            if (!group.isEmpty()) {
                auto *title = new QLabel(group, table);
                title->setFont(heading);
                grid->addWidget(title, row++, 0, 1, span, Qt::AlignLeft);
                entry.heading = title;
            }
            // The windows' header once, under the first heading.
            if (g == 0) {
                const QString windows[] = {tr("10 s"), tr("1 min"), tr("15 min")};
                for (int w = 0; w < 3; ++w)
                    grid->addWidget(mutedLabel(windows[w], Qt::AlignCenter), row, 1 + 3 * w, 1, 3);
                if (energy)
                    grid->addWidget(mutedLabel(tr("since start"), Qt::AlignRight), row, 10);
                ++row;
                const QString columns[] = {tr("min"), tr("max"), tr("avg")};
                for (int c = 0; c < 9; ++c)
                    grid->addWidget(mutedLabel(columns[c % 3], Qt::AlignRight), row, 1 + c);
                if (energy) {
                    QLabel *l = mutedLabel(tr("energy"), Qt::AlignRight);
                    l->setToolTip(tr("The energy since gpuwatch started, summed from every sample; not wall "
                                     "power, only what the source measures"));
                    grid->addWidget(l, row, 10);
                }
                ++row;
            }
            for (size_t i = 0; i < m_series.size(); ++i) {
                const auto &s = m_series[i];
                if (s.group != group)
                    continue;
                auto *name = new QLabel(s.counter ? tr("%1 (/s)").arg(s.name)
                                                  : QStringLiteral("%1 (%2)").arg(s.name, s.unit),
                                        table);
                name->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                grid->addWidget(name, row, 0);
                m_names[i] = name;
                entry.rows.push_back(name);
                std::vector<QLabel *> cells;
                for (int c = 0; c < 9; ++c) {
                    auto *cell = new FlashLabel(QStringLiteral("–"), table);
                    cell->setFont(figures);
                    cell->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                    grid->addWidget(cell, row, 1 + c);
                    cells.push_back(cell);
                    entry.rows.push_back(cell);
                }
                m_cells[i] = std::move(cells);
                if (s.energy || !s.energyMissing.isEmpty()) {
                    auto *cell = new QLabel(s.energyMissing.isEmpty() ? QStringLiteral("–") : tr("not readable"),
                                            table);
                    cell->setFont(figures);
                    cell->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                    cell->setToolTip(s.energyMissing);
                    grid->addWidget(cell, row, 10);
                    m_energyCells[i] = cell;
                    entry.rows.push_back(cell);
                }
                ++row;
            }
            m_groups.push_back(std::move(entry));
        }
        tables->add(table);
    }
    // A compact block: the names right next to the numbers, spare width
    // outside the tables.
    auto *tableRow = m_tableRow = new QHBoxLayout;
    tableRow->setContentsMargins(0, 0, 0, 0);
    tableRow->setSpacing(24);
    tableRow->addWidget(tables, 1);

    // The reference: one line with name, value and chips, and the chart;
    // hidden until an option is added.
    m_refPanel = new Panel(this);
    m_refPanel->setBackgroundRole(QPalette::Base);
    m_refPanel->setAttribute(Qt::WA_OpaquePaintEvent);
    m_refName = new QLabel(m_refPanel);
    m_refName->setTextFormat(Qt::RichText);
    m_refValue = new QLabel(m_refPanel);
    m_refValue->setObjectName(QStringLiteral("referenceValue"));
    QFont bold = m_refValue->font();
    bold.setWeight(QFont::DemiBold);
    bold.setFeature(QFont::Tag("tnum"), 1);
    m_refValue->setFont(bold);
    m_refValue->setForegroundRole(QPalette::WindowText);
    m_chips = new QHBoxLayout;
    m_chips->setSpacing(6);
    m_chipGroup = new QButtonGroup(this);
    m_chipGroup->setExclusive(true);
    m_refCharts = new QStackedWidget(m_refPanel);
    auto *line = new QHBoxLayout;
    line->setSpacing(10);
    line->addWidget(m_refName);
    line->addWidget(m_refValue);
    line->addStretch();
    line->addLayout(m_chips);
    auto *refLayout = new QVBoxLayout(m_refPanel);
    refLayout->setContentsMargins(14, 8, 14, 10);
    refLayout->setSpacing(6);
    refLayout->addLayout(line);
    refLayout->addWidget(m_refCharts, 1);
    m_refPanel->hide();

    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(20, 16, 20, 20);
    m_layout->setSpacing(14);
    m_layout->addWidget(m_card, 55);
    m_layout->addWidget(m_refPanel, 18);
    m_layout->addLayout(tableRow);

    m_crosshair = new Crosshair(mainChart(), [this](double age) { return describe(age); }, this);
    m_crosshair->addChart(mainChart());
    m_crosshair->enableRanges({m_card->title(), mainChart(), m_series, nullptr});
}

RangeWindow *DetailView::openRange(double oldest, double newest)
{
    return m_crosshair->openRange(oldest, newest);
}

void DetailView::setRangeEnergy(const RangeEnergy &energy)
{
    m_crosshair->setRangeEnergy(energy);
}

const std::vector<RangeWindow *> &DetailView::rangeWindows() const
{
    return m_crosshair->rangeWindows();
}

void DetailView::clearCrosshair()
{
    m_crosshair->clear();
}

QString DetailView::describe(double age) const
{
    const int64_t now = mainChart()->now();
    QStringList lines;
    const int seconds = int(std::round(age));
    lines << (seconds < 60 ? tr("-%1 s").arg(seconds)
                           : tr("-%1:%2 min").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')));
    auto value = [&](const Series &s) {
        const Bucket *b = s.store->bucketAt(now, int64_t(age * 1e9));
        if (!b || b->empty())
            return QStringLiteral("%1: –").arg(s.name);
        if (s.counter)
            return tr("%1: %2 events").arg(s.name).arg(b->sum, 0, 'f', 0);
        return QStringLiteral("%1: %2 %3").arg(s.name, format(b->avg() * s.scale, s.decimals), s.unit);
    };
    for (const Series &s : m_series) {
        if (groupOff(s))
            continue;
        lines << value(s);
        // Which parts the events were, indented under it.
        for (const auto &[name, store] : s.parts) {
            const Bucket *b = store->bucketAt(now, int64_t(age * 1e9));
            if (b && !b->empty() && b->sum > 0)
                lines << tr("  · %1: %2").arg(name).arg(b->sum, 0, 'f', 0);
        }
    }
    // The reference's series, unless the table has it and it is listed.
    if (m_ref >= 0) {
        const Series &ref = m_refs[size_t(m_ref)].value;
        if (std::none_of(m_series.begin(), m_series.end(), [&](const Series &s) { return s.store == ref.store; }))
            lines << value(ref);
    }
    if (m_strip) {
        const QString states = m_strip->describe(age);
        if (!states.isEmpty())
            lines << states;
    }
    return lines.join(QLatin1Char('\n'));
}

void DetailView::addReference(const QString &label, SensorCard *source, std::vector<int> only,
                              const Series &value, const QString &tip, bool experimental)
{
    auto *chart = new ChartWidget(m_refCharts);
    chart->setMinimumHeight(60);
    m_crosshair->addChart(chart);
    source->chart()->addMirror(chart, only);
    m_refCharts->addWidget(chart);
    const int index = int(m_refs.size());
    // The colour of the series whose value it shows, else of the first.
    const int first = only.empty() ? 0 : only.front();
    const auto &series = source->chart()->series();
    Category color = series.size() > size_t(first) ? series[size_t(first)].category : source->category();
    for (const ChartSeries &s : series) {
        if (s.store == value.store)
            color = s.category;
    }
    m_refs.push_back({label, value, color, chart, tip, experimental});

    auto *chip = new QToolButton(m_refPanel);
    chip->setText(label);
    chip->setCheckable(true);
    chip->setAutoRaise(true);
    chip->setToolTip(tr("Show %1 under the chart").arg(label));
    m_chipGroup->addButton(chip, index);
    m_chips->addWidget(chip);
    connect(chip, &QToolButton::clicked, this, [this, index]() { showReference(index); });
    updateChips();

    m_refPanel->show();
    // The choice of the last run, else the first.
    const QString chosen = QSettings().value(QStringLiteral("reference/") + m_card->title()).toString();
    if (m_ref < 0 || label == chosen)
        showReference(index, false);
}

void DetailView::setReferenceShown(const QString &label, bool shown)
{
    for (Reference &r : m_refs) {
        if (r.label == label)
            r.shown = shown;
    }
    updateChips();
    const auto first = std::find_if(m_refs.begin(), m_refs.end(), [](const Reference &r) { return r.shown; });
    m_refPanel->setVisible(first != m_refs.end());
    if (first == m_refs.end() || (m_ref >= 0 && m_refs[size_t(m_ref)].shown))
        return;
    // The choice of the last run again where it is back, else the first.
    const QString chosen = QSettings().value(QStringLiteral("reference/") + m_card->title()).toString();
    int index = int(first - m_refs.begin());
    for (size_t i = 0; i < m_refs.size(); ++i) {
        if (m_refs[i].shown && m_refs[i].label == chosen)
            index = int(i);
    }
    showReference(index, false);
}

void DetailView::updateChips()
{
    // A single option needs no chip.
    const auto shown = std::count_if(m_refs.begin(), m_refs.end(), [](const Reference &r) { return r.shown; });
    for (size_t i = 0; i < m_refs.size(); ++i) {
        if (QAbstractButton *b = m_chipGroup->button(int(i)))
            b->setVisible(shown > 1 && m_refs[i].shown);
    }
}

void DetailView::setGroupShown(const QString &group, bool shown)
{
    for (Group &g : m_groups) {
        if (g.name == group) {
            g.shown = shown;
            applyGroup(g);
        }
    }
}

void DetailView::setGroupCollapsible(const QString &group)
{
    const QString key = QStringLiteral("collapsed/%1/%2").arg(m_card->title(), group);
    for (Group &g : m_groups) {
        auto *label = qobject_cast<QLabel *>(g.heading);
        if (g.name != group || !label)
            continue;
        // A flat switch in place of the heading, with an arrow that
        // points down while the rows show.
        auto *button = new QToolButton(g.table);
        button->setObjectName(QStringLiteral("groupSwitch"));
        button->setText(g.name);
        button->setFont(label->font());
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setAutoRaise(true);
        button->setCursor(Qt::PointingHandCursor);
        delete g.grid->replaceWidget(label, button);  // the old layout item
        delete label;
        g.heading = button;
        g.collapsed = QSettings().value(key, false).toBool();
        const QString name = g.name;
        connect(button, &QToolButton::clicked, this, [this, name, key]() {
            for (Group &other : m_groups) {
                if (other.name == name) {
                    other.collapsed = !other.collapsed;
                    QSettings().setValue(key, other.collapsed);
                    applyGroup(other);
                }
            }
            m_crosshair->refresh();
        });
        applyGroup(g);
    }
}

bool DetailView::isGroupCollapsed(const QString &group) const
{
    return std::any_of(m_groups.begin(), m_groups.end(),
                       [&](const Group &g) { return g.name == group && g.collapsed; });
}

void DetailView::applyGroup(Group &group)
{
    if (group.heading)
        group.heading->setVisible(group.shown);
    if (auto *button = qobject_cast<QToolButton *>(group.heading)) {
        button->setArrowType(group.collapsed ? Qt::RightArrow : Qt::DownArrow);
        button->setToolTip(group.collapsed ? tr("Show the rows of this group")
                                           : tr("Fold the rows of this group away"));
    }
    for (QWidget *w : group.rows)
        w->setVisible(group.shown && !group.collapsed);
    // The table shows while any of its groups does.
    const bool any = std::any_of(m_groups.begin(), m_groups.end(),
                                 [&](const Group &g) { return g.table == group.table && g.shown; });
    group.table->setVisible(any);
    static_cast<Tables *>(m_tables)->refit();
}

bool DetailView::groupOff(const Series &s) const
{
    return std::any_of(m_groups.begin(), m_groups.end(),
                       [&](const Group &g) { return g.name == s.group && (!g.shown || g.collapsed); });
}

void DetailView::setBesideTable(QWidget *widget)
{
    widget->setParent(this);
    m_tableRow->insertWidget(0, widget, 0, Qt::AlignLeft | Qt::AlignTop);
}

void DetailView::addStateStrip(std::vector<StateStrip::Row> rows)
{
    // In the card under the chart's time axis, as on the Bottleneck page:
    // the card's margins line it up with the plot.
    m_strip = new StateStrip(mainChart(), std::move(rows), m_card);
    m_crosshair->addStrip(m_strip);
    m_crosshair->setRangeStrip(m_strip);
    static_cast<QVBoxLayout *>(m_card->layout())->addWidget(m_strip);
    m_strip->setVisible(!m_strip->isEmpty());
}

void DetailView::changeEvent(QEvent *event)
{
    // A colour scheme switch: the colours set on labels follow.
    if (event->type() == QEvent::PaletteChange) {
        const Theme theme = Theme::fromPalette(palette());
        for (QLabel *l : m_mutedLabels) {
            QPalette p = l->palette();
            p.setColor(QPalette::WindowText, theme.muted);
            l->setPalette(p);
        }
        for (size_t i = 0; i < m_series.size(); ++i)
            colorRow(i, monotonicNow());
        if (m_ref >= 0) {
            QPalette p = m_refValue->palette();
            p.setColor(QPalette::WindowText, theme.color(m_refs[size_t(m_ref)].color));
            m_refValue->setPalette(p);
            showReferenceName();
        }
    }
    QWidget::changeEvent(event);
}

void DetailView::showReference(int index, bool remember)
{
    m_ref = index;
    if (remember)
        QSettings().setValue(QStringLiteral("reference/") + m_card->title(), m_refs[size_t(index)].label);
    const Reference &r = m_refs[size_t(index)];
    m_refCharts->setCurrentIndex(index);
    m_chipGroup->button(index)->setChecked(true);
    showReferenceName();
    QPalette p = m_refValue->palette();
    p.setColor(QPalette::WindowText, Theme::fromPalette(palette()).color(r.color));
    m_refValue->setPalette(p);
    m_refValue->clear();
    refreshLive(r.chart->now());
}

void DetailView::showReferenceName()
{
    const Reference &r = m_refs[size_t(m_ref)];
    const QString star = QStringLiteral(" <span style=\"color:%1\">*</span>")
                             .arg(Theme::fromPalette(palette()).color(Category::Warn).name());
    m_refName->setText(r.experimental ? r.label.toHtmlEscaped() + star : r.label.toHtmlEscaped());
    m_refName->setToolTip(r.tip);
}

void DetailView::refreshLive(int64_t now_ns)
{
    if (!isVisible())
        return;
    if (m_frozen)
        now_ns = m_frozen;
    if (m_strip) {
        m_strip->update();
        // The strip's tooltip follows the data in place.
        m_crosshair->refresh();
    }
    if (m_ref < 0)
        return;
    const Series &s = m_refs[size_t(m_ref)].value;
    QString text;
    if (s.counter) {
        const double mean = s.store->recentMean(now_ns, kWindows[0]);
        text = tr("%1 /s").arg(format(mean * kSamplesPerSecond, 1));
    } else {
        const auto &t0 = s.store->tier(0);
        const double v = t0.empty() || t0.back().empty() ? std::nan("") : t0.back().last;
        text = QStringLiteral("%1 %2").arg(format(v * s.scale, s.decimals), s.unit);
    }
    if (m_refValue->text() != text)
        m_refValue->setText(text);
}

ChartWidget *DetailView::mainChart() const
{
    return m_card->chart();
}

void DetailView::freezeAt(int64_t now_ns)
{
    if (m_frozen == now_ns)
        return;
    m_frozen = now_ns;
    mainChart()->freezeAt(now_ns);
    for (const Reference &r : m_refs)
        r.chart->freezeAt(now_ns);
    if (m_strip)
        m_strip->update();
    refresh(now_ns ? now_ns : mainChart()->now());
}

void DetailView::refresh(int64_t now_ns)
{
    if (!isVisible())
        return;
    if (m_frozen)
        now_ns = m_frozen;
    const int64_t now = monotonicNow();
    bool flashed = false;
    for (size_t i = 0; i < m_series.size(); ++i) {
        const Series &s = m_series[i];
        double mean[3];
        for (int w = 0; w < 3; ++w) {
            auto st = s.store->windowStats(now_ns, kWindows[w]);
            const double scale = s.counter ? kSamplesPerSecond : s.scale;
            const double v[] = {st.min * scale, st.max * scale, st.avg * scale};
            mean[w] = v[2];
            for (int c = 0; c < 3; ++c) {
                QLabel *cell = m_cells[i][size_t(3 * w + c)];
                const QString text = format(v[c], s.counter ? 1 : s.decimals);
                if (cell->text() == text)
                    continue;
                // A shown number that changed lights up; not the first one.
                const bool first = cell->text() == QStringLiteral("–");
                cell->setText(text);
                if (!first && !m_frozen && static_cast<FlashLabel *>(cell)->flash(now))
                    flashed = true;
            }
        }
        if (m_energyCells[i] && s.energy && s.energyMissing.isEmpty()) {
            // Gaps without samples are missing from the sum: say how much
            // of the time it covers once that is less than 99 %.
            const double coverage = s.energy->coverage();
            QString text = QString::fromStdString(formatEnergy(s.energy->joules()));
            QString tip;
            if (coverage < 0.99) {
                text += QStringLiteral(" · %1 %").arg(std::floor(100 * coverage), 0, 'f', 0);
                tip = tr("Covers %1 % of the time since the first sample: the energy of gaps without "
                         "samples (source not readable, gpuwatch stalled or suspended) is missing.")
                          .arg(100 * coverage, 0, 'f', 1);
            }
            if (m_energyCells[i]->text() != text)
                m_energyCells[i]->setText(text);
            if (m_energyCells[i]->toolTip() != tip)
                m_energyCells[i]->setToolTip(tip);
        }
        const auto verdict = trend::judge(mean[0], mean[1], mean[2], s.direction,
                                          trend::minimumChange(s.counter ? "/s" : s.unit.toStdString()));
        if (verdict != trend::Verdict::Steady) {
            // Green or red at once, also in place of the other.
            if (verdict != m_verdicts[i] || m_steadySince[i]) {
                m_verdicts[i] = verdict;
                m_steadySince[i] = 0;
                colorRow(i, now);
            }
        } else if (m_verdicts[i] != trend::Verdict::Steady) {
            // Back to steady: the colour fades out slowly.
            if (!m_steadySince[i])
                m_steadySince[i] = now;
            colorRow(i, now);
        }
    }
    if (flashed && !m_flashTimer->isActive())
        m_flashTimer->start();
}

void DetailView::colorRow(size_t i, int64_t now)
{
    // Green while it gets better, red while worse, else the text colour;
    // after a trend, between them as it fades.
    const Theme theme = Theme::fromPalette(palette());
    const QColor text = palette().color(QPalette::WindowText);
    double fade = 0;
    if (m_steadySince[i]) {
        fade = std::clamp(double(now - m_steadySince[i]) / double(kTrendFade), 0.0, 1.0);
        if (fade >= 1) {
            m_verdicts[i] = trend::Verdict::Steady;
            m_steadySince[i] = 0;
        }
    }
    const QColor colour = m_verdicts[i] == trend::Verdict::Better  ? theme.color(Category::Good)
                         : m_verdicts[i] == trend::Verdict::Worse ? theme.color(Category::Critical)
                                                                  : text;
    const auto mix = [fade](double a, double b) { return a + (b - a) * fade; };
    const QColor color = QColor::fromRgbF(float(mix(colour.redF(), text.redF())), float(mix(colour.greenF(), text.greenF())),
                                          float(mix(colour.blueF(), text.blueF())));
    std::vector<QLabel *> labels = m_cells[i];
    labels.push_back(m_names[i]);
    for (QLabel *l : labels) {
        if (!l)
            continue;
        QPalette p = l->palette();
        p.setColor(QPalette::WindowText, color);
        l->setPalette(p);
    }
}
