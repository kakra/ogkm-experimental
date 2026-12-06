// SPDX-License-Identifier: MIT
#include "rangewindow.h"

#include <QDateTime>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <ctime>

#include "chartwidget.h"
#include "efficiency.h"
#include "processtable.h"
#include "seriesstore.h"
#include "statestrip.h"
#include "timerange.h"

std::vector<RangeWindow *> RangeWindow::s_open;

namespace {

constexpr double kSamplesPerSecond = 4;     // counters are summed per sample

int64_t monotonicNow()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

// CLOCK_MONOTONIC ns and the wall clock, for times of day.
QDateTime wallOf(int64_t t_ns)
{
    const int64_t ms = QDateTime::currentMSecsSinceEpoch() + (t_ns - monotonicNow()) / 1'000'000;
    return QDateTime::fromMSecsSinceEpoch(ms);
}

// The latest time of day `seconds` that is not in the future, as
// CLOCK_MONOTONIC ns.
int64_t monotonicOfClock(int seconds)
{
    const QDateTime now = QDateTime::currentDateTime();
    QDateTime at(now.date(), QTime::fromMSecsSinceStartOfDay(seconds * 1000));
    if (at > now)
        at = at.addDays(-1);
    return monotonicNow() + now.msecsTo(at) * 1'000'000;
}

QString format(double v, int decimals)
{
    return std::isnan(v) ? QStringLiteral("–") : QString::number(v, 'f', decimals);
}

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

} // namespace

int RangeWindow::nextNumber()
{
    for (int n = 1;; ++n) {
        if (std::none_of(s_open.begin(), s_open.end(), [n](const RangeWindow *w) { return w->m_number == n; }))
            return n;
    }
}

RangeWindow::RangeWindow(const RangeSource *source, double oldest, double newest, QWidget *parent)
    : QWidget(parent, Qt::Window)
    , m_source(source)
    , m_number(nextNumber())
    , m_oldest(oldest)
    , m_newest(newest)
{
    s_open.push_back(this);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("%1 – range %2").arg(source->title).arg(m_number));
    build();
    m_timer = new QTimer(this);
    m_timer->setInterval(500);
    connect(m_timer, &QTimer::timeout, this, [this]() {
        refresh();
        // A pinned band moves with the data.
        if (m_pinned && m_onChange)
            m_onChange();
    });
    m_timer->start();
    showRange();
    refresh();
}

RangeWindow::~RangeWindow()
{
    s_open.erase(std::remove(s_open.begin(), s_open.end(), this), s_open.end());
}

int64_t RangeWindow::now() const
{
    return m_source->chart->now();
}

double RangeWindow::history() const
{
    // The oldest data the page's series keep, at least the chart's span.
    int64_t span = 0;
    for (const auto &s : m_source->series)
        span = std::max(span, s.store->spanNs());
    return std::max(double(span) / 1e9, 1.0);
}

double RangeWindow::oldest() const
{
    return m_pinned ? double(now() - m_start) / 1e9 : m_oldest;
}

double RangeWindow::newest() const
{
    return m_pinned ? double(now() - m_end) / 1e9 : m_newest;
}

RangeMark RangeWindow::mark() const
{
    return {oldest(), newest(), m_number, false};
}

bool RangeWindow::setRange(double oldest, double newest, QString *error)
{
    const std::string why = checkRange(oldest, newest, history());
    if (!why.empty()) {
        if (error)
            *error = qs(why);
        return false;
    }
    m_oldest = oldest;
    m_newest = newest;
    m_start = now() - int64_t(oldest * 1e9);
    m_end = now() - int64_t(newest * 1e9);
    showRange();
    refresh();
    if (m_onChange)
        m_onChange();
    return true;
}

void RangeWindow::setPinned(bool pinned)
{
    if (pinned == m_pinned)
        return;
    // The range stays where it is at this moment.
    const double o = oldest(), n = newest();
    m_pinned = pinned;
    m_oldest = o;
    m_newest = n;
    m_start = now() - int64_t(o * 1e9);
    m_end = now() - int64_t(n * 1e9);
    m_pin->setChecked(pinned);
    showRange();
    if (m_onChange)
        m_onChange();
}

void RangeWindow::build()
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(14, 12, 14, 12);
    layout->setSpacing(10);

    // Number, page and range; pencil and pin.
    auto *head = new QHBoxLayout;
    head->setSpacing(8);
    m_badge = new QLabel(QString::number(m_number), this);
    m_badge->setAlignment(Qt::AlignCenter);
    m_badge->setFixedSize(22, 22);
    auto *title = new QLabel(m_source->title, this);
    QFont bold = title->font();
    bold.setBold(true);
    title->setFont(bold);
    m_range = new QLabel(this);
    QFont figures = font();
    figures.setFeature(QFont::Tag("tnum"), 1);
    m_range->setFont(figures);
    m_edit = new QToolButton(this);
    m_edit->setIcon(QIcon::fromTheme(QStringLiteral("document-edit")));
    if (m_edit->icon().isNull())
        m_edit->setText(QStringLiteral("✎"));
    m_edit->setAutoRaise(true);
    m_edit->setToolTip(tr("Edit the range"));
    connect(m_edit, &QToolButton::clicked, this, [this]() { startEdit(); });
    m_pin = new QToolButton(this);
    m_pin->setIcon(QIcon::fromTheme(QStringLiteral("window-pin")));
    if (m_pin->icon().isNull())
        m_pin->setText(tr("Pin"));
    m_pin->setCheckable(true);
    m_pin->setAutoRaise(true);
    m_pin->setToolTip(tr("Pin the range to its times of day; unpinned it stays at the same offsets before now"));
    connect(m_pin, &QToolButton::toggled, this, [this](bool on) { setPinned(on); });
    head->addWidget(m_badge);
    head->addWidget(title);
    head->addWidget(m_range, 1);
    head->addWidget(m_edit);
    head->addWidget(m_pin);
    layout->addLayout(head);

    // The range's fields while editing.
    m_editRow = new QWidget(this);
    auto *edit = new QGridLayout(m_editRow);
    edit->setContentsMargins(0, 0, 0, 0);
    m_from = new QLineEdit(m_editRow);
    m_to = new QLineEdit(m_editRow);
    for (QLineEdit *e : {m_from, m_to}) {
        e->setFont(figures);
        connect(e, &QLineEdit::returnPressed, this, [this]() { applyEdit(); });
    }
    m_error = new QLabel(m_editRow);
    m_error->setWordWrap(true);
    edit->addWidget(new QLabel(tr("From"), m_editRow), 0, 0);
    edit->addWidget(m_from, 0, 1);
    edit->addWidget(new QLabel(tr("to"), m_editRow), 0, 2);
    edit->addWidget(m_to, 0, 3);
    edit->addWidget(m_error, 1, 0, 1, 4);
    m_editRow->hide();
    layout->addWidget(m_editRow);

    // Min, max and mean of each series, one table per group as on the
    // detail pages; the events of counters in a column of their own.
    std::vector<QString> groups;
    for (const auto &series : m_source->series) {
        if (std::find(groups.begin(), groups.end(), series.group) == groups.end())
            groups.push_back(series.group);
    }
    for (const QString &group : groups) {
        std::vector<size_t> members;
        bool counters = false;
        for (size_t i = 0; i < m_source->series.size(); ++i) {
            if (m_source->series[i].group == group) {
                members.push_back(i);
                counters = counters || m_source->series[i].counter;
            }
        }
        auto *table = new ProcessTable({group, tr("min"), tr("max"), tr("avg"), tr("events")},
                                       tr("The series in the range: min, max and the mean over time; "
                                          "counters as events per second and their sum"),
                                       this);
        table->setColumnAlignment(0, Qt::AlignRight);
        table->setColumnVisible(4, counters);
        layout->addWidget(table);
        m_tables.emplace_back(table, std::move(members));
    }

    // The energy of the powers in the range, with their mean power.
    for (size_t i = 0; i < m_source->series.size(); ++i) {
        const auto &s = m_source->series[i];
        if (s.energy || !s.energyMissing.isEmpty())
            m_powerSeries.push_back(i);
    }
    if (!m_powerSeries.empty()) {
        m_powers = new ProcessTable({tr("Energy"), tr("in range"), tr("mean")},
                                    tr("The energy of each power in the range, the integral over the time "
                                       "with data, and its mean power; only what the source measures, not "
                                       "the power at the wall"),
                                    this);
        m_powers->setColumnAlignment(0, Qt::AlignRight);
        layout->addWidget(m_powers);
    }

    // What a frame cost: rows only for what has frames and power in the
    // range, the CPU's missing reading said below the table.
    const RangeEnergy &energy = m_source->energy;
    if (energy.frames && (energy.gpu || energy.cpu)) {
        m_energy = new ProcessTable({tr("Energy per frame"), tr("per frame"), tr("fps/W")},
                                    tr("The energy over the frames of the range: the integral of the "
                                       "power over the time with frames, divided by the frames in it; "
                                       "fps/W is its inverse, frames per joule"),
                                    this);
        m_energy->setColumnAlignment(0, Qt::AlignRight);
        layout->addWidget(m_energy);
        if (!energy.cpu || !energy.cpuHint.isEmpty()) {
            m_energyHint = new QLabel(energy.cpuHint.isEmpty() ? tr("No CPU package power.") : energy.cpuHint, this);
            m_energyHint->setWordWrap(true);
            QPalette p = m_energyHint->palette();
            p.setColor(QPalette::WindowText, Theme::fromPalette(palette()).muted);
            m_energyHint->setPalette(p);
            layout->addWidget(m_energyHint);
        }
    }

    // What the state strip held.
    if (m_source->strip) {
        m_states = new ProcessTable({tr("States"), tr("In range")},
                                    tr("The state strip in the range: the share of time of each state, "
                                       "the range of P-states and link speeds, the events of each counter"),
                                    this);
        layout->addWidget(m_states);
    }
    layout->addStretch();
}

void RangeWindow::showRange()
{
    const double o = oldest(), n = newest();
    QString text;
    if (m_pinned) {
        const int64_t t = now();
        text = QStringLiteral("%1 … %2").arg(wallOf(t - int64_t(o * 1e9)).toString(QStringLiteral("HH:mm:ss")),
                                               wallOf(t - int64_t(n * 1e9)).toString(QStringLiteral("HH:mm:ss")));
    } else {
        text = QStringLiteral("%1 … %2").arg(qs(formatOffset(o)), qs(formatOffset(n)));
    }
    text += QStringLiteral("  (%1)").arg(qs(formatDuration(o - n)));
    m_range->setText(text);
    // The badge in the band's colour.
    const Theme theme = Theme::fromPalette(palette());
    const QColor c = theme.color(rangeMarkColor(m_number));
    m_badge->setStyleSheet(QStringLiteral("QLabel { background: %1; color: %2; border-radius: 11px; font-weight: bold; }")
                               .arg(c.name(), theme.dark ? QStringLiteral("black") : QStringLiteral("white")));
}

void RangeWindow::startEdit()
{
    const double o = oldest(), n = newest();
    if (m_pinned) {
        const int64_t t = now();
        m_from->setText(wallOf(t - int64_t(o * 1e9)).toString(QStringLiteral("HH:mm:ss")));
        m_to->setText(wallOf(t - int64_t(n * 1e9)).toString(QStringLiteral("HH:mm:ss")));
        m_from->setToolTip(tr("Time of day, e.g. 12:31:05"));
    } else {
        m_from->setText(qs(formatOffset(o)));
        m_to->setText(qs(formatOffset(n)));
        m_from->setToolTip(tr("Offset before now, e.g. −2:00 min or −90 s"));
    }
    m_to->setToolTip(m_from->toolTip());
    m_error->clear();
    m_editRow->show();
    m_from->setFocus();
    m_from->selectAll();
}

void RangeWindow::applyEdit()
{
    double o = 0, n = 0;
    QString error;
    if (m_pinned) {
        const auto a = parseClock(m_from->text().toStdString()), b = parseClock(m_to->text().toStdString());
        if (!a || !b) {
            error = tr("Write times of day as 12:31 or 12:31:05.");
        } else {
            const int64_t t = now();
            o = double(t - monotonicOfClock(*a)) / 1e9;
            n = double(t - monotonicOfClock(*b)) / 1e9;
        }
    } else {
        const auto a = parseOffset(m_from->text().toStdString()), b = parseOffset(m_to->text().toStdString());
        if (!a || !b) {
            error = tr("Write offsets before now as −2:00 min, −90 s or −1:02:03 h.");
        } else {
            o = *a;
            n = *b;
        }
    }
    if (error.isEmpty() && setRange(o, n, &error)) {
        m_editRow->hide();
        return;
    }
    m_error->setText(error);
}

void RangeWindow::cancelEdit()
{
    m_editRow->hide();
    m_error->clear();
}

void RangeWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && m_editRow->isVisible()) {
        cancelEdit();
        return;
    }
    QWidget::keyPressEvent(event);
}

void RangeWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange) {
        showRange();
        if (m_energyHint) {
            QPalette p = m_energyHint->palette();
            p.setColor(QPalette::WindowText, Theme::fromPalette(palette()).muted);
            m_energyHint->setPalette(p);
        }
    }
    QWidget::changeEvent(event);
}

void RangeWindow::refresh()
{
    const int64_t t = now();
    const double o = oldest(), n = newest();
    const int64_t from = int64_t(o * 1e9), to = int64_t(std::max(n, 0.0) * 1e9);
    showRange();
    const auto &series = m_source->series;
    for (const auto &[table, members] : m_tables) {
        std::vector<QStringList> rows;
        for (size_t i : members) {
            const auto &s = series[i];
            const SeriesStore::RangeStats r = s.store->rangeStats(t, from, to);
            const double scale = s.counter ? kSamplesPerSecond : s.scale;
            const int decimals = s.counter ? 1 : s.decimals;
            rows.push_back({s.counter ? tr("%1 (/s)").arg(s.name) : QStringLiteral("%1 (%2)").arg(s.name, s.unit),
                            format(r.min * scale, decimals), format(r.max * scale, decimals),
                            format(r.avg * scale, decimals),
                            !s.counter ? QString()
                            : std::isnan(r.min) ? QStringLiteral("–")
                                                : QString::number(std::lround(r.sum))});
        }
        table->setRows(rows);
    }
    if (m_powers) {
        std::vector<QStringList> rows;
        for (size_t i : m_powerSeries) {
            const auto &s = series[i];
            if (!s.energyMissing.isEmpty()) {
                rows.push_back({s.name, tr("not readable"), QString()});
                continue;
            }
            const SeriesStore::RangeStats r = s.store->rangeStats(t, from, to);
            const double joules = r.covered_ns > 0 ? r.avg * double(r.covered_ns) / 1e9 : std::nan("");
            rows.push_back({s.name, qs(formatEnergy(joules)), QStringLiteral("%1 %2").arg(format(r.avg, 1), s.unit)});
        }
        m_powers->setRows(rows);
    }
    if (m_energy) {
        const RangeEnergy &energy = m_source->energy;
        std::vector<QStringList> rows;
        auto row = [&](const QString &name, double perFrame, double framesPerJoule) {
            rows.push_back({name, qs(formatJoules(perFrame)), qs(formatFramesPerJoule(framesPerJoule))});
        };
        EnergyPerFrame gpu, cpu;
        if (energy.gpu)
            gpu = energyPerFrame(*energy.gpu, *energy.frames, t, from, to);
        if (energy.cpu)
            cpu = energyPerFrame(*energy.cpu, *energy.frames, t, from, to);
        if (gpu.frames > 0)
            row(tr("GPU"), gpu.perFrame(), gpu.framesPerJoule());
        if (cpu.frames > 0)
            row(tr("CPU package"), cpu.perFrame(), cpu.framesPerJoule());
        // Both: each over its own time with data, which is the same where
        // neither power has a gap.
        if (gpu.frames > 0 && cpu.frames > 0) {
            const double sum = gpu.perFrame() + cpu.perFrame();
            row(tr("Sum"), sum, sum > 0 ? 1 / sum : std::nan(""));
        }
        // Without frames in the range, nothing: no table, no hint.
        m_energy->setRows(rows);
        m_energy->setVisible(!rows.empty());
        if (m_energyHint)
            m_energyHint->setVisible(gpu.frames > 0 && cpu.frames <= 0);
    }
    if (m_states) {
        // Each state in its colour where it was active, the others in the
        // table's; the states of a group indented under it.
        const auto lines = m_source->strip->summary(o, std::max(n, 0.0));
        const Theme theme = Theme::fromPalette(palette());
        std::vector<QStringList> rows;
        for (const auto &line : lines)
            rows.push_back({line.part ? QStringLiteral("    ") + line.name : line.name, line.value});
        m_states->setRows(rows);
        for (size_t k = 0; k < lines.size(); ++k)
            m_states->setRowColor(k, lines[k].active ? theme.color(lines[k].color) : QColor());
    }
}
