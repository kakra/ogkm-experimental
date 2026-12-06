// SPDX-License-Identifier: MIT
#pragma once

#include <QWidget>

#include <cstdint>
#include <functional>
#include <vector>

#include "detailview.h"
#include "theme.h"

class ChartWidget;
class ProcessTable;
class QLabel;
class SeriesStore;
class QLineEdit;
class QTimer;
class QToolButton;
class StateStrip;

// What a frame cost in a range (see energyPerFrame()): the frame rate and
// the power of the GPU and of the CPU package, nullptr where there is
// none; cpuHint says why the CPU's is missing, where it is.
struct RangeEnergy
{
    const SeriesStore *frames = nullptr;
    const SeriesStore *gpu = nullptr;
    const SeriesStore *cpu = nullptr;
    QString cpuHint;
};

// What a range is summarized from: a page's title, the chart whose "now"
// and time axis the range refers to, the page's series (as in its tables)
// and its state strip, if any. Owned by the page.
struct RangeSource
{
    QString title;
    const ChartWidget *chart = nullptr;
    std::vector<DetailView::Series> series;
    StateStrip *strip = nullptr;
    RangeEnergy energy = {};
};

// The summary of a time range marked on a page, in a window of its own:
// min, max and mean of each of the page's series in the range, the events
// of counters, and what the page's state strip held, in the tables of the
// detail pages (ProcessTable), and with the source's energy what a frame
// cost: joules per frame of the GPU, the CPU package and both, and the
// frames per joule (fps per watt); the series that are powers (with an
// EnergyCounter) also with their energy in the range. Its band stays on the page while it is
// open; several can be open at once, from several pages, each with its own
// number and colour.
//
// The range is relative to now by default ("−2:00 min … −30 s"), so the
// summary follows the data; pinned, it holds its times of day and its band
// moves left with the data. The pencil edits the range exactly.
//
// An ordinary top-level window with the page's window as parent, not a
// tool window: KWin hides the tool windows of an application without the
// focus, so they would vanish while a game runs.
class RangeWindow : public QWidget
{
public:
    // oldest and newest: ages (s) before the source chart's now. source
    // must outlive the window, as the page does.
    RangeWindow(const RangeSource *source, double oldest, double newest, QWidget *parent);
    ~RangeWindow() override;

    int number() const { return m_number; }
    bool isPinned() const { return m_pinned; }
    // The range now, as ages (s) before the source chart's now.
    double oldest() const;
    double newest() const;
    RangeMark mark() const;

    // Sets the range (ages before now). False with the reason in error
    // where it cannot be summarized (see checkRange()).
    bool setRange(double oldest, double newest, QString *error = nullptr);
    void setPinned(bool pinned);
    // Called when the range or its band changes, e.g. to redraw marks.
    void onChange(std::function<void()> f) { m_onChange = std::move(f); }

    // Updates the summary; a timer calls it while the window is open.
    void refresh();

    // The smallest number no open window has.
    static int nextNumber();

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    int64_t now() const;
    double history() const;
    void startEdit();
    void applyEdit();
    void cancelEdit();
    void showRange();
    void build();

    const RangeSource *m_source;
    int m_number;
    bool m_pinned = false;
    double m_oldest, m_newest;      // relative
    int64_t m_start = 0, m_end = 0; // pinned: CLOCK_MONOTONIC ns
    std::function<void()> m_onChange;

    QLabel *m_badge;
    QLabel *m_range;
    QToolButton *m_edit;
    QToolButton *m_pin;
    QWidget *m_editRow;
    QLineEdit *m_from;
    QLineEdit *m_to;
    QLabel *m_error;
    // One table per group of series, as on the detail pages; per table
    // the indices of its series.
    std::vector<std::pair<ProcessTable *, std::vector<size_t>>> m_tables;
    ProcessTable *m_states = nullptr;
    // The energy of the series that are powers, by index.
    ProcessTable *m_powers = nullptr;
    std::vector<size_t> m_powerSeries;
    ProcessTable *m_energy = nullptr;
    QLabel *m_energyHint = nullptr;
    QTimer *m_timer;

    static std::vector<RangeWindow *> s_open;
};
