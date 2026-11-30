// SPDX-License-Identifier: MIT
#pragma once

#include <QMainWindow>
#include <QIcon>
#include <QHash>
#include <QPalette>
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
#include "cpusensors.h"
#include "ema.h"
#include "gpudevices.h"
#include "gpuquantity.h"
#include "gpusensors.h"
#include "hwmon.h"
#include "memstats.h"
#include "nvml.h"
#include "pcilink.h"
#include "proccounters.h"
#include "pressure.h"
#include "settingsundo.h"
#include "systemfans.h"
#include "theme.h"
#include "threadcpu.h"

class DetailView;
class FrameClient;
class FrameClients;
class GpuChannel;
class KpiTile;
class QComboBox;
class StateStrip;
class HeaderBadges;
class KeepAbove;
class QActionGroup;
class QStackedWidget;
class Sidebar;
class QGridLayout;
class QLabel;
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

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    struct Options
    {
        std::string hwmonDir;   // empty: first hwmon device named "nvidia"
        std::string procDir = "/proc/driver/nvidia";
        QString page;           // sidebar name of the start page
        bool serverDecorations = false;     // force the window manager's frame
    };

    explicit MainWindow(const Options &options, QWidget *parent = nullptr);
    ~MainWindow() override;

protected:
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct CounterSource
    {
        std::string path;
        QString name;
        CounterSnapshot last;
        bool haveLast = false;
        bool ok = false;
        SeriesStore *store = nullptr;
        SensorCard *card = nullptr;
        Activity activity;  // counter increased
        int led = -1;
    };
    struct ReasonLed
    {
        uint64_t bit;
        QString name;
        QString description;
        Activity activity;
        int led = -1;
        SeriesStore *store = nullptr;   // 0/1 per sample, for the strips
        Category color = Category::Clock;
    };

    SeriesStore *newStore();
    SensorCard *addCard(const QString &title, const QString &source, Category color);
    // The shown GPU's sensors (null without), whether it has a quantity,
    // and its latest value (NaN if not).
    const GpuSensors *gpuSensors() const;
    bool hasGpu(GpuQuantity quantity) const;
    double gpuValue(GpuQuantity quantity) const;
    void buildCards();
    void sample();
    void redraw();
    void updateStatus();
    void setRedrawRate(int hz);
    void startNvml();
    void updateFullScreenButton();
    void openGpu();
    void buildGpuChoice();
    void switchGpu(const QString &pci);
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
    KeepAbove *m_keepAbove = nullptr;
    QIcon tinted(const QIcon &icon, bool checkable = false) const;
    void updateMinimumWidth();
    void nvmlSampled(const NvmlSample &sample);
    void addNvmlCards(int fans);
    // The Fans card: the GPU's fans from NVML and the system's from hwmon,
    // once it is known whether NVML has any.
    void addFansCard();
    void sampleSystemFans(int64_t now);
    void showSystemFan(size_t fan);
    void sampleCpu(int64_t now);
    // Memory: the card (video memory and RAM used) and its page with the
    // page cache, writeback, free, swap, refaults, pressure and faults,
    // one quantity per chart, and health tiles for fragmentation.
    void sampleMemory(int64_t now);
    QWidget *buildMemoryPage(DetailView *detail);
    SensorCard *m_memoryCard = nullptr;
    SeriesStore *m_vramStore = nullptr, *m_ramStore = nullptr, *m_cacheStore = nullptr, *m_dirtyStore = nullptr;
    SeriesStore *m_freeStore = nullptr, *m_swapStore = nullptr, *m_refaultStore = nullptr, *m_memPsiStore = nullptr;
    SeriesStore *m_majorStore = nullptr, *m_fragStore = nullptr, *m_compactStore = nullptr, *m_thpStore = nullptr;
    SeriesStore *m_vramTotalStore = nullptr, *m_ramTotalStore = nullptr, *m_availStore = nullptr;
    SeriesStore *m_memPsiFullStore = nullptr;
    std::vector<SensorCard *> m_memoryRefCards;     // hidden sources of the page's references
    std::vector<KpiTile *> m_memoryTiles;           // fragmentation, compaction, THP, refaults, pressure
    memstats::MemInfo m_mem;
    memstats::VmStat m_lastVm;
    int64_t m_lastVmNs = 0;
    std::vector<uint64_t> m_buddy;
    PressureSource m_memoryPressure;
    // (time, swap used GiB, compact stalls, THP fallbacks), the last 10 s
    struct MemoryPoint
    {
        int64_t t;
        double swap;
        uint64_t compact, thp;
    };
    std::deque<MemoryPoint> m_memoryHistory;
    // The overview's cards in their order, in two columns, three on a wide
    // window.
    void relayoutGrid();
    int gridColumns() const;
    class QScrollArea *m_overviewScroll = nullptr;
    int m_gridColumns = 2;
    // Clocks in GHz, GPU and CPU on one axis; the CPU's share of busy time.
    SeriesStore *m_gpuClockGhz = nullptr, *m_cpuClockGhz = nullptr;
    SeriesStore *m_cpuBusyStore = nullptr;
    // The value slot of the RAM on the Memory card: 1 beside the VRAM, else 0.
    int m_ramSlot = 1;
    SystemCpu m_overviewCpu;
    // The CPU page: temperature and clock, power, fans and throttling.
    void buildCpuPage();
    SensorCard *m_cpuPageCard = nullptr, *m_cpuPowerCard = nullptr, *m_cpuCoreCard = nullptr;
    DetailView *m_cpuDetail = nullptr;
    Activity m_cpuThermActivity;    // the package or a core throttled
    int m_cpuThermLed = -1;
    Activity m_cpuPowerActivity;    // the package at its power limit
    int m_cpuPowerLed = -1;
    Activity m_fanStopActivity{5'000'000'000LL};  // a fan that turned stands while the CPU is warm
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
    Activity m_layerActivity;
    QString ledToolTip(int item) const;

    // Frames of Vulkan clients, from the gpuwatch layer: the card, the
    // detail page with the client choice, and the views of the chosen
    // client's series, which the charts and the page show.
    void buildFrames();
    void sampleFrames(int64_t now);
    void updateClients();
    void selectClient(const FrameClient *client);
    void restartCpu();
    // Holds the charts of the Frames and Bottleneck pages at a time (the
    // end of the chosen client), 0 lets them go on.
    void freezeFrames(int64_t at);
    void updateKpis(const FrameClient *client, int64_t now);
    // The GPU clock series of the Clocks card, if there is one.
    const SeriesStore *gpuClockStore() const;
    const FrameClient *selectedClient() const;
    std::unique_ptr<FrameClients> m_frames;
    SensorCard *m_framesCard = nullptr;
    SensorCard *m_cpuCard = nullptr;    // not on the overview: a reference
    SensorCard *m_fpsCard = nullptr;    // the same
    // The Frames page's card: frame time and GPU time, where the overview's
    // Frames card shows the frame rate and frame time.
    SensorCard *m_framesPageCard = nullptr;
    SeriesStore *m_gpuView = nullptr;   // GPU time per frame, ms
    SeriesStore *m_fpsView = nullptr;
    SeriesStore *m_frameTimeView = nullptr;
    // CPU of the chosen client's threads: the busiest one in % of a core,
    // the whole process in cores; restarted when the choice changes.
    SeriesStore *m_busiestView = nullptr;
    SeriesStore *m_processCpuView = nullptr;
    ThreadCpu m_threadCpu;
    ThreadCpu::Result m_cpu;
    QWidget *m_framesPage = nullptr;
    // The application choice, one box on the Frames and one on the
    // Bottleneck page, kept in step.
    std::vector<QComboBox *> m_clientBoxes;
    QComboBox *newClientBox(QWidget *parent);
    // Figures above the chart: 1 % and 0.1 % low, slowest frame, GPU time,
    // GPU max, busiest thread, application CPU, waiting for images.
    enum Kpi { Low1, Low01, Slowest, GpuTime, GpuMax, Busiest, ProcessCpu, Waiting };
    std::vector<KpiTile *> m_kpis;
    Glow m_kpiGlow[8];          // warnings fade back, per tile
    QStackedWidget *m_framesStack = nullptr;
    class NoteCard *m_framesNote = nullptr, *m_bottleneckNote = nullptr;

    // What limits the frames, per sample over the last second, and the
    // verdict shown: the most frequent of the last 2 s.
    void buildBottleneckPage();
    void updateBottleneck(const FrameClient *client, int64_t now);
    // The notes of the Frames and Bottleneck pages without an application.
    void updateNotes();
    int bottleneckPage() const { return int(m_details.size()) + 1; }
    QWidget *m_bottleneckPage = nullptr;
    // The page still shows the previous client: drawn once, also without
    // frames.
    bool m_bottleneckStale = false;
    QStackedWidget *m_bottleneckStack = nullptr;
    QLabel *m_verdict = nullptr;
    class ElidedLabel *m_verdictRule = nullptr;
    QLabel *m_verdictDot = nullptr;     // in the colour of the verdict bar
    StateStrip *m_verdictStrip = nullptr;
    SensorCard *m_gpuShareCard = nullptr;
    SensorCard *m_waitCard = nullptr;
    std::vector<std::vector<QLabel *>> m_threadRows;   // name, TID, core, CPU, delay, faults, I/O wait, note
    std::vector<QWidget *> m_rowTints;                  // behind the rows
    class Crosshair *m_bottleneckCrosshair = nullptr;
    ThreadRanking m_ranking;                           // the table's calm order
    std::map<int, Glow> m_threadGlow;                  // red rows, by tid
    QGridLayout *m_threadGrid = nullptr;             // the table, for hiding a column
    static constexpr size_t kTableRows = 5;
    SeriesStore *m_gpuShareView = nullptr;      // % of the frame time
    SeriesStore *m_waitShareView = nullptr;     // % of the frame time
    SeriesStore *m_delayView = nullptr;         // run delay of the busiest thread, %
    // Per verdict 0/1 each sample, in the order of bottleneck::Verdict from
    // Cap on; a bucket's mean is that verdict's share of its time.
    SeriesStore *m_verdictViews[7] = {};
    // I/O and memory pressure of the chosen application's cgroup and of
    // the system, and the stalls shown: the larger of I/O and memory, of
    // the cgroup where it is visible, in %.
    PressureSource m_ioCgroup, m_memoryCgroup, m_ioSystem, m_memorySystem;
    // Waits for a core: of the cgroup and of the system; and the system's
    // busy cores, to tell the application's own load from others'.
    PressureSource m_cpuCgroup, m_cpuSystem;
    SystemCpu m_systemCpu;
    SeriesStore *m_stallView = nullptr;
    std::deque<bottleneck::Result> m_verdicts;
    bottleneck::Result m_shownVerdict;
    // While the verdict is other load: the busiest other processes.
    ::ProcessCpu m_processCpu;
    std::vector<::ProcessCpu::Group> m_otherLoad;
    std::vector<class ClickBadge *> m_badgeWidgets;
    DetailView *m_framesDetail = nullptr;
    int m_clientPid = 0;
    uint64_t m_clientStart = 0;
    bool m_clientPicked = false;    // by the user, not just the newest
    QStringList m_clientItems;

    Options m_options;
    // The GPUs of the system, the one shown and its channel, without
    // sensors if it has no source gpuwatch can read (m_gpuProblem says
    // why); no channel without a GPU.
    std::vector<GpuDevice> m_gpus;
    GpuDevice m_gpuDevice;
    std::unique_ptr<GpuChannel> m_channel;
    QString m_gpuProblem, m_gpuPowerProblem;
    std::vector<std::unique_ptr<SeriesStore>> m_stores;
    std::vector<CounterSource> m_counters;
    std::vector<SensorCard *> m_cards;
    std::vector<std::function<void()>> m_valueUpdaters;

    QGridLayout *m_grid = nullptr;
    QWidget *m_header = nullptr;
    Sidebar *m_sidebar = nullptr;
    QStackedWidget *m_pages = nullptr;
    std::vector<DetailView *> m_details;     // page i + 1
    bool m_detailsBuilt = false;
    QTimer *m_sampleTimer = nullptr;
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
    WindowFrame *m_frame = nullptr;
    WindowButton *m_maximize = nullptr;
    void updateFrame();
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
    NvmlWorker *m_nvml = nullptr;
    enum class NvmlState { Starting, Ok, Unavailable } m_nvmlState = NvmlState::Starting;
    QString m_nvmlInfo;     // tooltip: what each query returned, or the error
    StatusLeds *m_leds = nullptr;
    std::vector<ReasonLed> m_reasonLeds;
    HeaderBadges *m_badges = nullptr;
    int m_pstateBadge = -1;
    int m_linkBadge = -1;
    int m_pstate = -1;
    SeriesStore *m_pstateStore = nullptr;
    SeriesStore *m_linkStore = nullptr;
    SensorCard *m_pcieCard = nullptr;
    SeriesStore *m_rxStore = nullptr;
    SeriesStore *m_txStore = nullptr;
    SensorCard *m_fanCard = nullptr;
    std::vector<SeriesStore *> m_fanStores;
    int m_nvmlFans = 0;
    // The system's fans: a store each from the start, a series once shown.
    std::unique_ptr<SystemFans> m_systemFans;
    std::vector<SeriesStore *> m_systemFanStores;
    std::vector<bool> m_systemFanShown;
    std::vector<double> m_systemFanRpm;
    std::vector<Category> m_systemFanColors;    // of their lines, once shown
    bool m_systemFanThird = false;              // the third large value is a system fan's
    // The board's temperatures (Super I/O), for the Fans page.
    std::unique_ptr<SystemTemps> m_systemTemps;
    std::vector<SeriesStore *> m_systemTempStores;
    std::vector<double> m_systemTempValues;
    SensorCard *m_tempsRefCard = nullptr;
    // Every line of a chart has a figure: warns about cards that don't.
    void checkHeadValues() const;
    // The settings files, edited outside gpuwatch, apply live: watched
    // with their directory (editors save by renaming), read again 300 ms
    // after the last change; only what differs is applied, so gpuwatch's
    // own writes end there.
    void watchConfig();
    void reloadConfig();
    QString sensorsConfigPath() const;
    class QFileSystemWatcher *m_configWatcher = nullptr;
    QTimer *m_configTimer = nullptr;
    QToolButton *m_smoothButton = nullptr, *m_averageButton = nullptr;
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
    // "layer/blacklist"): from what runs or from the files.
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
    // Shows the page with a section ("appearance", "sensors", "layer",
    // "power") at the top.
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
    // value to its button where that is not the plain match.
    struct Segment
    {
        std::string value;
        QString text;
        const char *icon;       // of the icon theme, or null for the text
        QString tip;
    };
    QWidget *segments(QWidget *parent, const std::string &key, const std::vector<Segment> &options,
                      std::function<int(const std::string &)> index = {});
    void pickSegment(const std::string &key, const std::string &value);
    std::vector<std::pair<QPointer<QWidget>, QPointer<QWidget>>> m_formLefts;     // box, content
    std::vector<QPointer<QWidget>> m_formRights;
    QWidget *m_settingsBlock = nullptr;
    class QSpacerItem *m_settingsIndent = nullptr;
    std::vector<QLabel *> m_sensorValues;
    bool m_sensorValuesShown = false;
    class QListWidget *m_blacklist = nullptr;
    std::set<int> m_blacklistStale;     // clients running when the list changed
    int m_fanTick = 0;
    // The CPU: package and hottest core temperature, mean and highest
    // clock, package power, and the share of time throttled (0..1).
    CpuSensors m_cpuSensors;
    CpuSensors::Sample m_cpuSample;
    SeriesStore *m_cpuTempStore = nullptr, *m_cpuCoreTempStore = nullptr;
    SeriesStore *m_cpuClockStore = nullptr, *m_cpuClockMaxStore = nullptr;
    SeriesStore *m_cpuPowerStore = nullptr;
    SeriesStore *m_cpuPackageThrottleStore = nullptr, *m_cpuCoreThrottleStore = nullptr;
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
    bool m_showAverage = true;
    std::string m_pciDir;
    PciLink m_link;
    bool m_haveLink = false;
    bool m_paused = false;
    std::map<std::string, Ema> m_ema;
    int64_t m_sampleNs = 0;     // time of the hwmon sample being shown
    int64_t m_lastCpuNs = 0;
    int64_t m_lastWallNs = 0;
};
