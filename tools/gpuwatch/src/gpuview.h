// SPDX-License-Identifier: MIT
#pragma once

#include <QWidget>
#include <QIcon>
#include <QHash>
#include <QPalette>
#include <QImage>
#include <QPixmap>
#include <QPointer>

#include <deque>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

#include "activity.h"
#include "bottleneck.h"
#include "detailview.h"
#include "mainwindow.h"
#include "recorder.h"
#include "efficiency.h"
#include "ema.h"
#include "gpudevices.h"
#include "gpuquantity.h"
#include "gpusensors.h"
#include "hwmon.h"
#include "memstats.h"
#include "nvml.h"
#include "pagerefresh.h"
#include "pcilink.h"
#include "proccounters.h"
#include "pressure.h"
#include "settingsundo.h"
#include "systemfans.h"
#include "theme.h"
#include "threadcpu.h"
#include "wallclock.h"

class FrameClient;
class FrameClients;
class GpuChannel;
class KpiTile;
class RunHistogram;
class LatencyHistogram;
class SizeHistogram;
class VidmemMapWidget;
class MainWindow;
class QComboBox;
class StateStrip;
class EmblemButton;
class HeaderBadges;
class KeepAbove;
class QActionGroup;
class QStackedWidget;
class Sidebar;
class QGridLayout;
class QLabel;
class ProcessTable;
class NvmlWorker;
class QTimer;
class QToolButton;
class SensorCard;
class SeriesStore;
class StatusLeds;
class StatusSources;
class WindowButton;
class WindowFrame;

// The colour scheme's icons of the header's button (0 automatic, 1 light,
// 2 dark), in a colour.
QIcon schemeIcon(int scheme, const QColor &color, qreal dpr);

// What gpuwatch shows of one GPU, with the CPU and the system beside
// it: the header, the sidebar with the overview and the pages, and the
// status bar. It shows what the window's Recorder records.
class GpuView : public QWidget
{
    Q_OBJECT

public:
    GpuView(MainWindow &window, GpuChannel &channel, QWidget *parent = nullptr);
    ~GpuView() override;

    GpuChannel &channel() const { return *m_channel; }
    // Takes in the Recorder's sample taken at now_ns.
    void sample(int64_t now_ns);
    // NVML opened for a GPU, or one of its samples; for this view's only.
    void nvmlOpened(GpuChannel &channel, const QString &name);
    void nvmlSampled(GpuChannel &channel, const NvmlSample &sample);
    // The window was maximised, went fullscreen, or back.
    void windowStateChanged();
    // The header's areas that move the window.
    std::vector<QWidget *> dragAreas() const;
    // gpuwatch-sensors.conf: the names and visibility of the system's fans.
    static QString sensorsConfigFile();
    // Only the shown view redraws; the others keep taking samples.
    void setActive(bool active);
    // Shown in place of from: its redraw rate, header toggles and page.
    void takeOver(const GpuView &from);
    // Another view chose the colour scheme (0 automatic, 1 light, 2 dark).
    void followScheme(int scheme);
    // The alarms of this view's GPU alone, for the status bar of the view
    // shown while this one is not: hot, power delivery, PCIe link.
    enum GpuAlarm { GpuHot, GpuPower, GpuPcie, kGpuAlarms };
    Activity::Level gpuAlarmLevel(GpuAlarm alarm, int64_t now) const { return m_gpuAlarms[alarm].level(now); }
    // A short name of the GPU for those: "GPU 0", "iGPU", the bus.
    QString gpuTag() const;

protected:
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    // A driver counter file of the Recorder, with its card and LED.
    struct CounterSource
    {
        const DriverCounters::Counter *counter = nullptr;
        QString name;
        SensorCard *card = nullptr;
        int led = -1;
    };
    struct ReasonLed
    {
        uint64_t bit;
        QString name;
        QString description;
        const Activity *activity = nullptr;    // the shown GPU's
        int led = -1;
        SeriesStore *store = nullptr;   // 0/1 per sample, for the strips
        Category color = Category::GpuClock;
    };

    SeriesStore *newStore();
    SensorCard *addCard(const QString &title, const QString &source, Category color);
    // The shown GPU's sensors (null without), whether it has a quantity,
    // and its latest value (NaN if not).
    const GpuSensors *gpuSensors() const;
    bool hasGpu(GpuQuantity quantity) const;
    double gpuValue(GpuQuantity quantity) const;
    void buildCards();
    void redraw();
    void updateStatus();
    void setRedrawRate(int hz);
    void updateFullScreenButton();
    void buildGpuChoice();
    void updateDeviceLabel();
    enum class ColorScheme { Auto, Light, Dark };
    void setColorScheme(ColorScheme scheme);
    // The application palette for the scheme: our own for Light and Dark,
    // the platform's for Auto.
    void applySchemePalette();
    void updateThemeButton();
    void updatePauseIcon();
    void updatePinButton();
    QToolButton *m_pin = nullptr;
    // The sidebar: "auto" (collapsed in a narrow window) or "expanded",
    // set by the header's emblem or the Settings page.
    void setSidebarMode(const QString &mode);
    void applySidebarMode();
    void updateSidebarButton();
    QString m_sidebarMode = QStringLiteral("auto");
    // The corner ornament in the colour of the GPU's vendor, and the line
    // under the header that runs out from it; off by the Settings page.
    void setOrnament(bool on);
public:
    // Scales the original now (again if the device pixel ratio changed),
    // so a switch to this view shows it without a pause.
    void prepareOrnament();
private:
    bool m_ornament = true;
    QImage m_ornamentImage;     // the original; null for a GPU of no known vendor
    QPixmap m_ornamentScaled;   // at its height and the device pixel ratio
    static constexpr int kOrnamentHeight = 280;    // logical px, whatever the window's size
    // The ornament frosted for the cards and charts over it (paintGlass()),
    // blurred over kGlassBlur logical px; how strongly it shows through.
    QPixmap m_glass;
    static constexpr int kGlassBlur = 40;
    static constexpr double kGlassDark = 0.3;
    static constexpr double kGlassLight = 0.2;
    void applyGlass();
    // After a switch from another GPU's view: its ornament and colour fade
    // into this one's over kCrossfadeMs.
    static constexpr int kCrossfadeMs = 500;
    QPixmap m_fadeFrom;
    QColor m_fadeFromColor;
    QColor m_fadeFromAccent;
    int64_t m_fadeStart = 0;
    QTimer *m_fadeTimer = nullptr;
    // How far the crossfade is, 0..1; 1 without one.
    double crossfade() const;
    // The vendor's slight cast over the background and the cards' frames.
    QColor tintColor() const;
    void applyTint();
    QColor m_vendorColor;
    QColor m_vendorAccent;      // a lighter neighbour, in the line under the header
    EmblemButton *m_sidebarButton = nullptr;
    KeepAbove *m_keepAbove = nullptr;
    QIcon tinted(const QIcon &icon, bool checkable = false) const;
    void updateMinimumWidth();
    void addNvmlCards();
    // The Fans card: the GPU's fans from NVML and the system's from hwmon,
    // once it is known whether NVML has any.
    void addFansCard();
    // The GPU's fans' figures on the Fans card, in %.
    void showGpuFans(const std::vector<double> &percent, int64_t now);
    void sampleSystemFans(int64_t now);
    void showSystemFan(size_t fan);
    void sampleCpu(int64_t now);
    // Memory: the card (video memory and RAM used) and its page with the
    // page cache, writeback, free, swap, refaults, pressure and faults,
    // one quantity per chart, and health tiles for fragmentation.
    void sampleMemory(int64_t now);
    QWidget *buildMemoryPage(DetailView *detail);
    // The Video page: the detail view with the processes on the video
    // engines left of its table.
    QWidget *buildVideoPage(DetailView *detail);
    void updateVideoClients();
    // The Driver events page: each counter of the files left of its
    // table, with its total, its events of the last 10 s and its last hit.
    QWidget *buildDriverEventsPage(DetailView *detail);
    void updateDriverEvents(int64_t now);
    struct EventTable
    {
        const DriverCounters::Counter *counter = nullptr;
        ProcessTable *table = nullptr;
        QLabel *idle = nullptr;     // the counters at 0
    };
    std::vector<EventTable> m_eventTables;
    WallClock m_eventClock;         // for their "Last hit"
    void updateNvmlVideoClients();
    // Shows a card while what it shows is active and for half a minute
    // after; seenNs keeps when it last was (Video, Audio).
    void showWhileActive(SensorCard *card, int64_t &seenNs, bool active, int64_t now);
    // NVIDIA: the Video card from NVML's NVDEC and NVENC.
    void addNvmlVideoCard();
    // The compositors among the user's processes that gpuwatch may not
    // read ("kwin_wayland"): clients for sure, and missing from the
    // GPU's memory and engine values. Empty if there are none.
    QString uncountedClients() const;
    SensorCard *m_memoryCard = nullptr;
    // The video engines: shown while they work; when they last did.
    SensorCard *m_videoCard = nullptr;
    ProcessTable *m_videoClients = nullptr;
    QLabel *m_videoUncounted = nullptr;
    int64_t m_videoSeenNs = 0;
    // PipeWire's audio graph: shown while a driver cycles; the page lists
    // the drivers and their nodes left of its table.
    SensorCard *m_audioCard = nullptr;
    ProcessTable *m_audioNodes = nullptr;
    QLabel *m_audioStatus = nullptr;
    int64_t m_audioSeenNs = 0;
    QWidget *buildAudioPage(DetailView *detail);
    void updateAudioNodes();
    // The rows at the end of every page's state strip: the xruns of
    // PipeWire's graph, a part per node that had one (m_xrunParts, which
    // grows with AudioChannel::xrunSources()).
    std::vector<StateStrip::Row> commonStripRows();
    // The rows of the video memory map (ogkm series): how split the free
    // VRAM is, and with failures the allocations that fragmentation
    // refused; none without the driver's files.
    std::vector<StateStrip::Row> vramRows(bool failures);
    // The Memory page's free blocks by size, from the buddy allocator.
    void updateBuddyHistogram();
    void addStrip(DetailView *detail, std::vector<StateStrip::Row> rows);
    void syncXrunParts();
    // The Bottleneck page's note of the xruns of the last 10 s.
    QLabel *m_xrunNote = nullptr;
    void updateXrunNote();
    std::vector<StateStrip::Part> m_xrunParts;
    SeriesStore *m_vramStore = nullptr;
    std::vector<SensorCard *> m_memoryRefCards;     // hidden sources of the page's references
    std::vector<KpiTile *> m_memoryTiles;           // fragmentation, compaction, THP, refaults, pressure
    KpiTile *m_sysmemTile = nullptr;                // the NVIDIA driver's sysmem, with the ogkm series
    SizeHistogram *m_buddyHistogram = nullptr;      // free blocks by size, from /proc/buddyinfo
    // The overview's cards in their order, in two columns, three on a wide
    // window.
    void relayoutGrid();
    int gridColumns() const;
    class QScrollArea *m_overviewScroll = nullptr;
    int m_gridColumns = 2;
    // Clocks in GHz, GPU and CPU on one axis; the CPU's share of busy time.
    SeriesStore *m_gpuClockGhz = nullptr, *m_cpuClockGhz = nullptr;
    // The value slot of the RAM on the Memory card: 1 beside the VRAM, else 0.
    int m_ramSlot = 1;
    // The CPU page: temperature and clock, power, fans and throttling.
    void buildCpuPage();
    SensorCard *m_cpuPageCard = nullptr, *m_cpuPowerCard = nullptr, *m_cpuCoreCard = nullptr,
               *m_cpuMeanCard = nullptr;
    DetailView *m_cpuDetail = nullptr;
    int m_cpuThermLed = -1;         // the package or a core throttled
    int m_cpuPowerLed = -1;         // the package at its power limit
    int m_fanStopLed = -1;
    // The average text of a card: mean of its first store (gauges) or the
    // summed rates of all its stores (counters).
    void setAverageSource(SensorCard *card, std::vector<const SeriesStore *> stores, QString unit,
                          int decimals, bool counter);
    void updateAverages(int64_t now);
    // A displayed number, smoothed over about a second; charts, averages
    // and statistics use the raw values.
    double smooth(const char *key, double value, int64_t t_ns);
    void buildLeds();
    // The detail pages and their sidebar entries, once it is known which
    // cards there are (after NVML opened or failed).
    void buildDetails();
    void showPage(int page);
    void refreshLeds(int64_t now);
    // The state LEDs under the sidebar entries, and alarm pills in the
    // status bar that show only while something is critical.
    void buildSidebarStatus(const std::function<int(const QString &)> &pageOf);
    void updateAlarms(int64_t now);
    Activity::Level ledLevel(int led, int64_t now) const;
    const Activity *ledActivity(int led) const;
    struct SidebarLed
    {
        int entry, item;
        int led = -1;           // an LED of m_leds
        Activity *activity = nullptr;   // else this
        bool rare = false;      // shown once it was on: never seen on GeForce cards
        int priority = 0;       // statusfit::kRoutine or kCritical
    };
    std::vector<SidebarLed> m_sidebarLeds;
    enum Alarm { Hot, Fan, PowerAlarm, PcieDowngrade, VramFail, Xid, kAlarms };
    StatusLeds *m_alarms = nullptr;
    Activity m_alarmActivity[kAlarms];
    Activity m_gpuAlarms[kGpuAlarms];
    // Alarms of the GPUs not shown, an LED each after the own ones.
    struct BackgroundAlarm
    {
        GpuView *view;
        GpuAlarm alarm;
        int led;
    };
    std::vector<BackgroundAlarm> m_backgroundAlarms;
    void addBackgroundAlarms();
    Activity m_layerActivity;
    QString ledToolTip(int item) const;
    QString amdReasonText(uint64_t bit) const;

    // Frames of Vulkan clients, from the gpuwatch layer: the card, the
    // detail page with the client choice, and the views of the chosen
    // client's series, which the charts and the page show.
    void buildFrames();
    void sampleFrames(int64_t now);
    void updateClients();
    void selectClient(const FrameClient *client);
    // Holds the charts of the Frames and Bottleneck pages at a time (the
    // end of the chosen client), 0 lets them go on.
    void freezeFrames(int64_t at);
    void updateKpis(const FrameClient *client, int64_t now);
    // The GPU clock series of the Clocks card, if there is one.
    const SeriesStore *gpuClockStore() const;
    const FrameClient *selectedClient() const;
    // The frames, recorded once for all views.
    FrameRecorder *m_frameRecorder = nullptr;
    FrameClients *m_frames = nullptr;
    // The chosen client changed (see FrameRecorder::selection()).
    uint64_t m_selection = 0;
    void clientChanged();
    SensorCard *m_framesCard = nullptr;
    SensorCard *m_cpuCard = nullptr;    // not on the overview: a reference
    SensorCard *m_fpsCard = nullptr;    // the same
    // Joules per frame over 10 s, of the GPU, the CPU package and both;
    // the card a reference of the Frames page, null without any power.
    EnergyPerFrameSeries m_energyPerFrame{10'000'000'000LL};  // kAverageWindow
    SensorCard *m_energyCard = nullptr;
    // The energy since the start of the GPU's board power and the CPU
    // package, for the Power page.
    EnergyCounter m_gpuEnergy, m_cpuEnergy;
    const SeriesStore *gpuPowerStore() const;
    void addEnergyPerFrame(DetailView *page);
    const SeriesStore *cpuPowerStore() const;
    // The Frames page's card: frame time and GPU time, where the overview's
    // Frames card shows the frame rate and frame time.
    SensorCard *m_framesPageCard = nullptr;
    // The VRAM map page (ogkm series): its hidden card for the detail
    // view, the map, the histogram of free runs and its figures.
    void buildVramMapPage();
    void sampleVramMap(int64_t now);
    SensorCard *m_vramMapCard = nullptr;
    VidmemMapWidget *m_vramMap = nullptr;
    RunHistogram *m_runHistogram = nullptr;
    LatencyHistogram *m_latencyHistogram = nullptr;     // with pma_latency
    std::vector<KpiTile *> m_vramMapTiles;      // free, largest run, 2 MiB blocks, runs, failures
    QWidget *m_vramMapPage = nullptr;
    const SeriesStore *m_gpuView = nullptr;   // GPU time per frame, ms
    const SeriesStore *m_fpsView = nullptr;
    const SeriesStore *m_frameTimeView = nullptr;
    // CPU of the chosen client's threads: the busiest one in % of a core,
    // the whole process in cores; restarted when the choice changes.
    const SeriesStore *m_busiestView = nullptr;
    const SeriesStore *m_processCpuView = nullptr;
    QWidget *m_framesPage = nullptr;
    // The application choice, one box on the Frames and one on the
    // Bottleneck page, kept in step.
    std::vector<QComboBox *> m_clientBoxes;
    QComboBox *newClientBox(QWidget *parent);
    // "Output: DP-1, 2560×1440 at 165 Hz, VRR on (why that one)", or why
    // the output an application presents on is not known.
    QString outputText(const FrameClient &client) const;
    // Figures above the chart: 1 % and 0.1 % low, slowest frame, GPU time,
    // GPU max, busiest thread, application CPU, waiting for images.
    enum Kpi { Low1, Low01, Slowest, GpuTime, GpuMax, Busiest, ProcessCpu, Waiting };
    std::vector<KpiTile *> m_kpis;
    QStackedWidget *m_framesStack = nullptr;
    class NoteCard *m_framesNote = nullptr, *m_bottleneckNote = nullptr;

    // What limits the frames, per sample over the last second, and the
    // verdict shown: the most frequent of the last 2 s.
    void buildBottleneckPage();
    void updateBottleneck(const FrameClient *client, int64_t now);
    // The notes of the Frames and Bottleneck pages without an application.
    void updateNotes();

    // Optimize (experimental): the findings of the chosen application with
    // options for its settings, live over the last minute or as a summary
    // of the recorded quarter hour.
    void buildOptimizePage();
    void updateOptimize(const FrameClient *client, int64_t now);
    int m_optimizePageIndex = -1;
    QWidget *m_optimizeScroll = nullptr;
    QLabel *m_optimizeHead = nullptr;
    QLabel *m_optimizeText = nullptr;
    class QToolButton *m_optimizeLive = nullptr, *m_optimizeSummary = nullptr;
    // Live or summary as chosen; -1: live while the application presents,
    // the summary once it ended.
    int m_optimizeMode = -1;
    int64_t m_optimizeDrawnNs = 0;
    uint64_t m_optimizeSelection = ~0ULL;
    std::set<std::string> m_optimizeExpanded;   // see optimizetext::Input
    int bottleneckPage() const { return m_bottleneckPageIndex; }
    int m_bottleneckPageIndex = -1;
    QWidget *m_bottleneckPage = nullptr;
    QWidget *m_bottleneckScroll = nullptr;
    // When the page draws; once after the choice changed, also for a
    // client without frames.
    PageRefresh m_bottleneckRefresh;
    bool m_framesFrozen = false;       // the chosen run has ended
    QStackedWidget *m_bottleneckStack = nullptr;
    QLabel *m_verdict = nullptr;
    class ElidedLabel *m_verdictRule = nullptr;
    QLabel *m_verdictDot = nullptr;     // in the colour of the verdict bar
    StateStrip *m_verdictStrip = nullptr;
    SensorCard *m_gpuShareCard = nullptr;
    SensorCard *m_waitCard = nullptr;
    ProcessTable *m_threadTable = nullptr;             // name, TID, core, CPU, delay, faults, I/O wait, note
    class Crosshair *m_bottleneckCrosshair = nullptr;
    std::map<int, Glow> m_threadGlow;                  // red rows, by tid
    static constexpr size_t kTableRows = 5;
    const SeriesStore *m_gpuShareView = nullptr;      // % of the frame time
    const SeriesStore *m_waitShareView = nullptr;     // % of the frame time
    const SeriesStore *m_delayView = nullptr;         // run delay of the busiest thread, %
    // Per verdict 0/1 each sample, in the order of bottleneck::Verdict from
    // Cap on; a bucket's mean is that verdict's share of its time.
    const SeriesStore *m_verdictViews[7] = {};
    // The I/O or memory stall, %: of the cgroup where it is visible.
    const SeriesStore *m_stallView = nullptr;
    std::vector<class ClickBadge *> m_badgeWidgets;
    DetailView *m_framesDetail = nullptr;
    QStringList m_clientItems;

    MainWindow &m_window;
    const MainWindow::Options &m_options;
    // The GPUs of the system and a channel for each gpuwatch can read,
    // all recorded whether shown or not (with --hwmon only that one). The
    // shown GPU's channel is without sensors if it has no source gpuwatch
    // can read (m_gpuProblem says why), and empty without a GPU.
    std::vector<GpuDevice> m_gpus;
    Recorder *m_recorder;
    GpuDevice m_gpuDevice;
    GpuChannel *m_channel = nullptr;
    QString m_gpuProblem, m_gpuPowerProblem;
    std::vector<std::unique_ptr<SeriesStore>> m_stores;
    std::vector<CounterSource> m_counters;
    std::vector<SensorCard *> m_cards;
    std::vector<std::function<void()>> m_valueUpdaters;

    QGridLayout *m_grid = nullptr;
    QWidget *m_header = nullptr;
    Sidebar *m_sidebar = nullptr;
    QStackedWidget *m_pages = nullptr;
    std::vector<DetailView *> m_details;     // in the order built
    // A page built, added to the stack and the sidebar in their order by
    // placePages() (pageorder).
    struct BuiltPage
    {
        QString name;
        QWidget *widget = nullptr;
        Category category = Category::GpuClock;
        DetailView *detail = nullptr;   // a detail page's
    };
    std::vector<BuiltPage> m_builtPages;
    void queuePage(const QString &name, QWidget *widget, Category category, DetailView *detail = nullptr);
    void placePages();
    std::map<int, DetailView *> m_pageDetails;
    DetailView *detailOn(int page) const;
    bool m_detailsBuilt = false;
    QTimer *m_redrawTimer = nullptr;
    QTimer *m_statusTimer = nullptr;
    QToolButton *m_rateButton = nullptr;
    QActionGroup *m_rateActions = nullptr;
    QLabel *m_device = nullptr;
    // The GPU choice in place of m_device, where there are several GPUs.
    QComboBox *m_gpuChoice = nullptr;
    QString m_gpuName, m_driverVersion, m_vbios;
    int m_gpuMinor = -1;
    QToolButton *m_fullScreen = nullptr;
    QToolButton *m_themeButton = nullptr;
    // Client-side decorations: the header is the title bar.
    bool m_clientDecorations = false;
    WindowButton *m_maximize = nullptr;
    // Saves the current page as PNG (asking where if ask), copies it to
    // the clipboard and says so in the status bar.
    void takeScreenshot(bool ask);
    QToolButton *m_shotButton = nullptr;
    QLabel *m_shotLabel = nullptr;
    QTimer *m_shotTimer = nullptr;
    QToolButton *m_pause = nullptr;
    ColorScheme m_scheme = ColorScheme::Auto;
    QWidget *m_status = nullptr;
    StatusSources *m_sources = nullptr;
    // Narrow status bar: sources as LEDs alone and the self CPU text short,
    // before the reason LEDs lose their labels.
    void updateStatusLayout();
    bool m_compactStatus = false;
    double m_selfShare = 0.0 / 0.0;
    void updateSelfText();
    QLabel *m_self = nullptr;
    StatusLeds *m_leds = nullptr;
    std::vector<ReasonLed> m_reasonLeds;
    HeaderBadges *m_badges = nullptr;
    int m_pstateBadge = -1;
    int m_linkBadge = -1;
    int m_pstate = -1;
    SensorCard *m_pcieCard = nullptr;
    SensorCard *m_fanCard = nullptr;
    // The system's fans and the board's temperatures: a store each from
    // the start, a series once shown.
    std::vector<bool> m_systemFanShown;
    qsizetype m_systemFansVisible = -1;    // fans visible at the last sample
    std::vector<Category> m_systemFanColors;    // of their lines, once shown
    bool m_systemFanThird = false;              // the third large value is a system fan's
    SensorCard *m_tempsRefCard = nullptr;
    // The cooling figures (coolingview.cpp, experimental): the shown GPU's
    // index in the Recorder (-1 if none), the Temperature page's rows of
    // them, its reference charts from hidden cards, and whether they show
    // (with an intake sensor chosen).
    int coolingGpu() const;
    std::vector<DetailView::Series> coolingSeries() const;
    QString coolingGroup() const;
    void addCoolingReferences(DetailView *temperature);
    void updateCoolingShown();
    std::vector<SensorCard *> m_coolingCards;
    // Every line of a chart has a figure: warns about cards that don't.
    void checkHeadValues() const;
    // The settings files, edited outside gpuwatch, apply live: watched
    // with their directory (editors save by renaming), read again 300 ms
    // after the last change; only what differs is applied, so gpuwatch's
    // own writes end there.
    void watchConfig();
    void reloadConfig();
    class QFileSystemWatcher *m_configWatcher = nullptr;
    QTimer *m_configTimer = nullptr;
    QToolButton *m_smoothButton = nullptr;
    QByteArray m_sensorsConfig;
    // The Settings page (settingspage.cpp): one scrolling page of headed
    // sections, each change written and applied at once; the header's
    // buttons and the page follow each other. A setting that applies
    // later has a hint next to it until it does. Until the page is left,
    // a changed field can go back to its value when the page was entered.
    QWidget *buildSettingsPage();
    // The fields anew from what runs and the files.
    void syncSettingsPage();
    void settingsPageShown(bool shown);
    // The page's fields by key ("app/rate", "sensors/fan.nct6798.fan2",
    // "cooling/intake", "layer/blacklist"): from what runs or from the
    // files.
    SettingsUndo::Values settingsValues(bool files) const;
    // Writes a field's value, applying it (runtime) or in the file alone.
    void writeSetting(const std::string &key, const std::string &value, bool runtime);
    // The user changed a field on the page.
    void editSetting(const std::string &key, const std::string &value);
    // The files changed outside while the page is open.
    void mergeOutsideSettings();
    // A control with its revert button, registered as a field.
    QWidget *settingsField(const std::string &key, QWidget *control, std::function<void(const std::string &)> show,
                           std::function<QString(const std::string &)> describe);
    struct SettingsField
    {
        std::string key;
        std::function<void(const std::string &)> show;
        std::function<QString(const std::string &)> describe;
        QPointer<QToolButton> revert;
    };
    std::vector<SettingsField> m_settingsFields;
    SettingsUndo m_undo;
    SettingsUndo::Values m_settingsNow;     // as last shown
    class QPushButton *m_revertAll = nullptr;
    void rebuildSensorSettings();
    void updateSensorSettingValues();
    void updateLayerStatus();
    // The page's coloured texts again after a palette change.
    void retintSettings();
    class QLabel *makeHint(QWidget *parent);
    // Shows the page with a section ("appearance", "sensors", "cooling",
    // "layer", "power") at the top.
    void showSettings(const QString &section);
    QString layerConfigPath() const;
    // Why the CPU power is disabled (a RAPL zone gpuwatch can't read),
    // for the page, the Power card and the status bar; empty otherwise.
    QString raplHint() const;
    int m_settingsPage = -1;
    class QScrollArea *m_settingsScroll = nullptr;
    QHash<QString, QWidget *> m_settingsSections;
    QLabel *m_frameHint = nullptr, *m_layerStatus = nullptr, *m_blacklistHint = nullptr, *m_raplStatus = nullptr;
    class QVBoxLayout *m_sensorRows = nullptr;
    // The form's rows: left parts right-aligned before a common anchor,
    // right parts after it; the anchor in the middle where they fit.
    QWidget *formRow(QWidget *parent, QWidget *left, QWidget *right, bool top = false);
    void layoutSettingsForm();
    // Exclusive buttons side by side for a field's values; index maps a
    // value to its button where that is not the plain match. While the
    // value is Auto (the option of the empty value), the buttons other
    // than the one pick gives (-1: none) are dimmed.
    struct Segment
    {
        std::string value;
        QString text;
        const char *icon;       // of the icon theme, or null for the text
        QString tip;
    };
    QWidget *segments(QWidget *parent, const std::string &key, const std::vector<Segment> &options,
                      std::function<int(const std::string &)> index = {}, std::function<int()> pick = {});
    void pickSegment(const std::string &key, const std::string &value);
    std::vector<std::pair<QPointer<QWidget>, QPointer<QWidget>>> m_formLefts;     // box, content
    std::vector<QPointer<QWidget>> m_formRights;
    QWidget *m_settingsBlock = nullptr;
    class QSpacerItem *m_settingsIndent = nullptr;
    std::vector<QLabel *> m_sensorValues;
    bool m_sensorValuesShown = false;
    class QListWidget *m_blacklist = nullptr;
    // The Cooling section (coolingsettings.cpp): the intake air sensor,
    // its choices with their current readings, and the section's note.
    QWidget *intakeField(QWidget *parent);
    void updateIntakeChoices();
    QString coolingNote() const;
    QComboBox *m_intakeBox = nullptr;
    QLabel *m_coolingNote = nullptr;
    std::set<int> m_blacklistStale;     // clients running when the list changed
    struct AverageSource
    {
        SensorCard *card = nullptr;
        std::vector<const SeriesStore *> stores;
        QString unit;
        int decimals = 0;
        bool counter = false;
        const SeriesStore *second = nullptr;    // shown as second value
        double scale = 1.0;     // stored value * scale = shown value
        // More for the values' tooltips (0: first, 1: second), e.g. the
        // series the chart has no key for.
        std::function<QString(int)> extra;
    };
    std::vector<AverageSource> m_averages;
    // The 10 s average lines in the charts, set on the Settings page.
    void setShowAverage(bool on);
    bool m_showAverage = true;
    bool m_paused = false;
    bool m_active = true;
    int redrawRate() const;
    // The name of a page as in the sidebar, and the page of a name (-1 if
    // there is none).
    QString pageName(int page) const;
    int pageNamed(const QString &name) const;
    std::map<std::string, Ema> m_ema;
    int64_t m_sampleNs = 0;     // time of the hwmon sample being shown
    int64_t m_lastCpuNs = 0;
    int64_t m_lastWallNs = 0;
};
