// SPDX-License-Identifier: MIT
#include "mainwindow.h"

#include "intelgpu.h"

#include <QActionGroup>
#include <QDateTime>
#include <QUrl>
#include <QFileInfo>
#include <QDir>
#include <QClipboard>
#include <QFile>
#include <QFileSystemWatcher>
#include <QStandardPaths>
#include <QFileDialog>
#include <QDesktopServices>
#include <QSettings>
#include <QGuiApplication>
#include <QPixmap>
#include <QPainterPath>
#include <QStyleHints>
#include <QApplication>
#include <QComboBox>
#include <QProcess>
#include <QStandardItemModel>
#include <QMenu>
#include <QMouseEvent>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <tuple>

#include "chartwidget.h"
#include "crosshair.h"
#include "detailview.h"
#include "frameclients.h"
#include "kpitiles.h"
#include "keepabove.h"
#include "gpuinfo.h"
#include "headerbadges.h"
#include "statestrip.h"
#include "nvmlworker.h"
#include "screenshot.h"
#include "sensorcard.h"
#include "sidebar.h"
#include "statusleds.h"
#include "windowframe.h"
#include "seriesstore.h"
#include "theme.h"

namespace {

// Sampling stays at 4 Hz, the interval the store's tiers are sized for;
// the rate buttons only change how often the charts are redrawn.
constexpr int kSampleMs = 250;

} // namespace

// A badge as in the header ("Bottleneck [GPU]") that opens a page when
// clicked; hidden without a value.
class ClickBadge : public QWidget
{
public:
    ClickBadge(const QString &label, QWidget *parent)
        : QWidget(parent)
    {
        m_badges = new HeaderBadges(this);
        m_index = m_badges->addBadge(label);
        // Its own size, not what is left as in the header.
        m_badges->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(m_badges);
        setCursor(Qt::PointingHandCursor);
        hide();
    }
    void setValue(const QString &value, const QString &toolTip)
    {
        m_badges->setValue(m_index, value, toolTip);
        setVisible(!value.isEmpty());
    }
    std::function<void()> onClick;

protected:
    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && onClick)
            onClick();
    }

private:
    HeaderBadges *m_badges;
    int m_index;
};

namespace {

} // namespace

// A one-line label that shortens its text with an ellipsis to the width
// it gets, instead of asking for the width of all of it.
class ElidedLabel : public QLabel
{
public:
    explicit ElidedLabel(QWidget *parent)
        : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    void setFullText(const QString &text)
    {
        if (m_text == text)
            return;
        m_text = text;
        update();
    }
    void setTextAlignment(Qt::Alignment alignment)
    {
        m_alignment = alignment;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(rect(), m_alignment | Qt::AlignVCenter, fontMetrics().elidedText(m_text, Qt::ElideRight, width()));
    }
    QSize sizeHint() const override { return {0, fontMetrics().height()}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

private:
    QString m_text;
    Qt::Alignment m_alignment = Qt::AlignLeft;
};

// A note in a card of its own, e.g. the Frames page without an
// application: a larger title and a muted text, centred.
class NoteCard : public QWidget
{
public:
    NoteCard(const QString &title, const QString &text, QWidget *parent)
        : QWidget(parent)
    {
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(32, 28, 32, 32);
        layout->setSpacing(12);
        m_title = new QLabel(title, this);
        QFont titleFont = m_title->font();
        titleFont.setPointSizeF(titleFont.pointSizeF() * 1.4);
        titleFont.setWeight(QFont::DemiBold);
        m_title->setFont(titleFont);
        m_text = new QLabel(text, this);
        m_text->setTextFormat(Qt::RichText);
        QFont textFont = m_text->font();
        textFont.setPointSizeF(textFont.pointSizeF() * 1.1);
        m_text->setFont(textFont);
        for (QLabel *label : {m_title, m_text}) {
            label->setAlignment(Qt::AlignCenter);
            label->setWordWrap(true);
            // On the card's Base background a label would draw with Text.
            label->setForegroundRole(QPalette::WindowText);
            layout->addWidget(label);
        }
        setMaximumWidth(640);
        applyColors();
    }
    void setNote(const QString &title, const QString &text)
    {
        if (m_title->text() != title)
            m_title->setText(title);
        if (m_text->text() != text)
            m_text->setText(text);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        paintCard(p, this);
    }
    void changeEvent(QEvent *event) override
    {
        QWidget::changeEvent(event);
        if (event->type() == QEvent::PaletteChange)
            applyColors();
    }

private:
    void applyColors()
    {
        if (!m_text)
            return;
        const QColor muted = Theme::fromPalette(palette()).muted;
        QPalette p = m_text->palette();
        if (p.color(QPalette::WindowText) != muted) {
            p.setColor(QPalette::WindowText, muted);
            m_text->setPalette(p);
        }
    }

    QLabel *m_title = nullptr;
    QLabel *m_text = nullptr;
};

namespace {

// The tint behind a row of the thread table, e.g. of the presenting
// thread: under the row's labels, over its whole width.
class RowTint : public QWidget
{
public:
    explicit RowTint(QWidget *parent)
        : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        // Blue, the colour of present waits: far in hue from the red of
        // busy threads, and light enough that red and normal text keep a
        // contrast of at least 4.5:1 on it (WCAG AA) in both schemes.
        const Theme theme = Theme::fromPalette(palette());
        QColor c = theme.color(Category::Clock);
        c.setAlphaF(theme.dark ? 0.2f : 0.12f);
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawRoundedRect(QRectF(rect()), 4, 4);
    }
};

int64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

int64_t cpuNs()
{
    timespec ts;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

// Breaks text into lines of about width characters, for tooltips.
QString wrapText(const QString &text, int width = 72)
{
    QString out, line;
    for (const QString &word : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (!line.isEmpty() && line.size() + 1 + word.size() > width) {
            out += line + QLatin1Char('\n');
            line.clear();
        }
        line += (line.isEmpty() ? QString() : QStringLiteral(" ")) + word;
    }
    return out + line;
}

QString number(double v, int decimals = 0)
{
    return std::isnan(v) ? QStringLiteral("–") : QString::number(v, 'f', decimals);
}

// A data rate in MB/s with one decimal; a fixed unit, as a switching one
// would make the number jump.
QString megabytesPerSec(double bytesPerSec)
{
    return number(bytesPerSec / 1e6, 1);
}

} // namespace

MainWindow::MainWindow(const Options &options, QWidget *parent)
    : QMainWindow(parent)
    , m_options(options)
{
    setWindowTitle(tr("gpuwatch"));
    // Our own title bar unless the window manager's frame is asked for.
    {
        QSettings settings;
        m_clientDecorations = !m_options.serverDecorations
                              && settings.value(QStringLiteral("decorations"), QStringLiteral("client"))
                                     .toString() != QLatin1String("server");
    }
    if (m_clientDecorations) {
        setWindowFlag(Qt::FramelessWindowHint);
        // Transparent outside the rounded corners.
        setAttribute(Qt::WA_TranslucentBackground);
    }
    resize(1280, 860);

    openGpu();

    // Header: device, redraw rate, pause
    m_device = new QLabel(this);
    QFont bold = m_device->font();
    bold.setBold(true);
    m_device->setFont(bold);
    // The name from procfs works without NVML; NVML's comes later if
    // procfs has none.
    if (m_gpuDevice.driver == "nvidia" && !m_gpuDevice.pci.empty()) {
        GpuInfo info;
        if (readGpuInfo(m_options.procDir, m_gpuDevice.pci, info)) {
            m_gpuName = QString::fromStdString(shortModelName(info.model));
            m_gpuMinor = info.minor;
            m_vbios = QString::fromStdString(info.vbios);
        }
        m_driverVersion = QString::fromStdString(readDriverVersion(m_options.procDir));
    }
    updateDeviceLabel();

    auto *header = new QHBoxLayout;
    header->setSpacing(8);
    header->addWidget(m_device);
    buildGpuChoice();
    if (m_gpuChoice)
        header->addWidget(m_gpuChoice);
    // Performance state and PCIe link next to the name; they take the
    // room that is left and shrink first.
    m_badges = new HeaderBadges(this);
    m_pstateBadge = m_badges->addBadge(tr("Perf"));
    m_linkBadge = m_badges->addBadge(tr("PCIe"));
    // At their full width; the CPU's name beside them gives way first.
    m_badges->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    header->addWidget(m_badges);
    // The CPU, centred in the room that is left: a plain label that lets
    // the mouse through, so the header still moves the window.
    {
        auto *cpu = new ElidedLabel(this);
        cpu->setTextAlignment(Qt::AlignHCenter);
        cpu->setAttribute(Qt::WA_TransparentForMouseEvents);
        QFile info(QStringLiteral("/proc/cpuinfo"));
        QString name = info.open(QIODevice::ReadOnly)
                           ? QString::fromStdString(CpuSensors::modelName(info.read(1 << 16).toStdString()))
                           : QString();
        if (!name.isEmpty() && m_cpuSensors.hybrid())
            name += QStringLiteral(" · %1P+%2E").arg(m_cpuSensors.performanceCores()).arg(m_cpuSensors.efficientCores());
        cpu->setFullText(name);
        header->addWidget(cpu, 1);
    }

    // One button for the redraw rate, with the rates in its menu.
    m_rateButton = new QToolButton(this);
    m_rateButton->setPopupMode(QToolButton::InstantPopup);
    m_rateButton->setToolTip(tr("How often the charts are redrawn; sampling stays at 4 Hz"));
    auto *rateMenu = new QMenu(m_rateButton);
    m_rateActions = new QActionGroup(this);
    m_rateActions->setExclusive(true);
    const std::pair<int, QString> rates[] = {
        {1, tr("1 Hz")}, {4, tr("4 Hz")}, {30, tr("30 fps")}, {60, tr("60 fps")}};
    for (const auto &[hz, label] : rates) {
        QAction *a = rateMenu->addAction(label);
        a->setCheckable(true);
        a->setData(hz);
        m_rateActions->addAction(a);
        connect(a, &QAction::triggered, this, [this, hz]() { setRedrawRate(hz); });
    }
    m_rateButton->setMenu(rateMenu);
    header->addWidget(m_rateButton);

    auto *smooth = m_smoothButton = new QToolButton(this);
    smooth->setText(tr("Smooth"));
    smooth->setCheckable(true);
    smooth->setToolTip(tr("Wider antialiased lines and bands; costs several times the drawing time"));
    connect(smooth, &QToolButton::toggled, this, [this](bool on) {
        for (auto *card : m_cards)
            card->chart()->setSmooth(on);
        QSettings().setValue(QStringLiteral("smooth"), on);
    });
    header->addSpacing(8);
    header->addWidget(smooth);

    auto *average = m_averageButton = new QToolButton(this);
    average->setText(tr("Avg"));
    average->setCheckable(true);
    average->setChecked(true);
    average->setToolTip(tr("Dashed line at the mean of the last 10 s"));
    connect(average, &QToolButton::toggled, this, [this](bool on) {
        m_showAverage = on;
        for (auto *card : m_cards)
            card->chart()->setShowAverage(on);
        if (m_framesPageCard)
            m_framesPageCard->chart()->setShowAverage(on);
        if (m_cpuPageCard)
            m_cpuPageCard->chart()->setShowAverage(on);
        QSettings().setValue(QStringLiteral("average"), on);
    });
    header->addWidget(average);

    auto *pause = m_pause = new QToolButton(this);
    if (QIcon::fromTheme(QStringLiteral("media-playback-pause")).isNull())
        pause->setText(tr("Pause"));
    else
        updatePauseIcon();
    pause->setCheckable(true);
    pause->setToolTip(tr("Freeze the charts; sampling goes on"));
    connect(pause, &QToolButton::toggled, this, [this](bool on) {
        m_paused = on;
        // The displayed numbers start afresh after a pause.
        for (auto &[key, ema] : m_ema)
            ema.reset();
        if (!on)
            redraw();
    });
    header->addWidget(pause);

    // Screenshot of the current page; Shift asks where to save it.
    m_shotButton = new QToolButton(this);
    m_shotButton->setToolTip(tr("Save the current page as PNG (Ctrl+S)"));
    connect(m_shotButton, &QToolButton::clicked, this, [this]() {
        takeScreenshot(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier);
    });
    for (const QKeySequence &key : {QKeySequence(QKeySequence::Save), QKeySequence(Qt::Key_Print)}) {
        auto *shortcut = new QShortcut(key, this);
        connect(shortcut, &QShortcut::activated, this, [this]() { takeScreenshot(false); });
    }
    header->addWidget(m_shotButton);
    updatePauseIcon();      // also sets the camera icon

    // Colour scheme: one button cycling Auto, Light, Dark.
    m_themeButton = new QToolButton(this);
    connect(m_themeButton, &QToolButton::clicked, this, [this]() {
        setColorScheme(ColorScheme((int(m_scheme) + 1) % 3));
    });
    header->addWidget(m_themeButton);
    updateThemeButton();

    m_fullScreen = new QToolButton(this);
    m_fullScreen->setCheckable(true);
    m_fullScreen->setToolTip(tr("Toggle fullscreen (F11)"));
    connect(m_fullScreen, &QToolButton::clicked, this, [this](bool on) {
        setWindowState(on ? windowState() | Qt::WindowFullScreen
                          : windowState() & ~Qt::WindowFullScreen);
    });
    header->addWidget(m_fullScreen);
    updateFullScreenButton();

    // Keep above other windows: a window flag on X11; on Wayland there is
    // no protocol for it, so it asks KWin through a script.
    m_pin = new QToolButton(this);
    m_pin->setCheckable(true);
    m_keepAbove = new KeepAbove(this);
    connect(m_pin, &QToolButton::toggled, this, [this](bool on) {
        m_keepAbove->set(on);
        QSettings().setValue(QStringLiteral("keepAbove"), on);
    });
    header->addWidget(m_pin);
    updatePinButton();

    if (m_clientDecorations) {
        // A thin separator, then the window buttons.
        auto *separator = new Separator(this);
        header->addSpacing(5);
        header->addWidget(separator);
        header->addSpacing(5);
        auto *minimize = new WindowButton(WindowButton::Kind::Minimize, this);
        minimize->setToolTip(tr("Minimise"));
        connect(minimize, &QAbstractButton::clicked, this, &QWidget::showMinimized);
        m_maximize = new WindowButton(WindowButton::Kind::Maximize, this);
        connect(m_maximize, &QAbstractButton::clicked, this, [this]() {
            if (isFullScreen())
                setWindowState(windowState() & ~Qt::WindowFullScreen);
            else if (isMaximized())
                showNormal();
            else
                showMaximized();
        });
        // F11 and Esc do fullscreen; the header needs no button for it.
        m_fullScreen->hide();
        auto *close = new WindowButton(WindowButton::Kind::Close, this);
        close->setToolTip(tr("Close"));
        connect(close, &QAbstractButton::clicked, this, &QWidget::close);
        header->addWidget(minimize);
        header->addWidget(m_maximize);
        header->addWidget(close);
    }
    auto *toggle = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(toggle, &QShortcut::activated, this, [this]() {
        setWindowState(windowState() ^ Qt::WindowFullScreen);
    });
    auto *leave = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(leave, &QShortcut::activated, this, [this]() {
        if (isFullScreen())
            setWindowState(windowState() & ~Qt::WindowFullScreen);
    });

    m_grid = new QGridLayout;
    m_grid->setSpacing(14);

    auto *content = new QWidget(this);
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(20, 12, 20, 20);
    layout->addLayout(m_grid, 1);

    auto *scroll = m_overviewScroll = new QScrollArea(this);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    // The columns follow the width (see gridColumns()), so the overview
    // never needs to scroll sideways.
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->installEventFilter(this);

    // Sidebar on the left; the header with the controls above the pages.
    m_pages = new QStackedWidget(this);
    m_pages->addWidget(scroll);
    m_sidebar = new Sidebar(this);
    m_sidebar->addEntry(tr("Overview"));
    m_sidebar->setCurrent(0);
    m_sidebar->onSelect = [this](int page) { showPage(page); };
    m_header = new QWidget(this);
    header->setContentsMargins(20, m_clientDecorations ? 10 : 16, m_clientDecorations ? 12 : 20, 0);
    m_header->setLayout(header);
    if (m_clientDecorations) {
        m_frame = new WindowFrame(this, {m_header, m_device, m_badges});
        updateFrame();
    }
    auto *right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    right->addWidget(m_header);
    right->addWidget(m_pages, 1);
    auto *central = new QWidget(this);
    auto *columns = new QHBoxLayout(central);
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    columns->addWidget(m_sidebar);
    columns->addLayout(right, 1);
    setCentralWidget(central);

    // Status bar with the margins of the content; fixed widths so the 1 Hz
    // text updates don't relayout the window.
    m_sources = new StatusSources(this);
    m_sources->clicked = [this](const QString &section) { showSettings(section); };
    m_self = new QLabel(this);
    m_self->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_self->setToolTip(tr("CPU use of gpuwatch itself"));
    auto *status = m_status = new QWidget(this);
    status->installEventFilter(this);
    auto *statusLayout = new QHBoxLayout(status);
    statusLayout->setContentsMargins(20, 7, 20, 7);
    m_leds = new StatusLeds(this);
    // The state LEDs show under their sidebar entries; this widget keeps
    // their states and tooltips.
    m_leds->hide();
    // Left the alarms, only while something is wrong; right, after thin
    // separators, the data sources and our own CPU use.
    m_alarms = new StatusLeds(this);
    m_alarms->setObjectName(QStringLiteral("alarms"));
    {
        const std::tuple<QString, QString, Category> alarms[] = {
            {tr("GPU or CPU hot"), tr("HOT"), Category::Pressure},
            {tr("Fan stopped"), tr("FAN"), Category::Pressure},
            {tr("Power delivery"), tr("POWER"), Category::Power},
            {tr("PCIe link downgraded under load"), tr("PCIe"), Category::Bus},
            {tr("Video memory allocation failed"), tr("VRAM"), Category::Pressure},
            {tr("Xid error"), tr("XID"), Category::Pressure},
        };
        for (const auto &[name, shortName, color] : alarms)
            m_alarms->setLedVisible(m_alarms->addLed(name, shortName, color), false);
        m_alarms->setToolTipProvider([](int item) {
            const QString tips[] = {
                tr("HOT: the GPU at 90 °C or more or throttled for temperature, or the CPU package at "
                   "95 °C or more or throttled for at least a fifth of the last minute."),
                tr("FAN: a fan of the system that turned before stands while the CPU is at 70 °C or "
                   "more."),
                tr("POWER: the GPU's hardware cut its clocks by half or more (HW slowdown, power brake): "
                   "overcurrent or an external brake, pointing to the power delivery."),
                tr("PCIe: the link runs below its maximum generation or width while the GPU is busy."),
                tr("VRAM: video memory allocations were refused or fell back to system memory."),
                tr("XID: the driver reported an Xid error (not read yet)."),
            };
            return item >= 0 && item < 6 ? tips[item] : QString();
        });
    }
    statusLayout->addWidget(m_alarms);
    statusLayout->addStretch(1);
    // "Saved ...", for a few seconds after a screenshot; a click opens the
    // folder.
    m_shotLabel = new QLabel(this);
    m_shotLabel->setTextFormat(Qt::RichText);
    m_shotLabel->hide();
    connect(m_shotLabel, &QLabel::linkActivated, this, [](const QString &link) {
        QDesktopServices::openUrl(QUrl(link));
    });
    m_shotTimer = new QTimer(this);
    m_shotTimer->setSingleShot(true);
    m_shotTimer->setInterval(4000);
    connect(m_shotTimer, &QTimer::timeout, m_shotLabel, &QWidget::hide);
    statusLayout->addWidget(m_shotLabel);
    statusLayout->addSpacing(10);
    statusLayout->addWidget(new Separator(this));
    statusLayout->addSpacing(10);
    statusLayout->addWidget(m_sources);
    statusLayout->addSpacing(10);
    statusLayout->addWidget(new Separator(this));
    statusLayout->addSpacing(10);
    statusLayout->addWidget(m_self);
    // The status bar starts right of the sidebar, which runs to the
    // window's bottom; Settings at its bottom is as high as the status
    // bar, so both share one bottom line.
    status->setStyleSheet(QString());
    status->setMinimumHeight(Sidebar::kMinBottomRowHeight);
    right->addWidget(status);
    m_sidebar->setBottomRowHeight(std::max(status->sizeHint().height(), Sidebar::kMinBottomRowHeight));

    {
        // Names and visibility of the system's fans, if configured.
        QFile file(sensorsConfigPath());
        const QByteArray text = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        m_sensorsConfig = text;
        m_systemFans = std::make_unique<SystemFans>("/sys/class/hwmon", text.toStdString());
        for (size_t i = 0; i < m_systemFans->fans().size(); ++i)
            m_systemFanStores.push_back(newStore());
        m_systemFanShown.assign(m_systemFans->fans().size(), false);
        m_systemFanColors.assign(m_systemFans->fans().size(), Category::Bus);
        // The board's temperatures: which show is decided by a first read.
        m_systemTemps = std::make_unique<SystemTemps>("/sys/class/hwmon", text.toStdString());
        m_systemTemps->read(m_systemTempValues);
        for (size_t i = 0; i < m_systemTemps->sensors().size(); ++i)
            m_systemTempStores.push_back(newStore());
    }
    buildCards();
    buildLeds();
    updateMinimumWidth();
    // Before startNvml(): without a GPU it builds the detail pages at once,
    // and the Frames page reads the clients.
    m_frames = std::make_unique<FrameClients>();
    startNvml();

    m_sampleTimer = new QTimer(this);
    m_sampleTimer->setTimerType(Qt::PreciseTimer);
    connect(m_sampleTimer, &QTimer::timeout, this, &MainWindow::sample);
    m_sampleTimer->start(kSampleMs);

    // The choices of the last run.
    QSettings settings;
    m_redrawTimer = new QTimer(this);
    connect(m_redrawTimer, &QTimer::timeout, this, &MainWindow::redraw);
    setRedrawRate(settings.value(QStringLiteral("redrawRate"), 4).toInt());
    smooth->setChecked(settings.value(QStringLiteral("smooth"), false).toBool());
    average->setChecked(settings.value(QStringLiteral("average"), true).toBool());
    if (m_keepAbove->isAvailable() && settings.value(QStringLiteral("keepAbove"), false).toBool()) {
        // KWin needs the window to exist; set it once it is shown.
        QTimer::singleShot(500, this, [this]() { m_pin->setChecked(true); });
    }
    const QString scheme = settings.value(QStringLiteral("colorScheme")).toString();
    if (scheme == QLatin1String("light"))
        setColorScheme(ColorScheme::Light);
    else if (scheme == QLatin1String("dark"))
        setColorScheme(ColorScheme::Dark);

    watchConfig();

    m_statusTimer = new QTimer(this);
    connect(m_statusTimer, &QTimer::timeout, this, &MainWindow::updateStatus);
    m_statusTimer->start(1000);

    sample();
    updateStatus();
}

MainWindow::~MainWindow()
{
    if (m_nvml)
        m_nvml->stop();
}

namespace {

// A palette for a forced colour scheme, in the tones of Breeze: the
// backgrounds, texts and links. The accent (highlight and accent) is left
// unset, so Qt takes it from the platform theme, also when the desktop's
// accent colour changes; links stay ours, as the platform's are made for
// its own background.
QPalette schemePalette(bool dark)
{
    QPalette p;
    auto set = [&p](QPalette::ColorRole role, const char *color) {
        p.setColor(role, QColor(QLatin1String(color)));
    };
    if (dark) {
        set(QPalette::Window, "#202326");
        set(QPalette::WindowText, "#fcfcfc");
        set(QPalette::Base, "#141618");
        set(QPalette::AlternateBase, "#1d1f22");
        set(QPalette::Text, "#fcfcfc");
        set(QPalette::Button, "#292c30");
        set(QPalette::ButtonText, "#fcfcfc");
        set(QPalette::PlaceholderText, "#a1a9b1");
        set(QPalette::ToolTipBase, "#292c30");
        set(QPalette::ToolTipText, "#fcfcfc");
        set(QPalette::Light, "#3b4045");
        set(QPalette::Midlight, "#32363b");
        set(QPalette::Mid, "#1c1e21");
        set(QPalette::Dark, "#141618");
        set(QPalette::Shadow, "#0a0b0c");
        set(QPalette::Link, "#1d99f3");
        set(QPalette::LinkVisited, "#9b59b6");
    } else {
        set(QPalette::Window, "#eff0f1");
        set(QPalette::WindowText, "#232629");
        set(QPalette::Base, "#fcfcfc");
        set(QPalette::AlternateBase, "#eff0f1");
        set(QPalette::Text, "#232629");
        set(QPalette::Button, "#fcfcfc");
        set(QPalette::ButtonText, "#232629");
        set(QPalette::PlaceholderText, "#707d8a");
        set(QPalette::ToolTipBase, "#f7f7f7");
        set(QPalette::ToolTipText, "#232629");
        set(QPalette::Light, "#ffffff");
        set(QPalette::Midlight, "#f6f7f7");
        set(QPalette::Mid, "#c4c9cd");
        set(QPalette::Dark, "#888e93");
        set(QPalette::Shadow, "#474a4c");
        set(QPalette::Link, "#2980b9");
        set(QPalette::LinkVisited, "#9b59b6");
    }
    set(QPalette::BrightText, "#ffffff");
    return p;
}

} // namespace

// Small icons for the colour scheme button: a half-filled circle, a sun,
// a moon; also on the Settings page.
QIcon schemeIcon(int scheme, const QColor &color, qreal dpr)
{
    const int size = 16;
    QPixmap pm(QSize(size, size) * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(color, 1.5));
    const QPointF c(8, 8);
    if (scheme == 0) {
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 6, 6);
        QPainterPath half;
        half.moveTo(c);
        half.arcTo(QRectF(2, 2, 12, 12), 90, 180);
        half.closeSubpath();
        p.fillPath(half, color);
    } else if (scheme == 1) {
        p.setBrush(color);
        p.drawEllipse(c, 3, 3);
        for (int i = 0; i < 8; ++i) {
            const double a = i * M_PI / 4;
            p.drawLine(c + QPointF(5 * std::cos(a), 5 * std::sin(a)),
                       c + QPointF(7 * std::cos(a), 7 * std::sin(a)));
        }
    } else {
        QPainterPath moon;
        moon.addEllipse(c, 6, 6);
        QPainterPath bite;
        bite.addEllipse(QPointF(11, 5), 5, 5);
        p.setPen(Qt::NoPen);
        p.fillPath(moon.subtracted(bite), color);
    }
    return QIcon(pm);
}

QIcon MainWindow::tinted(const QIcon &icon, bool checkable) const
{
    // The icon theme's monochrome icons in our colours, so they read on a
    // dark palette too: for a checkable button muted when off and in the
    // accent colour when on, as AccentStyle draws its text.
    if (icon.isNull())
        return icon;
    const Theme theme = Theme::fromPalette(palette());
    const qreal dpr = devicePixelRatioF();
    QIcon result;
    auto add = [&](const QColor &color, QIcon::State state) {
        for (int size : {16, 22, 24, 32}) {
            QPixmap pm = icon.pixmap(QSize(size, size), dpr);
            QPainter p(&pm);
            p.setCompositionMode(QPainter::CompositionMode_SourceIn);
            p.fillRect(pm.rect(), color);
            p.end();
            result.addPixmap(pm, QIcon::Normal, state);
        }
    };
    if (checkable) {
        add(theme.muted, QIcon::Off);
        add(theme.color(Category::Clock), QIcon::On);
    } else {
        add(palette().color(QPalette::ButtonText), QIcon::Off);
    }
    return result;
}

void MainWindow::takeScreenshot(bool ask)
{
    const int page = m_pages->currentIndex();
    if (page > 0 && size_t(page - 1) < m_details.size())
        m_details[size_t(page - 1)]->clearCrosshair();
    const QPixmap grab = m_pages->currentWidget()->grab();

    QStringList footer{QStringLiteral("gpuwatch"), m_device->text()};
    if (!m_driverVersion.isEmpty())
        footer << tr("driver %1").arg(m_driverVersion);
    const QDateTime now = QDateTime::currentDateTime();
    footer << now.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    const QImage image = composeScreenshot(grab, footer.join(QStringLiteral(" · ")), palette());

    const QString name = screenshotFileName(m_sidebar->entryName(page), now);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)
                        + QStringLiteral("/gpuwatch");
    QString path = dir + QLatin1Char('/') + name;
    if (ask) {
        path = QFileDialog::getSaveFileName(this, tr("Save screenshot"), path,
                                            tr("PNG images (*.png)"));
        if (path.isEmpty())
            return;
    } else {
        QDir().mkpath(dir);
    }
    const bool saved = image.save(path, "PNG");
    QGuiApplication::clipboard()->setImage(image);

    const QFileInfo file(path);
    m_shotLabel->setText(saved ? tr("<a href=\"%1\">Saved %2</a>")
                                     .arg(QUrl::fromLocalFile(file.absolutePath()).toString(),
                                          file.fileName().toHtmlEscaped())
                               : tr("Could not save %1").arg(file.fileName().toHtmlEscaped()));
    m_shotLabel->setToolTip(saved ? tr("Open the folder; the image is also on the clipboard")
                                  : QString());
    m_shotLabel->show();
    m_shotTimer->start();
}

void MainWindow::updatePinButton()
{
    if (!m_pin)
        return;
    // Hidden where no backend can do it.
    m_pin->setVisible(m_keepAbove->isAvailable());
    m_pin->setToolTip(tr("Keep above other windows"));
    // A pushpin, round head and needle: outlined and muted when off,
    // filled in the accent colour when on.
    const Theme theme = Theme::fromPalette(palette());
    const qreal dpr = devicePixelRatioF();
    auto pin = [dpr](const QColor &color, bool filled) {
        QPixmap pm(QSize(16, 16) * dpr);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawLine(QPointF(3, 13), QPointF(7.5, 8.5));
        p.setBrush(filled ? QBrush(color) : QBrush(Qt::NoBrush));
        p.drawPolygon(QPolygonF{{6, 6}, {10, 2}, {14, 6}, {10, 10}});
        return pm;
    };
    QIcon icon;
    icon.addPixmap(pin(theme.muted, false), QIcon::Normal, QIcon::Off);
    icon.addPixmap(pin(theme.color(Category::Clock), true), QIcon::Normal, QIcon::On);
    m_pin->setIcon(icon);
}

void MainWindow::updatePauseIcon()
{
    const QIcon icon = QIcon::fromTheme(QStringLiteral("media-playback-pause"));
    if (!icon.isNull() && m_pause)
        m_pause->setIcon(tinted(icon, true));
    if (m_shotButton) {
        QIcon camera = QIcon::fromTheme(QStringLiteral("camera-photo"));
        if (camera.isNull())
            camera = QIcon::fromTheme(QStringLiteral("document-save"));
        if (camera.isNull())
            m_shotButton->setText(tr("Save"));
        else
            m_shotButton->setIcon(tinted(camera));
    }
}

void MainWindow::setColorScheme(ColorScheme scheme)
{
    m_scheme = scheme;
    const Qt::ColorScheme requested = scheme == ColorScheme::Light  ? Qt::ColorScheme::Light
                                      : scheme == ColorScheme::Dark ? Qt::ColorScheme::Dark
                                                                    : Qt::ColorScheme::Unknown;
    QGuiApplication::styleHints()->setColorScheme(requested);
    const char *const names[] = {"auto", "light", "dark"};
    QSettings().setValue(QStringLiteral("colorScheme"), QLatin1String(names[int(scheme)]));
    applySchemePalette();
    updateThemeButton();
    syncSettingsPage();
}

void MainWindow::applySchemePalette()
{
    if (m_scheme == ColorScheme::Auto) {
        // An empty palette: every role from the platform theme, which
        // follows its changes.
        QApplication::setPalette(QPalette());
        return;
    }
    // Always our own palette: a platform theme that follows the request
    // at first may load the system's palette again when the desktop's
    // settings change (Plasma rewrites kdeglobals when the accent colour
    // follows a changing wallpaper), and roles set here are kept then.
    QApplication::setPalette(schemePalette(m_scheme == ColorScheme::Dark));
}

void MainWindow::updateThemeButton()
{
    const int s = int(m_scheme);
    // Own icons: the icon themes draw these in colour, or not at all.
    const QIcon icon = schemeIcon(s, palette().color(QPalette::ButtonText), devicePixelRatioF());
    m_themeButton->setIcon(icon);
    const QString state[] = {tr("System"), tr("Light"), tr("Dark")};
    m_themeButton->setToolTip(tr("Colour scheme: %1").arg(state[s]));
}

void MainWindow::openGpu()
{
    m_gpus = findGpus();
    // --hwmon names the device; its GPU is the one of the PCI device.
    if (!m_options.hwmonDir.empty()) {
        const std::string pciDir = QFileInfo(QString::fromStdString(m_options.hwmonDir + "/device"))
                                       .canonicalFilePath().toStdString();
        auto it = std::find_if(m_gpus.begin(), m_gpus.end(), [&](const GpuDevice &g) { return g.pciDir == pciDir; });
        if (it != m_gpus.end()) {
            m_gpuDevice = *it;
        } else {
            m_gpuDevice.pciDir = pciDir;
            m_gpuDevice.pci = QFileInfo(QString::fromStdString(pciDir)).fileName().toStdString();
            m_gpuDevice.driver = "nvidia";
        }
        m_gpuDevice.hwmon = m_options.hwmonDir;
    } else {
        // The one chosen last time, else the first gpuwatch can read.
        const std::string wanted = QSettings().value(QStringLiteral("gpu")).toString().toStdString();
        auto it = std::find_if(m_gpus.begin(), m_gpus.end(),
                               [&](const GpuDevice &g) { return g.supported() && g.pci == wanted; });
        if (it == m_gpus.end())
            it = std::find_if(m_gpus.begin(), m_gpus.end(), [](const GpuDevice &g) { return g.supported(); });
        if (it == m_gpus.end()) {
            m_gpuProblem = m_gpus.empty() ? tr("no GPU found") : tr("no GPU with a driver gpuwatch can read");
            return;
        }
        m_gpuDevice = *it;
    }

    std::string error;
    if (m_gpuDevice.driver == "i915" || m_gpuDevice.driver == "xe") {
        auto intel = std::make_unique<IntelGpu>();
        if (intel->open(m_gpuDevice.card, m_gpuDevice.driver, "/sys", m_gpuDevice.integrated, error)) {
            m_gpuPowerProblem = QString::fromStdString(intel->powerProblem());
            m_gpu = std::move(intel);
        }
    } else if (!m_gpuDevice.hwmon.empty()) {
        auto hwmon = std::make_unique<HwmonGpu>();
        if (hwmon->open(m_gpuDevice.hwmon, error))
            m_gpu = std::move(hwmon);
    } else {
        error = "no hwmon device of the ogkm series";
    }
    if (!m_gpu)
        m_gpuProblem = QString::fromStdString(error);
}

void MainWindow::updateDeviceLabel()
{
    if (m_gpuDevice.pci.empty()) {
        m_device->setText(tr("No GPU"));
        return;
    }
    const QString pci = QString::fromStdString(m_gpuDevice.pci);
    if (m_gpuName.isEmpty() && !m_gpuDevice.name.empty())
        m_gpuName = QString::fromStdString(m_gpuDevice.name);
    const QString gpu = m_gpuMinor >= 0 ? tr("GPU %1").arg(m_gpuMinor) : tr("GPU");
    // "GPU 0 · <name>" with the nvidia device minor, else the name alone.
    m_device->setText(m_gpuName.isEmpty() ? tr("GPU %1").arg(pci)
                      : m_gpuMinor >= 0   ? QStringLiteral("%1 · %2").arg(gpu, m_gpuName)
                                          : m_gpuName);
    QStringList tip;
    tip << tr("PCI %1").arg(pci);
    tip << tr("Driver: %1").arg(QString::fromStdString(m_gpuDevice.driver));
    if (!m_gpu)
        tip << tr("No sensors: %1").arg(m_gpuProblem);
    if (!m_gpuPowerProblem.isEmpty())
        tip << tr("No GPU power: %1").arg(m_gpuPowerProblem);
    if (!m_driverVersion.isEmpty())
        tip << tr("Driver %1").arg(m_driverVersion);
    if (!m_vbios.isEmpty())
        tip << tr("VBIOS %1").arg(m_vbios);
    m_device->setToolTip(tip.join(QLatin1Char('\n')));
    if (m_gpuChoice)
        m_gpuChoice->setToolTip(m_device->toolTip());
}

void MainWindow::buildGpuChoice()
{
    // Only with a choice, and not where --hwmon named the device.
    if (m_gpus.size() < 2 || !m_options.hwmonDir.empty())
        return;
    m_gpuChoice = new QComboBox(this);
    m_gpuChoice->setFont(m_device->font());
    m_gpuChoice->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto *model = qobject_cast<QStandardItemModel *>(m_gpuChoice->model());
    for (const GpuDevice &g : m_gpus) {
        const QString pci = QString::fromStdString(g.pci);
        // The shown GPU as in the label (with the procfs name for nvidia).
        QString name = g.pci == m_gpuDevice.pci ? m_device->text()
                       : g.name.empty()         ? tr("GPU %1").arg(pci)
                                                : QString::fromStdString(g.name);
        name += QStringLiteral(" (%1)").arg(QString::fromStdString(g.driver));
        m_gpuChoice->addItem(name, pci);
        if (!g.supported() && model) {
            QStandardItem *item = model->item(m_gpuChoice->count() - 1);
            item->setEnabled(false);
            item->setToolTip(tr("gpuwatch cannot read the sensors of this driver yet"));
        }
        if (g.pci == m_gpuDevice.pci)
            m_gpuChoice->setCurrentIndex(m_gpuChoice->count() - 1);
    }
    m_gpuChoice->setToolTip(m_device->toolTip());
    m_device->hide();
    connect(m_gpuChoice, &QComboBox::activated, this,
            [this](int index) { switchGpu(m_gpuChoice->itemData(index).toString()); });
}

void MainWindow::switchGpu(const QString &pci)
{
    if (pci.toStdString() == m_gpuDevice.pci)
        return;
    // The cards and pages are built for one GPU: remember the choice and
    // start anew, with the same arguments.
    QSettings settings;
    settings.setValue(QStringLiteral("gpu"), pci);
    settings.sync();
    if (QProcess::startDetached(QCoreApplication::applicationFilePath(), QCoreApplication::arguments().mid(1)))
        close();
}

void MainWindow::changeEvent(QEvent *event)
{
    // Also when the window manager changes the state.
    if (event->type() == QEvent::WindowStateChange) {
        updateFullScreenButton();
        updateFrame();
    }
    if ((event->type() == QEvent::ThemeChange || event->type() == QEvent::PaletteChange) && m_themeButton
        && m_scheme != ColorScheme::Auto) {
        // The desktop's colours changed and the platform theme set its
        // palette (Plasma's does so itself, with QApplication::setPalette,
        // when kdeglobals changes): ours again where the window colour is
        // not ours, once Qt has taken it in. The accent roles ours leaves
        // unset come from the platform's new palette then.
        const QColor ours = schemePalette(m_scheme == ColorScheme::Dark).color(QPalette::Window);
        if (QApplication::palette().color(QPalette::Window) != ours)
            QTimer::singleShot(0, this, [this]() { applySchemePalette(); });
    }
    if (event->type() == QEvent::PaletteChange && m_themeButton) {
        // Theme icons don't follow a palette we set; recolour them.
        updateThemeButton();
        updateFullScreenButton();
        updatePauseIcon();
        updatePinButton();
        retintSettings();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::updateFrame()
{
    if (!m_clientDecorations)
        return;
    const bool restore = isMaximized() || isFullScreen();
    m_maximize->setKind(restore ? WindowButton::Kind::Restore : WindowButton::Kind::Maximize);
    m_maximize->setToolTip(isFullScreen() ? tr("Leave fullscreen")
                           : isMaximized() ? tr("Restore")
                                           : tr("Maximise (F11: fullscreen)"));
    m_sidebar->setTopLeftRadius(m_frame->isFramed() ? WindowFrame::kRadius : 0);
    update();
}

void MainWindow::paintEvent(QPaintEvent *event)
{
    if (!m_clientDecorations) {
        QMainWindow::paintEvent(event);
        return;
    }
    // The window background, with rounded top corners while framed.
    QPainter p(this);
    const QColor window = palette().color(QPalette::Window);
    if (!m_frame->isFramed()) {
        p.fillRect(rect(), window);
        return;
    }
    const double r = WindowFrame::kRadius;
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    path.addRoundedRect(QRectF(rect()).adjusted(0, 0, 0, r), r, r);
    path.addRect(QRectF(rect()).adjusted(0, r, 0, 0));
    p.setRenderHint(QPainter::Antialiasing);
    p.fillPath(path.simplified(), window);
}

void MainWindow::updateFullScreenButton()
{
    const bool on = isFullScreen();
    m_fullScreen->setChecked(on);
    const QIcon icon = tinted(QIcon::fromTheme(on ? QStringLiteral("view-restore")
                                                  : QStringLiteral("view-fullscreen")),
                              true);
    m_fullScreen->setIcon(icon);
    m_fullScreen->setText(icon.isNull() ? tr("Fullscreen") : QString());
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    // Below this the sidebar shows its colour squares only.
    m_sidebar->setCollapsed(width() < 1000);
}

int MainWindow::gridColumns() const
{
    // As many columns as the widest card's minimum fits beside
    // each other, with the spacing and margins, and room for the vertical
    // scroll bar whether it shows or not, so the switch doesn't toggle it.
    int card = 0;
    for (const SensorCard *c : m_cards)
        card = std::max(card, c->minimumSizeHint().width());
    const QMargins margins = m_overviewScroll->widget()->layout()->contentsMargins();
    const int bar = m_overviewScroll->verticalScrollBar()->isVisible() ? 0 : m_overviewScroll->verticalScrollBar()->sizeHint().width();
    const int room = m_overviewScroll->viewport()->width() - bar - margins.left() - margins.right();
    for (int columns = 3; columns > 1; --columns) {
        if (room >= columns * card + (columns - 1) * m_grid->horizontalSpacing())
            return columns;
    }
    return 1;
}

void MainWindow::relayoutGrid()
{
    // The categories, GPU and CPU side by side in each, in a fixed order;
    // Frames last, as it shows only while an application presents.
    std::vector<SensorCard *> order;
    const QString titles[] = {tr("Power"), tr("Clocks"), tr("Temperature"), tr("Utilization"), tr("Memory"), tr("Driver events"), tr("PCIe"), tr("Fans"), tr("Frames")};
    for (const QString &title : titles) {
        for (SensorCard *card : m_cards) {
            if (card->title() == title)
                order.push_back(card);
        }
    }
    for (SensorCard *card : m_cards) {
        if (std::find(order.begin(), order.end(), card) == order.end())
            order.push_back(card);
        m_grid->removeWidget(card);
    }
    m_gridColumns = gridColumns();
    const size_t columns = size_t(m_gridColumns);
    for (size_t n = 0; n < order.size(); ++n)
        m_grid->addWidget(order[n], int(n / columns), int(n % columns));
    for (int c = 0; c < 3; ++c)
        m_grid->setColumnStretch(c, c < m_gridColumns ? 1 : 0);
    m_overviewScroll->widget()->updateGeometry();
}

void MainWindow::showPage(int page)
{
    m_pages->setCurrentIndex(page);
    m_sidebar->setCurrent(page);
    if (m_settingsPage >= 0)
        settingsPageShown(page == m_settingsPage);
    if (page == m_settingsPage)
        updateSensorSettingValues();
    if (page > 0 && size_t(page - 1) < m_details.size())
        m_details[size_t(page - 1)]->refresh(monotonicNs());
}

void MainWindow::buildDetails()
{
    if (m_detailsBuilt)
        return;
    m_detailsBuilt = true;
    addFansCard();
    buildFrames();
    const QString order[] = {tr("Power"), tr("Clocks"), tr("Temperature"), tr("Utilization"),
                             tr("Memory"), tr("PCIe"), tr("Fans"), tr("Driver events")};
    for (const QString &title : order) {
        auto it = std::find_if(m_averages.begin(), m_averages.end(),
                               [&](const AverageSource &a) { return a.card->title() == title; });
        if (it == m_averages.end())
            continue;
        const AverageSource &a = *it;
        std::vector<DetailView::Series> series;
        if (a.counter) {
            for (const auto &src : m_counters)
                series.push_back({src.name, src.store, a.unit, 1, true});
        } else {
            const QStringList names = a.card->seriesNames();
            series.push_back({names.value(0), a.stores.front(), a.unit, a.decimals, false, a.scale});
            if (a.second)
                series.push_back({names.value(1), a.second, a.unit, a.decimals, false, a.scale});
        }
        const bool memory = a.card == m_memoryCard;
        if (memory) {
            // Two tables: how the memory is used, and how it holds up.
            const QString usage = tr("Usage"), health = tr("Pressure & health");
            series = {
                {tr("RAM used"), m_ramStore, tr("GiB"), 1, false, 1.0, usage},
                {tr("RAM total"), m_ramTotalStore, tr("GiB"), 1, false, 1.0, usage},
                {tr("Available"), m_availStore, tr("GiB"), 1, false, 1.0, usage},
                {tr("Page cache"), m_cacheStore, tr("GiB"), 1, false, 1.0, usage},
                {tr("Dirty and writeback"), m_dirtyStore, tr("MiB"), 0, false, 1.0, usage},
                {tr("Free"), m_freeStore, tr("GiB"), 1, false, 1.0, usage},
                {tr("Swap used"), m_swapStore, tr("GiB"), 1, false, 1.0, usage},
                {tr("Cache refaults"), m_refaultStore, tr("/s"), 0, false, 1.0, health},
                {tr("Memory pressure, some"), m_memPsiStore, tr("%"), 1, false, 1.0, health},
                {tr("Memory pressure, full"), m_memPsiFullStore, tr("%"), 1, false, 1.0, health},
                {tr("Major faults"), m_majorStore, tr("/s"), 0, false, 1.0, health},
                {tr("Compaction stalls"), m_compactStore, tr("/s"), 1, false, 1.0, health},
                {tr("THP fallbacks"), m_thpStore, tr("/s"), 1, false, 1.0, health},
                {tr("Fragmentation"), m_fragStore, tr("%"), 0, false, 1.0, health},
            };
        }
        if (memory && m_vramStore) {
            const QString usage = tr("Usage");
            series.insert(series.begin(), {{tr("VRAM used"), m_vramStore, tr("GiB"), 2, false, 1.0, usage},
                                           {tr("VRAM total"), m_vramTotalStore, tr("GiB"), 1, false, 1.0, usage}});
        }
        auto *detail = new DetailView(a.card, std::move(series), this);
        detail->card()->chart()->setShowAverage(m_showAverage);
        auto *scroll = new QScrollArea(this);
        scroll->setWidget(memory ? buildMemoryPage(detail) : detail);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        m_pages->addWidget(scroll);
        m_details.push_back(detail);
        m_sidebar->addEntry(title, int(a.card->category()));
    }

    buildCpuPage();

    {
        std::vector<DetailView::Series> series = {
            {tr("FPS"), m_fpsView, tr("fps"), 0},
            {tr("Frame time"), m_frameTimeView, tr("ms"), 1},
            {tr("GPU time"), m_gpuView, tr("ms"), 2},
            {tr("Busiest thread"), m_busiestView, tr("%"), 1},
            {tr("Application CPU"), m_processCpuView, tr("cores"), 2},
        };
        m_framesDetail = new DetailView(m_framesPageCard, std::move(series), this);
        m_framesDetail->card()->chart()->setShowAverage(m_showAverage);
        m_framesDetail->addReference(tr("FPS"), m_fpsCard, {0}, m_framesDetail->series()[0]);
        m_framesDetail->addReference(tr("Busiest thread"), m_cpuCard, {0}, m_framesDetail->series()[3]);

        m_framesPage = new QWidget(this);
        auto *layout = new QVBoxLayout(m_framesPage);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *bar = new QHBoxLayout;
        bar->setContentsMargins(20, 16, 20, 0);
        bar->addWidget(newClientBox(m_framesPage));
        auto *framesBadge = new ClickBadge(tr("Bottleneck"), m_framesPage);
        m_badgeWidgets.push_back(framesBadge);
        bar->addSpacing(12);
        bar->addWidget(framesBadge);
        bar->addStretch(1);
        layout->addLayout(bar);
        auto *kpis = new QWidget(m_framesPage);
        auto *flow = new FlowLayout(kpis, 8);
        flow->setContentsMargins(20, 12, 20, 0);
        const std::pair<QString, QString> tiles[] = {
            {tr("1 % low"), tr("P99 frame time as a frame rate (1000 / ms): 99 % of the frames of "
                               "the last minute were at least this fast; below, over 10 s. Red "
                               "below half the mean frame rate.")},
            {tr("0.1 % low"), tr("P99.9 frame time as a frame rate (1000 / ms): 99.9 % of the "
                                 "frames of the last minute were at least this fast; below, over "
                                 "10 s. Needs at least 1000 frames in the window, else a single "
                                 "frame decides it.")},
            {tr("Slowest frame"), tr("The frame rate of the longest frame of the last minute; below, "
                                     "of the last 10 s.")},
            {tr("GPU time"), tr("The median time per frame the GPU was busy with the application's "
                                "submissions over 10 s, measured with timestamp queries while "
                                "gpuwatch reads; below, its share of the frame time, or "
                                "\"GPU-limited\" from 90 % on.")},
            {tr("GPU max (est.)"),
             tr("1000 / GPU time: the frame rate the GPU could render at if nothing else "
                "waited. An estimate at the clocks the GPU ran at (below): with a frame limiter or "
                "vsync the GPU idles, clocks down, and each frame takes longer, so the estimate is "
                "then low.")},
            {tr("Busiest thread"), tr("The thread of the application that used the most CPU time in "
                                      "the last sample, in % of one core, with its name. Near 100 % "
                                      "it may limit the frame rate. Red above 90 %.")},
            {tr("Application CPU"), tr("The CPU time of all threads of the application, in cores.")},
            {tr("Waiting for images"),
             tr("The median time per frame the presenting thread waited in vkAcquireNextImageKHR "
                "over 10 s: with vsync most of the frame when the GPU is faster than the "
                "display.")},
        };
        for (const auto &[label, tip] : tiles) {
            m_kpis.push_back(new KpiTile(label, tip, kpis));
            flow->addWidget(m_kpis.back());
        }
        layout->addWidget(kpis);

        m_framesStack = new QStackedWidget(m_framesPage);
        // Without an application: a note in a card, centred in the page.
        auto *empty = new QWidget(m_framesStack);
        auto *emptyLayout = new QVBoxLayout(empty);
        emptyLayout->setContentsMargins(20, 16, 20, 20);
        auto *note = new NoteCard(QString(), QString(), empty);
        m_framesNote = note;
        // Centred by stretches, not by alignment, so the wrapped text gets
        // its height for the width.
        auto *row = new QHBoxLayout;
        row->addStretch(1);
        row->addWidget(note, 100);
        row->addStretch(1);
        emptyLayout->addStretch(1);
        emptyLayout->addLayout(row);
        emptyLayout->addStretch(2);
        m_framesStack->addWidget(empty);
        m_framesStack->addWidget(m_framesDetail);
        layout->addWidget(m_framesStack, 1);

        auto *scroll = new QScrollArea(this);
        scroll->setWidget(m_framesPage);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        m_pages->addWidget(scroll);
        m_details.push_back(m_framesDetail);
        m_sidebar->addEntry(tr("Frames"), int(Category::Frames));
        buildBottleneckPage();
        updateClients();
    }

    // Reference charts: (page, label, source page, series of the source).
    auto find = [this](const QString &title) -> DetailView * {
        for (auto *d : m_details) {
            if (d->card()->title() == title)
                return d;
        }
        return nullptr;
    };
    struct Ref
    {
        QString page, label, source;
        std::vector<int> only;
    };
    const Ref refs[] = {
        {tr("Power"), tr("GPU clock"), tr("Clocks"), {0}},
        {tr("Power"), tr("Utilization"), tr("Utilization"), {0}},
        {tr("Clocks"), tr("Utilization"), tr("Utilization"), {0}},
        {tr("Clocks"), tr("Power"), tr("Power"), {0}},
        {tr("Temperature"), tr("Fans"), tr("Fans"), {}},
        {tr("Temperature"), tr("Power"), tr("Power"), {0}},
        {tr("Utilization"), tr("GPU clock"), tr("Clocks"), {0}},
        {tr("Memory"), tr("Driver events"), tr("Driver events"), {}},
        {tr("PCIe"), tr("Video memory"), tr("Memory"), {0}},
        {tr("PCIe"), tr("Utilization"), tr("Utilization"), {0}},
        {tr("Driver events"), tr("PCIe RX"), tr("PCIe"), {0}},
        {tr("Driver events"), tr("Video memory"), tr("Memory"), {0}},
        {tr("Frames"), tr("Utilization"), tr("Utilization"), {0}},
        {tr("Frames"), tr("GPU clock"), tr("Clocks"), {0}},
        {tr("Frames"), tr("Power"), tr("Power"), {0}},
    };
    for (const Ref &r : refs) {
        DetailView *page = find(r.page), *source = find(r.source);
        if (!page || !source)
            continue;
        // Without the GPU's sensor the first series is the CPU's or the RAM.
        QString label = r.label;
        if (label == tr("GPU clock") && !m_gpuClockGhz)
            label = tr("CPU clock");
        else if (label == tr("Video memory") && !m_vramStore)
            label = tr("RAM");
        page->addReference(label, source->card(), r.only, source->series().front());
    }

    // The Fans page: the temperatures the fans answer to, in groups with a
    // chip each: Chips (GPU, CPU package, PECI), Board (the Super I/O's
    // plausible inputs), Drives (where there are).
    if (auto *fans = find(tr("Fans"))) {
        m_tempsRefCard = new SensorCard(tr("Temperatures"), QString(), Category::Temperature, this);
        m_tempsRefCard->hide();
        m_tempsRefCard->chart()->setRange(20, 100, tr("°C"));
        std::vector<int> groups[3];
        std::vector<DetailView::Series> values[3];
        auto add = [&](int group, const SeriesStore *store, Category color, const QString &name) {
            groups[group].push_back(int(m_tempsRefCard->chart()->series().size()));
            m_tempsRefCard->chart()->addSeries({store, color, ChartSeries::Kind::Gauge, false});
            values[group].push_back({name, store, tr("°C"), 1});
        };
        if (auto *temp = find(tr("Temperature")))
            add(0, temp->series().front().store, Category::Temperature, tr("GPU"));
        if (m_cpuSensors.hasTemperature())
            add(0, m_cpuTempStore, Category::Clock, tr("CPU package"));
        static const Category colors[] = {Category::Bus, Category::FixHits, Category::UtilizationAlt,
                                          Category::Memory, Category::FanAlt, Category::ClockAlt};
        size_t n = 0;
        for (size_t i = 0; i < m_systemTemps->sensors().size(); ++i) {
            const auto &sensor = m_systemTemps->sensors()[i];
            if (sensor.visible)
                add(int(sensor.group), m_systemTempStores[i], colors[n++ % 6], QString::fromStdString(sensor.name));
        }
        const QString labels[] = {tr("Chips"), tr("Board"), tr("Drives")};
        for (int g = 0; g < 3; ++g) {
            // Its figure: the CPU package for Chips, else the group's first.
            if (!groups[g].empty())
                fans->addReference(labels[g], m_tempsRefCard, groups[g], values[g][g == 0 && values[g].size() > 1 ? 1 : 0]);
        }
    }

    // State strips: clock event reasons, thermal ones only for Temperature,
    // the performance state, the PCIe link.
    auto reasons = [&](bool thermalOnly) {
        std::vector<StateStrip::Row> rows;
        for (const auto &r : m_reasonLeds) {
            if (thermalOnly && r.bit != NvmlReason::SwThermal && r.bit != NvmlReason::HwThermal)
                continue;
            rows.push_back({r.name, r.store, r.color, StateStrip::Row::Kind::Share});
        }
        return rows;
    };
    const StateStrip::Row pstate{tr("P-state"), m_pstateStore, Category::Clock,
                                 StateStrip::Row::Kind::PState};
    const StateStrip::Row link{tr("PCIe link"), m_linkStore, Category::Bus,
                               StateStrip::Row::Kind::Link};
    if (m_nvmlState == NvmlState::Ok) {
        if (auto *d = find(tr("Power")))
            d->addStateStrip(reasons(false));
        if (auto *d = find(tr("Clocks"))) {
            auto rows = reasons(false);
            rows.push_back(pstate);
            d->addStateStrip(rows);
        }
        if (auto *d = find(tr("Temperature")))
            d->addStateStrip(reasons(true));
        if (auto *d = find(tr("Utilization")))
            d->addStateStrip({pstate});
        if (auto *d = find(tr("Frames"))) {
            auto rows = reasons(false);
            rows.push_back(pstate);
            d->addStateStrip(rows);
        }
    }
    if (auto *d = find(tr("PCIe")))
        d->addStateStrip({link});

    // Clicking an LED opens the page of its cause: power reasons Power,
    // thermal ones Temperature, the other reasons Clocks, the counters
    // Driver events.
    auto pageOf = [this](const QString &title) {
        for (size_t i = 0; i < m_details.size(); ++i) {
            if (m_details[i]->card()->title() == title)
                return int(i) + 1;
        }
        return -1;
    };
    m_leds->onClick = [this, pageOf](int item) {
        QString title;
        for (const auto &r : m_reasonLeds) {
            if (r.led == item)
                title = r.color == Category::Power         ? tr("Power")
                        : r.color == Category::Temperature ? tr("Temperature")
                                                            : tr("Clocks");
        }
        for (const auto &src : m_counters) {
            if (src.led == item)
                title = tr("Driver events");
        }
        if ((item == m_cpuThermLed || item == m_cpuPowerLed) && item >= 0)
            title = tr("CPU");
        if (item == m_fanStopLed && item >= 0)
            title = tr("Fans");
        if (const int page = title.isEmpty() ? -1 : pageOf(title); page > 0)
            showPage(page);
    };
    m_leds->setCursor(Qt::PointingHandCursor);

    // Settings, pinned to the bottom of the sidebar.
    {
        m_pages->addWidget(buildSettingsPage());
        m_settingsPage = m_pages->count() - 1;
        QIcon gear = QIcon::fromTheme(QStringLiteral("configure"));
        if (gear.isNull())
            gear = QIcon::fromTheme(QStringLiteral("preferences-system"));
        m_sidebar->addBottomEntry(tr("Settings"), gear);
    }
    buildSidebarStatus(pageOf);
    relayoutGrid();
    // Once the dynamic lines (the system's fans) had time to show.
    QTimer::singleShot(5000, this, [this]() { checkHeadValues(); });

    for (size_t i = 0; i < m_details.size(); ++i) {
        if (m_details[i]->card()->title().compare(m_options.page, Qt::CaseInsensitive) == 0)
            showPage(int(i) + 1);
    }
    if (m_options.page.compare(tr("Bottleneck"), Qt::CaseInsensitive) == 0)
        showPage(bottleneckPage());
    if (m_options.page.compare(tr("Settings"), Qt::CaseInsensitive) == 0)
        showPage(m_settingsPage);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    // Three columns of cards on a wide overview, so a Full HD screen shows
    // all of them, the Frames card included, without scrolling.
    if (watched == m_overviewScroll && event->type() == QEvent::Resize && m_detailsBuilt
        && gridColumns() != m_gridColumns)
        QTimer::singleShot(0, this, [this]() { relayoutGrid(); });
    if (watched == m_status && event->type() == QEvent::Resize)
        updateStatusLayout();
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateStatusLayout()
{
    // Everything at full width: the LEDs with full labels, the sources with
    // names, the long self CPU text. Short of that the sources and the self
    // text shrink first; the LEDs then shorten their labels by themselves.
    const QFontMetrics fm = m_self->fontMetrics();
    const QMargins margins = m_status->layout()->contentsMargins();
    const double fixed = margins.left() + margins.right() + 4 * 10 + 2 * 3;
    // The LEDs and badges, the sources, then the self CPU text.
    const double full = fixed + m_alarms->fullWidth() + m_sources->fullWidth()
                        + fm.horizontalAdvance(tr("self CPU 100.0 %"));
    const bool compact = m_status->width() < full;
    if (compact == m_compactStatus && m_self->minimumWidth() > 0)
        return;
    m_compactStatus = compact;
    m_sources->setShowNames(!compact);
    m_self->setMinimumWidth(fm.horizontalAdvance(compact ? tr("100.0 %") : tr("self CPU 100.0 %")));
    updateSelfText();
}

void MainWindow::updateSelfText()
{
    if (std::isnan(m_selfShare))
        return;
    m_self->setText(m_compactStatus ? tr("%1 %").arg(m_selfShare, 0, 'f', 1)
                                    : tr("self CPU %1 %").arg(m_selfShare, 0, 'f', 1));
}

void MainWindow::updateMinimumWidth()
{
    // Never narrower than the status bar in its most compact form (LEDs
    // alone, sources as LEDs, the short self CPU text), nor than the header
    // next to the collapsed sidebar; the pages scroll.
    const QMargins margins = m_status->layout()->contentsMargins();
    const int status = margins.left() + margins.right() + 4 * 10 + 2 * 3
                       + m_alarms->minimumSizeHint().width()
                       + int(std::ceil(m_sources->compactWidth()))
                       + m_self->fontMetrics().horizontalAdvance(tr("100.0 %"));
    const int width = std::max(status, Sidebar::collapsedWidth() + m_header->minimumSizeHint().width());
    if (minimumWidth() != width)
        setMinimumWidth(width);
}

void MainWindow::startNvml()
{
    if (m_gpuDevice.driver != "nvidia" || m_gpuDevice.pci.empty()) {
        m_nvmlState = NvmlState::Unavailable;
        m_nvmlInfo = m_gpuDevice.pci.empty() ? tr("No PCI address of the GPU") : tr("Not an NVIDIA GPU");
        buildDetails();
        return;
    }
    m_nvml = NvmlWorker::start(m_gpuDevice.pci, this);
    connect(m_nvml, &NvmlWorker::opened, this,
            [this](bool ok, const QString &error, int fans, const QStringList &report,
                   const QString &name) {
                if (m_gpuName.isEmpty() && !name.isEmpty()) {
                    m_gpuName = QString::fromStdString(shortModelName(name.toStdString()));
                    updateDeviceLabel();
                }
                m_nvmlState = ok ? NvmlState::Ok : NvmlState::Unavailable;
                m_nvmlInfo = ok ? report.join(QLatin1Char('\n')) : error;
                for (const auto &r : m_reasonLeds)
                    m_leds->setLedVisible(r.led, ok);
                if (ok)
                    addNvmlCards(fans);
                buildDetails();
                updateMinimumWidth();
                updateStatus();
            });
    connect(m_nvml, &NvmlWorker::sampled, this, &MainWindow::nvmlSampled);
}

void MainWindow::buildLeds()
{
    using namespace NvmlReason;
    // From the comments of nvml.h where NVIDIA documents a reason; board
    // limit and reliability it names only, so those say what is known.
    const std::tuple<uint64_t, QString, QString, Category, QString> reasons[] = {
        {GpuIdle, tr("GPU idle"), tr("IDLE"), Category::Clock,
         tr("Nothing runs on the GPU, so the clocks drop to the idle state. Normal "
            "on the desktop and between bursts of work.")},
        {ApplicationsClocks, tr("App clocks"), tr("APP"), Category::Clock,
         tr("The clocks are held at the application clocks set with nvidia-smi "
            "(--applications-clocks). Not used by current drivers on GeForce cards.")},
        {SwPowerCap, tr("SW power cap"), tr("PWR"), Category::Power,
         tr("The driver's power algorithm keeps the clocks below what is asked for, "
            "to stay within the power limit. Normal under heavy load; a lower power "
            "limit makes it show earlier.")},
        {HwSlowdown, tr("HW slowdown"), tr("HWS"), Category::Clock,
         tr("The hardware cut the clocks by half or more: temperature too high, an "
            "external power brake signal (e.g. from the power supply) or the fast "
            "trigger against overcurrent. NVIDIA notes it may also show briefly "
            "during P-state or clock changes.")},
        {SyncBoost, tr("Sync boost"), tr("SYNC"), Category::Clock,
         tr("The clocks follow a sync boost group of several GPUs, set with "
            "nvidia-smi. Not seen on a single desktop GPU.")},
        {SwThermal, tr("SW thermal"), tr("STH"), Category::Temperature,
         tr("The driver lowers the clocks to keep the GPU and memory below their "
            "maximum operating temperature. Points to cooling: fan curve, airflow, "
            "dust.")},
        {HwThermal, tr("HW thermal"), tr("HTH"), Category::Temperature,
         tr("The hardware cut the clocks by half or more because the temperature "
            "was too high. Should not happen with working cooling.")},
        {HwPowerBrake, tr("HW power brake"), tr("BRK"), Category::Power,
         tr("The hardware cut the clocks by half or more because an external power "
            "brake was asserted, e.g. by the power supply or the system. Points to "
            "the power delivery.")},
        {DisplayClocks, tr("Display clocks"), tr("DISP"), Category::Clock,
         tr("The clocks are limited by the current display clock setting.")},
        {BoardLimit, tr("Board limit"), tr("BRD"), Category::Power,
         tr("A limit of the board rather than the GPU, e.g. of the voltage "
            "regulators or the input power. Rare; NVIDIA does not document the "
            "exact source.")},
        {Reliability, tr("Reliability"), tr("REL"), Category::Clock,
         tr("The reliability voltage limit: the GPU runs at the highest voltage "
            "NVIDIA allows for longevity, so the clocks stop at the top of the "
            "voltage/frequency curve. Normal under full, unlimited load; NVIDIA "
            "names it without further documentation.")},
    };
    for (const auto &[bit, name, shortName, category, description] : reasons) {
        ReasonLed r{bit, name, description, Activity(), -1, newStore(), category};
        r.led = m_leds->addLed(name, shortName, category);
        m_leds->setLedVisible(r.led, false);    // until NVML is open
        m_reasonLeds.push_back(std::move(r));
    }
    for (auto &src : m_counters) {
        const bool fix = src.name == QLatin1String("fix_hits");
        src.led = m_leds->addLed(src.name, fix ? tr("FIX") : tr("VRAM"),
                                 fix ? Category::FixHits : Category::Pressure, 1);
    }
    if (m_cpuSensors.hasThrottle())
        m_cpuThermLed = m_leds->addLed(tr("CPU thermal"), tr("CPU THERM"), Category::Temperature, 2);
    if (m_cpuSensors.hasPower() && !std::isnan(m_cpuSensors.longTermLimit()))
        m_cpuPowerLed = m_leds->addLed(tr("CPU power limit"), tr("CPU PWR"), Category::Power, 2);
    if (!m_systemFans->fans().empty())
        m_fanStopLed = m_leds->addLed(tr("Fan stopped"), tr("FAN"), Category::Pressure, 2);
    m_pstateStore = newStore();
    m_linkStore = newStore();
    m_leds->setToolTipProvider([this](int item) { return ledToolTip(item); });

    m_pciDir = m_gpuDevice.pciDir;
}

void MainWindow::addNvmlCards(int fans)
{
    // New cards follow the Avg button.
    auto addCard = [this](const QString &title, const QString &source, Category color) {
        SensorCard *card = MainWindow::addCard(title, source, color);
        card->chart()->setShowAverage(m_showAverage);
        return card;
    };
    const QString nvml = QStringLiteral("NVML");

    m_pcieCard = addCard(tr("PCIe"), nvml, Category::Bus);
    m_rxStore = newStore();
    m_txStore = newStore();
    m_pcieCard->chart()->addSeries({m_rxStore, Category::Bus, ChartSeries::Kind::Gauge, false});
    m_pcieCard->chart()->addSeries({m_txStore, Category::Clock, ChartSeries::Kind::Gauge, false});
    m_pcieCard->chart()->setRange(0, 0, tr("MB/s"));
    setAverageSource(m_pcieCard, {m_rxStore}, tr("MB/s"), 1, false);
    m_averages.back().second = m_txStore;
    m_pcieCard->reserveValueWidth(QStringLiteral("25000.0"));
    m_pcieCard->setSeriesKeys(tr("RX"), tr("Received by the GPU"), tr("TX"),
                              Category::Clock, tr("Sent by the GPU"));

    m_nvmlFans = fans;
}

void MainWindow::addFansCard()
{
    const bool system = std::any_of(m_systemFans->fans().begin(), m_systemFans->fans().end(),
                                    [](const SystemFans::Fan &f) { return !f.hidden; });
    if (m_nvmlFans == 0 && !system)
        return;
    QStringList chips;
    for (const auto &f : m_systemFans->fans()) {
        if (!f.hidden && !chips.contains(QString::fromStdString(f.chip)))
            chips << QString::fromStdString(f.chip);
    }
    const QString source = m_nvmlFans && system ? tr("GPU: NVML · System: %1").arg(chips.join(QStringLiteral(", ")))
                           : m_nvmlFans         ? QStringLiteral("NVML")
                                                : chips.join(QStringLiteral(", "));
    // The card's colour is that of the first fan, whose value it shows.
    const Category colors[] = {Category::Temperature, Category::FanAlt};
    m_fanCard = addCard(tr("Fans"), source, colors[0]);
    m_fanCard->chart()->setShowAverage(m_showAverage);
    for (int i = 0; i < m_nvmlFans; ++i) {
        m_fanStores.push_back(newStore());
        m_fanCard->chart()->addSeries({m_fanStores.back(), colors[i % 2], ChartSeries::Kind::Gauge, false});
    }
    if (m_nvmlFans > 0) {
        m_fanCard->chart()->setRange(0, 100, tr("%"));
        setAverageSource(m_fanCard, {m_fanStores.front()}, tr("%"), 0, false);
        if (m_nvmlFans > 1) {
            m_averages.back().second = m_fanStores[1];
            m_fanCard->setSeriesKeys(tr("GPU fan 1"), QString(), tr("GPU fan 2"), colors[1], QString());
        }
        // The system's fans in rpm on the right.
        m_fanCard->chart()->setRightRange(0, 0, tr("rpm"), true);
    } else {
        m_fanCard->chart()->setRange(0, 0, tr("rpm"), true);
        setAverageSource(m_fanCard, {m_systemFanStores.front()}, tr("rpm"), 0, false);
    }
    for (size_t i = 0; i < m_systemFans->fans().size(); ++i) {
        if (m_systemFans->fans()[i].visible())
            showSystemFan(i);
    }
}

void MainWindow::showSystemFan(size_t fan)
{
    if (!m_fanCard || m_systemFanShown[fan])
        return;
    m_systemFanShown[fan] = true;
    static const Category colors[] = {Category::Bus, Category::FixHits, Category::UtilizationAlt,
                                      Category::Memory, Category::Clock};
    const size_t n = size_t(std::count(m_systemFanShown.begin(), m_systemFanShown.end(), true)) - 1;
    // Without GPU fans the first takes the card's colour.
    const Category color = !m_nvmlFans && n == 0 ? Category::Temperature : colors[n % 5];
    m_systemFanColors[fan] = color;
    m_fanCard->chart()->addSeries({m_systemFanStores[fan], color, ChartSeries::Kind::Gauge, m_nvmlFans > 0});
}

void MainWindow::sampleSystemFans(int64_t now)
{
    // Once a second: the Super I/O drivers refresh about that often.
    if (m_systemFanStores.empty() || m_fanTick++ % 4 != 0)
        return;
    m_systemFans->read(m_systemFanRpm);
    const int64_t interval = 4 * kSampleMs * int64_t(1000000);
    QStringList lines;
    bool stopped = false;
    for (size_t i = 0; i < m_systemFanStores.size(); ++i) {
        if (m_systemFans->fans()[i].visible() && m_systemFanRpm[i] == 0 && m_cpuSample.packageTemp >= 70)
            stopped = true;
        m_systemFanStores[i]->add(now, m_systemFanRpm[i], interval);
        const SystemFans::Fan &f = m_systemFans->fans()[i];
        if (!f.visible())
            continue;
        showSystemFan(i);
        lines << tr("%1: %2 rpm").arg(QString::fromStdString(f.name), number(m_systemFanRpm[i]));
    }
    m_fanStopActivity.add(now, stopped, interval);
    // The board's temperatures, for the Fans page.
    if (m_systemTemps) {
        m_systemTemps->read(m_systemTempValues);
        for (size_t i = 0; i < m_systemTempStores.size(); ++i)
            m_systemTempStores[i]->add(now, m_systemTempValues[i], interval);
    }
    updateSensorSettingValues();
    if (!m_fanCard)
        return;
    m_fanCard->setToolTip(lines.join(QLatin1Char('\n')));
    // A figure for every fan's line: after the GPU's fans the third large
    // value, then small ones; smoothed as the other values.
    std::vector<SensorCard::Extra> extras;
    bool first = true;
    for (size_t i = 0; i < m_systemFanStores.size(); ++i) {
        const SystemFans::Fan &f = m_systemFans->fans()[i];
        if (!f.visible())
            continue;
        const QString name = QString::fromStdString(f.name);
        const QString key = QStringLiteral("sysfan-") + QString::fromStdString(f.chip + f.channel);
        const QString value = number(smooth(key.toLatin1().constData(), m_systemFanRpm[i], now), 1);
        if (first && m_nvmlFans == 0) {
            m_fanCard->setValue(value, tr("rpm"));
        } else if (first && m_nvmlFans >= 2) {
            if (!m_systemFanThird) {
                m_fanCard->setThirdKey(name, m_systemFanColors[i], tr("A fan of the system (hwmon)"));
                m_systemFanThird = true;
            }
            m_fanCard->setThirdValue(value, tr("rpm"));
        } else {
            extras.push_back({name, m_systemFanColors[i], value, tr("rpm")});
        }
        first = false;
    }
    m_fanCard->setExtraValues(extras);
}

QString MainWindow::sensorsConfigPath() const
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + QStringLiteral("/ogkm/gpuwatch-sensors.conf");
}

void MainWindow::watchConfig()
{
    m_configWatcher = new QFileSystemWatcher(this);
    m_configTimer = new QTimer(this);
    m_configTimer->setSingleShot(true);
    m_configTimer->setInterval(300);
    connect(m_configTimer, &QTimer::timeout, this, &MainWindow::reloadConfig);
    auto changed = [this]() { m_configTimer->start(); };
    connect(m_configWatcher, &QFileSystemWatcher::fileChanged, this, changed);
    connect(m_configWatcher, &QFileSystemWatcher::directoryChanged, this, changed);
    const QString settings = QSettings().fileName();
    for (const QString &dir : {QFileInfo(settings).absolutePath(), QFileInfo(sensorsConfigPath()).absolutePath()}) {
        if (QFileInfo::exists(dir) && !m_configWatcher->directories().contains(dir))
            m_configWatcher->addPath(dir);
    }
    for (const QString &file : {settings, sensorsConfigPath(), layerConfigPath()}) {
        if (QFileInfo::exists(file))
            m_configWatcher->addPath(file);
    }
}

void MainWindow::reloadConfig()
{
    // A file replaced by renaming drops out of the watcher: again.
    for (const QString &file : {QSettings().fileName(), sensorsConfigPath(), layerConfigPath()}) {
        if (QFileInfo::exists(file) && !m_configWatcher->files().contains(file))
            m_configWatcher->addPath(file);
    }
    // Changes on the open Settings page win over the files.
    mergeOutsideSettings();
    // gpuwatch.conf: what the header's buttons set.
    QSettings settings;
    settings.sync();
    const int hz = settings.value(QStringLiteral("redrawRate"), 4).toInt();
    if (m_redrawTimer->interval() != 1000 / std::max(hz, 1))
        setRedrawRate(hz);
    const bool smooth = settings.value(QStringLiteral("smooth"), false).toBool();
    if (m_smoothButton->isChecked() != smooth)
        m_smoothButton->setChecked(smooth);
    const bool average = settings.value(QStringLiteral("average"), true).toBool();
    if (m_averageButton->isChecked() != average)
        m_averageButton->setChecked(average);
    if (m_keepAbove->isAvailable()) {
        const bool above = settings.value(QStringLiteral("keepAbove"), false).toBool();
        if (m_pin->isChecked() != above)
            m_pin->setChecked(above);
    }
    const QString scheme = settings.value(QStringLiteral("colorScheme")).toString();
    const ColorScheme wanted = scheme == QLatin1String("light")  ? ColorScheme::Light
                               : scheme == QLatin1String("dark") ? ColorScheme::Dark
                                                                 : ColorScheme::Auto;
    if (wanted != m_scheme)
        setColorScheme(wanted);
    // gpuwatch-sensors.conf: names and visibility of the system's fans. A
    // fan newly shown gets its line; one newly hidden keeps it until the
    // next start, its figure goes.
    QFile file(sensorsConfigPath());
    const QByteArray text = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    if (text != m_sensorsConfig) {
        m_sensorsConfig = text;
        m_systemFans->applyConfig(text.toStdString());
        m_systemFanThird = false;
        for (size_t i = 0; i < m_systemFans->fans().size(); ++i) {
            if (m_systemFans->fans()[i].visible())
                showSystemFan(i);
        }
        rebuildSensorSettings();
    }
    syncSettingsPage();
}

void MainWindow::checkHeadValues() const
{
    for (const SensorCard *card : m_cards) {
        const int lines = int(card->chart()->series().size());
        if (card->isVisibleTo(card->parentWidget()) && lines > card->valueCount())
            qWarning("gpuwatch: card %s has %d lines but %d figures", qPrintable(card->title()), lines,
                     card->valueCount());
    }
}

void MainWindow::buildCpuPage()
{
    if (!m_cpuSensors.hasTemperature() && !m_cpuSensors.hasThrottle())
        return;
    // Hidden source cards: the page's chart and its references.
    m_cpuPageCard = new SensorCard(tr("CPU"), tr("coretemp · cpufreq"), Category::Temperature, this);
    m_cpuPageCard->hide();
    m_cpuPageCard->chart()->setShowAverage(m_showAverage);
    // One quantity per chart: the temperatures here, the clocks, the
    // power and the fans as references.
    m_cpuPageCard->chart()->addSeries({m_cpuTempStore, Category::Temperature, ChartSeries::Kind::Gauge, false});
    m_cpuPageCard->chart()->addSeries({m_cpuCoreTempStore, Category::FanAlt, ChartSeries::Kind::Gauge, false});
    m_cpuPageCard->chart()->setRange(20, 100, tr("°C"));
    m_cpuPageCard->reserveValueWidth(QStringLiteral("100.0"));
    m_cpuPageCard->setSeriesKeys(tr("Package"), tr("CPU package temperature (coretemp)"), tr("Hottest core"),
                                 Category::FanAlt, tr("The hottest core (coretemp)"));
    m_cpuPowerCard = new SensorCard(tr("CPU power"), tr("RAPL"), Category::Power, this);
    m_cpuPowerCard->hide();
    m_cpuPowerCard->chart()->addSeries({m_cpuPowerStore, Category::Power, ChartSeries::Kind::Gauge, false});
    m_cpuPowerCard->chart()->setRange(0, 0, tr("W"), true);
    m_cpuCoreCard = new SensorCard(tr("Clock"), tr("cpufreq"), Category::Clock, this);
    m_cpuCoreCard->hide();
    m_cpuCoreCard->chart()->addSeries({m_cpuClockStore, Category::Clock, ChartSeries::Kind::Gauge, false});
    m_cpuCoreCard->chart()->addSeries({m_cpuClockMaxStore, Category::ClockAlt, ChartSeries::Kind::Gauge, false});
    m_cpuCoreCard->chart()->setRange(0, 0, tr("MHz"), true);

    std::vector<DetailView::Series> series = {
        {tr("Package"), m_cpuTempStore, tr("°C"), 1},
        {tr("Hottest core"), m_cpuCoreTempStore, tr("°C"), 1},
        {tr("Mean clock"), m_cpuClockStore, tr("MHz"), 0},
        {tr("Highest clock"), m_cpuClockMaxStore, tr("MHz"), 0},
        {tr("Package power"), m_cpuPowerStore, tr("W"), 1},
        {tr("Package throttled"), m_cpuPackageThrottleStore, tr("%"), 1, false, 100.0},
        {tr("Core throttled"), m_cpuCoreThrottleStore, tr("%"), 1, false, 100.0},
    };
    m_cpuDetail = new DetailView(m_cpuPageCard, std::move(series), this);
    m_cpuDetail->card()->chart()->setShowAverage(m_showAverage);
    m_cpuDetail->addReference(tr("Clock"), m_cpuCoreCard, {}, m_cpuDetail->series()[2]);
    if (m_cpuSensors.hasPowerZone())
        m_cpuDetail->addReference(tr("Power"), m_cpuPowerCard, {0}, m_cpuDetail->series()[4]);
    if (m_fanCard && !m_fanCard->chart()->series().empty()) {
        // The first line: the GPU's first fan in %, else a system fan in rpm.
        const QString unit = m_nvmlFans > 0 ? tr("%") : tr("rpm");
        m_cpuDetail->addReference(tr("Fans"), m_fanCard, {},
                                  {tr("Fans"), m_fanCard->chart()->series().front().store, unit, 0});
    }
    // Throttling as a strip: the share of each bucket the package and the
    // most throttled core were held back.
    if (m_cpuSensors.hasThrottle())
        m_cpuDetail->addStateStrip({{tr("Package throttled"), m_cpuPackageThrottleStore, Category::Temperature,
                                     StateStrip::Row::Kind::Share},
                                    {tr("Core throttled"), m_cpuCoreThrottleStore, Category::Pressure,
                                     StateStrip::Row::Kind::Share}});
    auto *scroll = new QScrollArea(this);
    scroll->setWidget(m_cpuDetail);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_pages->addWidget(scroll);
    m_details.push_back(m_cpuDetail);
    m_sidebar->addEntry(tr("CPU"), int(Category::Clock));
}

namespace {

QString readProcFile(const char *path)
{
    QFile file{QString::fromLatin1(path)};
    return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readAll()) : QString();
}

// Page cache refaults per second at which the cache counts as too small:
// pages evicted from it come back soon after, about 4 MiB/s with 4 KiB
// pages.
constexpr double kRefaultsPerSecond = 1000;
// Above this fragmentation (free memory not in 2 MiB blocks, %) huge
// pages and large allocations wait for compaction. After a long uptime
// with the memory in use it stays there, so the tile is yellow only
// while that costs: compaction stalls or THP fallbacks at the same time.
constexpr double kFragmentedAbove = 90;

} // namespace

QWidget *MainWindow::buildMemoryPage(DetailView *detail)
{
    // References, one quantity each, from hidden source cards.
    // The table row of the same store gives the reference its statistics.
    auto ref = [&](const QString &label, SeriesStore *store, const QString &unit, Category color) {
        const auto &rows = detail->series();
        auto row = std::find_if(rows.begin(), rows.end(), [store](const DetailView::Series &s) { return s.store == store; });
        auto *card = new SensorCard(label, QString(), color, this);
        card->hide();
        card->chart()->addSeries({store, color, ChartSeries::Kind::Gauge, false});
        card->chart()->setRange(0, 0, unit, true);
        m_memoryRefCards.push_back(card);
        detail->addReference(label, card, {0}, *row);
    };
    ref(tr("Page cache"), m_cacheStore, tr("GiB"), Category::Clock);
    ref(tr("Dirty"), m_dirtyStore, tr("MiB"), Category::Power);
    ref(tr("Free"), m_freeStore, tr("GiB"), Category::Utilization);
    ref(tr("Swap"), m_swapStore, tr("GiB"), Category::ClockAlt);
    ref(tr("Refaults"), m_refaultStore, tr("/s"), Category::Power);
    ref(tr("Pressure"), m_memPsiStore, tr("%"), Category::Pressure);
    ref(tr("Major faults"), m_majorStore, tr("/s"), Category::Pressure);
    ref(tr("Fragmentation"), m_fragStore, tr("%"), Category::Memory);

    // Health above the chart: what holds allocations up.
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *tiles = new QWidget(page);
    auto *flow = new FlowLayout(tiles, 8);
    flow->setContentsMargins(20, 12, 20, 0);
    const std::pair<QString, QString> health[] = {
        {tr("Fragmentation"),
         tr("The share of free memory not available as 2 MiB blocks (below order 9, Normal zone of "
            "/proc/buddyinfo). High: free memory is in small pieces, and huge pages and large "
            "allocations wait for compaction. Yellow above 90 % while compaction stalls or THP "
            "fallbacks occur; without them it costs nothing.")},
        {tr("Compaction stalls"),
         tr("Allocations that had to compact memory before they got it (compact_stall of "
            "/proc/vmstat), per second over 10 s. Yellow above 0.")},
        {tr("THP fallbacks"),
         tr("Page faults that wanted a transparent huge page and got small pages instead "
            "(thp_fault_fallback), per second over 10 s. Yellow above 0.")},
        {tr("Cache refaults"),
         tr("Pages evicted from the page cache that were read again (workingset_refault_file), per "
            "second. Yellow from 1000/s: the cache is too small for the working set.")},
        {tr("Memory pressure"),
         tr("The share of time tasks waited for memory (/proc/pressure/memory, some).")},
    };
    for (const auto &[label, tip] : health) {
        m_memoryTiles.push_back(new KpiTile(label, tip, tiles));
        m_memoryTiles.back()->setWarnColor(Category::Power);
        flow->addWidget(m_memoryTiles.back());
    }
    layout->addWidget(tiles);
    layout->addWidget(detail, 1);
    return page;
}

void MainWindow::sampleMemory(int64_t now)
{
    const int64_t interval = kSampleMs * int64_t(1000000);
    using namespace memstats;
    m_mem = parseMemInfo(readProcFile("/proc/meminfo").toStdString());
    const VmStat vm = parseVmStat(readProcFile("/proc/vmstat").toStdString());
    m_buddy = parseBuddyInfo(readProcFile("/proc/buddyinfo").toStdString());
    const double seconds = m_lastVmNs && now > m_lastVmNs ? double(now - m_lastVmNs) / 1e9 : 0;
    auto rate = [&](uint64_t cur, uint64_t last) { return seconds > 0 && cur >= last ? double(cur - last) / seconds : NAN; };
    const double refaults = rate(vm.refaultFile, m_lastVm.refaultFile);
    m_ramStore->add(now, m_mem.used(), interval);
    m_ramTotalStore->add(now, m_mem.total, interval);
    m_availStore->add(now, m_mem.available, interval);
    m_cacheStore->add(now, m_mem.cache(), interval);
    m_dirtyStore->add(now, (m_mem.dirty + m_mem.writeback) * 1024, interval);
    m_freeStore->add(now, m_mem.free, interval);
    m_swapStore->add(now, m_mem.swapUsed(), interval);
    m_refaultStore->add(now, refaults, interval);
    m_majorStore->add(now, rate(vm.majorFaults, m_lastVm.majorFaults), interval);
    // Fragmentation: free memory not in blocks of 2 MiB or more, high is bad.
    const double frag = 100 - fragmentationHealth(m_buddy);
    m_fragStore->add(now, frag, interval);
    m_compactStore->add(now, rate(vm.compactStall, m_lastVm.compactStall), interval);
    m_thpStore->add(now, rate(vm.thpFallback, m_lastVm.thpFallback), interval);
    const PressureSource::Share pressure = m_memoryPressure.sample(now);
    const double psi = 100 * pressure.some;
    m_memPsiStore->add(now, psi, interval);
    m_memPsiFullStore->add(now, 100 * pressure.full, interval);
    m_lastVm = vm;
    m_lastVmNs = now;

    // The last 10 s for swap growth and the rates of the tiles.
    m_memoryHistory.push_back({now, m_mem.swapUsed(), vm.compactStall, vm.thpFallback});
    while (m_memoryHistory.size() > 1 && now - m_memoryHistory.front().t > 10'000'000'000LL)
        m_memoryHistory.pop_front();
    const MemoryPoint &first = m_memoryHistory.front();
    const double window = double(now - first.t) / 1e9;
    const double compact = window > 0 ? double(vm.compactStall - first.compact) / window : 0;
    const double thp = window > 0 ? double(vm.thpFallback - first.thp) / window : 0;
    const bool swapGrows = m_mem.swapUsed() > first.swap + 0.01;

    const double refaultsS = smooth("mem-refaults", refaults, now);
    const QString yellow = Theme::fromPalette(palette()).color(Category::Power).name();
    auto mark = [&](const QString &text, bool on) {
        return on ? QStringLiteral("<span style=\"color:%1\">%2</span>").arg(yellow, text) : text;
    };
    if (m_memoryCard) {
        if (m_ramSlot == 0)
            m_memoryCard->setValue(number(m_mem.used(), 1), tr("GiB"));
        else
            m_memoryCard->setSecondValue(number(m_mem.used(), 1), tr("GiB"));
        QString note = tr("of %1").arg(number(m_mem.total, 0));
        note += QStringLiteral(" · ")
                + mark(tr("cache %1").arg(number(m_mem.cache(), 0)), refaultsS >= kRefaultsPerSecond);
        if (m_mem.swapTotal > 0)
            note += QStringLiteral(" · ") + mark(tr("swap %1").arg(number(m_mem.swapUsed(), 1)), swapGrows);
        m_memoryCard->setValueNote(m_ramSlot, note);
    }
    if (m_memoryTiles.empty() || m_pages->currentWidget() == nullptr)
        return;
    // The orders as bars in the tooltip, as rich text: the block size, a
    // bar as wide as the share of free memory in such blocks, the share.
    double pages = 0;
    for (size_t o = 0; o < m_buddy.size(); ++o)
        pages += double(m_buddy[o]) * double(uint64_t(1) << o);
    const QString barColor = Theme::fromPalette(palette()).color(Category::Memory).name();
    constexpr int kBarWidth = 120;
    QString rows;
    for (size_t o = 0; o < m_buddy.size() && pages > 0; ++o) {
        const double share = double(m_buddy[o]) * double(uint64_t(1) << o) / pages;
        const QString size = o >= 8 ? tr("%1 MiB").arg(1 << (o - 8)) : tr("%1 KiB").arg(4 << o);
        const int width = int(std::round(share * kBarWidth));
        QString bar = QStringLiteral("<table cellspacing=\"0\" cellpadding=\"0\"><tr>");
        if (width > 0)
            bar += QStringLiteral("<td width=\"%1\" bgcolor=\"%2\">&nbsp;</td>").arg(width).arg(barColor);
        if (width < kBarWidth)
            bar += QStringLiteral("<td width=\"%1\"></td>").arg(kBarWidth - width);
        bar += QStringLiteral("</tr></table>");
        rows += QStringLiteral("<tr><td align=\"right\">%1</td><td>%2</td><td align=\"right\">%3 %</td></tr>")
                    .arg(size, bar, number(100 * share, 0));
    }
    // Smoothed as the other values, the yellow on the smoothed figures so
    // it doesn't flicker; a rate counts as above 0 from 0.05/s on.
    const double fragS = smooth("mem-frag", frag, now);
    const double compactS = smooth("mem-compact", compact, now);
    const double thpS = smooth("mem-thp", thp, now);
    const double psiS = smooth("mem-psi", psi, now);
    const bool fragCosts = compactS >= 0.05 || thpS >= 0.05;
    m_memoryTiles[0]->setValue(number(fragS, 1), tr("%"), tr("free in < 2 MiB"),
                               !std::isnan(fragS) && fragS > kFragmentedAbove && fragCosts ? 1.0 : 0.0);
    m_memoryTiles[0]->setDetails(
        tr("<p>Free memory per block size:</p><table cellspacing=\"2\" cellpadding=\"1\">%1</table>").arg(rows));
    m_memoryTiles[1]->setValue(number(compactS, 1), tr("/s"), tr("over 10 s"), compactS >= 0.05 ? 1.0 : 0.0);
    m_memoryTiles[2]->setValue(number(thpS, 1), tr("/s"), tr("over 10 s"), thpS >= 0.05 ? 1.0 : 0.0);
    m_memoryTiles[3]->setValue(number(refaultsS, 1), tr("/s"), tr("cache %1 GiB").arg(number(m_mem.cache(), 1)),
                               refaultsS >= kRefaultsPerSecond ? 1.0 : 0.0);
    m_memoryTiles[4]->setValue(number(psiS, 1), tr("%"),
                               tr("some; full %1 %").arg(number(smooth("mem-psi-full", 100 * pressure.full, now), 1)));
}

void MainWindow::sampleCpu(int64_t now)
{
    m_cpuSample = m_cpuSensors.sample(now);
    const int64_t interval = kSampleMs * int64_t(1000000);
    const CpuSensors::Sample &s = m_cpuSample;
    m_cpuTempStore->add(now, s.packageTemp, interval);
    m_cpuCoreTempStore->add(now, s.maxCoreTemp, interval);
    m_cpuClockStore->add(now, s.clockMean, interval);
    m_cpuClockMaxStore->add(now, s.clockMax, interval);
    if (m_cpuClockGhz)
        m_cpuClockGhz->add(now, s.clockMean / 1000, interval);
    m_cpuPowerStore->add(now, s.power, interval);
    m_cpuPackageThrottleStore->add(now, s.packageThrottle, interval);
    m_cpuCoreThrottleStore->add(now, s.coreThrottle, interval);
    if (m_cpuSensors.hasThrottle())
        m_cpuThermActivity.add(now, s.packageThrottled || s.coreThrottled, interval);
    if (m_cpuPowerLed >= 0)
        m_cpuPowerActivity.add(now, s.powerLimited, interval);
    if (m_cpuPageCard) {
        m_cpuPageCard->setValue(number(smooth("cpupkg", s.packageTemp, now), 1), tr("°C"));
        m_cpuPageCard->setSecondValue(number(smooth("cpucore", s.maxCoreTemp, now), 1), tr("°C"));
        m_cpuPageCard->setAverage(QString());
    }
}

void MainWindow::nvmlSampled(const NvmlSample &s)
{
    const int64_t interval = kSampleMs * int64_t(1000000);
    if (m_rxStore) {
        const double rx = s.rxBytesPerSec / 1e6, tx = s.txBytesPerSec / 1e6;
        m_rxStore->add(s.t_ns, rx, interval);
        m_txStore->add(s.t_ns, tx, interval);
        m_pcieCard->setValue(megabytesPerSec(smooth("rx", s.rxBytesPerSec, s.t_ns)), tr("MB/s"));
        m_pcieCard->setSecondValue(megabytesPerSec(smooth("tx", s.txBytesPerSec, s.t_ns)),
                                   tr("MB/s"));
    }
    if (m_fanCard && s.fanPercent.size() == m_fanStores.size()) {
        // Fans are read once a second.
        for (size_t i = 0; i < m_fanStores.size(); ++i)
            m_fanStores[i]->add(s.t_ns, s.fanPercent[i], 4 * interval);
        m_fanCard->setValue(number(smooth("fan1", s.fanPercent.front(), s.t_ns), 1), tr("%"));
        if (s.fanPercent.size() > 1)
            m_fanCard->setSecondValue(number(smooth("fan2", s.fanPercent[1], s.t_ns), 1), tr("%"));
    }
    const int64_t tick = kSampleMs * int64_t(1000000);
    for (auto &r : m_reasonLeds) {
        const bool on = s.haveReasons && (s.reasons & r.bit) != 0;
        if (s.haveReasons)
            r.activity.add(s.t_ns, on, tick);
        r.store->add(s.t_ns, s.haveReasons ? double(on) : NAN, tick);
    }
    m_pstateStore->add(s.t_ns, s.pstate >= 0 ? double(s.pstate) : NAN, tick);
    if (s.pstate != m_pstate) {
        m_pstate = s.pstate;
        m_badges->setValue(m_pstateBadge, m_pstate >= 0 ? QStringLiteral("P%1").arg(m_pstate) : QString(),
                           tr("Performance state (P0 is the fastest)"));
    }
    refreshLeds(s.t_ns);
}

void MainWindow::buildSidebarStatus(const std::function<int(const QString &)> &pageOf)
{
    using S = Sidebar::Status;
    std::map<int, std::vector<S>> rows;
    // Routine states may give way where the sidebar is short; critical
    // ones never do (statusfit).
    auto add = [&](const QString &page, const QString &shortText, Category color, int led, Activity *activity,
                   int priority, bool rare = false) {
        const int entry = pageOf(page);
        if (entry < 0)
            return;
        auto &items = rows[entry];
        m_sidebarLeds.push_back({entry, int(items.size()), led, activity, rare, priority});
        S s{shortText, color, Activity::Level::Off, !rare};
        s.priority = priority;
        items.push_back(s);
    };
    // The reason LEDs under the page of their cause, as their clicks did.
    for (auto &r : m_reasonLeds) {
        if (m_nvmlState != NvmlState::Ok)
            break;
        const QString page = r.color == Category::Power         ? tr("Power")
                             : r.color == Category::Temperature ? tr("Temperature")
                                                                : tr("Clocks");
        // Reasons that GeForce cards practically never report show once
        // they were on, so they don't take room for nothing.
        const bool rare = r.bit == NvmlReason::ApplicationsClocks || r.bit == NvmlReason::SyncBoost
                          || r.bit == NvmlReason::DisplayClocks || r.bit == NvmlReason::BoardLimit;
        // Normal states of the GPU: idle, clocks held by a setting, the
        // reliability voltage limit under full load.
        const bool routine = r.bit == NvmlReason::GpuIdle || r.bit == NvmlReason::ApplicationsClocks
                             || r.bit == NvmlReason::SyncBoost || r.bit == NvmlReason::DisplayClocks
                             || r.bit == NvmlReason::Reliability;
        // Written out in the sidebar; the short labels stay for tight spots.
        const std::pair<uint64_t, QString> names[] = {
            {NvmlReason::GpuIdle, tr("Idle")},
            {NvmlReason::ApplicationsClocks, tr("App clocks")},
            {NvmlReason::SwPowerCap, tr("Power limit")},
            {NvmlReason::HwSlowdown, tr("HW slowdown")},
            {NvmlReason::SyncBoost, tr("Sync boost")},
            {NvmlReason::SwThermal, tr("Thermal")},
            {NvmlReason::HwThermal, tr("HW thermal")},
            {NvmlReason::HwPowerBrake, tr("Power brake")},
            {NvmlReason::DisplayClocks, tr("Display clocks")},
            {NvmlReason::BoardLimit, tr("Board limit")},
            {NvmlReason::Reliability, tr("Reliability")},
        };
        QString name = m_leds->shortLabel(r.led);
        for (const auto &[bit, text] : names) {
            if (bit == r.bit)
                name = text;
        }
        add(page, name, r.color, r.led, nullptr,
            routine ? statusfit::kRoutine : statusfit::kCritical, rare);
    }
    for (auto &src : m_counters) {
        const bool fix = src.name == QLatin1String("fix_hits");
        add(tr("Driver events"), fix ? tr("Fix hits") : tr("VRAM pressure"), fix ? Category::FixHits : Category::Pressure, src.led,
            nullptr, fix ? statusfit::kRoutine : statusfit::kCritical);
    }
    add(tr("Frames"), tr("Presenting"), Category::Frames, -1, &m_layerActivity, statusfit::kRoutine);
    if (m_fanStopLed >= 0)
        add(tr("Fans"), tr("Fan stopped"), Category::Pressure, m_fanStopLed, nullptr, statusfit::kCritical);
    if (m_cpuThermLed >= 0)
        add(tr("CPU"), tr("Thermal"), Category::Temperature, m_cpuThermLed, nullptr, statusfit::kCritical);
    if (m_cpuPowerLed >= 0)
        add(tr("CPU"), tr("Power limit"), Category::Power, m_cpuPowerLed, nullptr, statusfit::kCritical);
    for (auto &[entry, items] : rows)
        m_sidebar->setStatus(entry, std::move(items));
    m_sidebar->statusToolTip = [this](int entry, int item) {
        for (const auto &l : m_sidebarLeds) {
            if (l.entry != entry || l.item != item)
                continue;
            if (l.led >= 0)
                return ledToolTip(l.led);
            return tr("Presenting: an application presents with the gpuwatch layer");
        }
        return QString();
    };
}

const Activity *MainWindow::ledActivity(int led) const
{
    for (const auto &r : m_reasonLeds) {
        if (r.led == led)
            return &r.activity;
    }
    for (const auto &src : m_counters) {
        if (src.led == led)
            return &src.activity;
    }
    if (led >= 0 && led == m_cpuThermLed)
        return &m_cpuThermActivity;
    if (led >= 0 && led == m_cpuPowerLed)
        return &m_cpuPowerActivity;
    if (led >= 0 && led == m_fanStopLed)
        return &m_fanStopActivity;
    return nullptr;
}

Activity::Level MainWindow::ledLevel(int led, int64_t now) const
{
    const Activity *a = ledActivity(led);
    return a ? a->level(now) : Activity::Level::Off;
}

void MainWindow::updateAlarms(int64_t now)
{
    const int64_t interval = kSampleMs * int64_t(1000000);
    const int gpuTemp = findSensor("temp", "input", "gpu"), busy = findSensor("busy", "input", "gpu");
    const double temp = gpuTemp >= 0 && size_t(gpuTemp) < m_values.size() ? m_values[size_t(gpuTemp)] : NAN;
    const double load = busy >= 0 && size_t(busy) < m_values.size() ? m_values[size_t(busy)] : NAN;
    bool thermal = false, power = false;
    for (const auto &r : m_reasonLeds) {
        const bool on = r.activity.level(now) == Activity::Level::On;
        if ((r.bit == NvmlReason::HwThermal || r.bit == NvmlReason::SwThermal) && on)
            thermal = true;
        // The hardware cut the clocks: overcurrent or an external brake,
        // pointing to the power delivery.
        if ((r.bit == NvmlReason::HwSlowdown || r.bit == NvmlReason::HwPowerBrake) && on)
            power = true;
    }
    // Hot: the GPU near its limit or throttled for temperature, the CPU
    // near Tjmax or throttled for at least a fifth of the last minute
    // (short throttling at the limit is normal for Intel CPUs).
    const double cpuThrottled = m_cpuThermActivity.activeShare(now);
    const bool hot = temp >= 90 || thermal || m_cpuSample.packageTemp >= 95
                     || (!std::isnan(cpuThrottled) && cpuThrottled >= 0.2);
    const bool stopped = m_fanStopActivity.level(now) == Activity::Level::On;
    const bool downgraded = m_haveLink && load >= 50
                            && (m_link.gen < m_link.maxGen || m_link.width < m_link.maxWidth);
    bool vram = false;
    for (const auto &src : m_counters) {
        if (src.name == QLatin1String("vram_pressure") && src.activity.level(now) == Activity::Level::On)
            vram = true;
    }
    const bool states[kAlarms] = {hot, stopped, power, downgraded, vram, false};
    for (int a = 0; a < kAlarms; ++a) {
        m_alarmActivity[a].add(now, states[a], interval);
        const Activity::Level level = m_alarmActivity[a].level(now);
        m_alarms->setLedVisible(a, level != Activity::Level::Off);
        m_alarms->setLevel(a, level);
    }
    const FrameClient *c = selectedClient();
    m_layerActivity.add(now, c && c->presenting(now), interval);
    for (const auto &l : m_sidebarLeds) {
        const Activity *a = l.led >= 0 ? ledActivity(l.led) : l.activity;
        const Activity::Level level = a ? a->level(now) : Activity::Level::Off;
        if (l.rare && level != Activity::Level::Off)
            m_sidebar->setStatusShown(l.entry, l.item, true);
        m_sidebar->setStatusLevel(l.entry, l.item, level, a ? a->lastActiveNs() : -1);
    }
}

void MainWindow::refreshLeds(int64_t now)
{
    for (const auto &r : m_reasonLeds)
        m_leds->setLevel(r.led, r.activity.level(now));
    for (const auto &src : m_counters)
        m_leds->setLevel(src.led, src.activity.level(now));
    if (m_cpuThermLed >= 0)
        m_leds->setLevel(m_cpuThermLed, m_cpuThermActivity.level(now));
    if (m_cpuPowerLed >= 0)
        m_leds->setLevel(m_cpuPowerLed, m_cpuPowerActivity.level(now));
    if (m_fanStopLed >= 0)
        m_leds->setLevel(m_fanStopLed, m_fanStopActivity.level(now));
}

QString MainWindow::ledToolTip(int item) const
{
    const int64_t now = monotonicNs();
    auto describe = [&](const QString &name, const Activity &a) {
        const double share = a.activeShare(now);
        QString text = name;
        if (!std::isnan(share))
            text += QLatin1Char('\n') + tr("active %1 % of the last minute").arg(share * 100, 0, 'f', 0);
        if (a.lastActiveNs() >= 0)
            text += QLatin1Char('\n') + tr("last seen %1 s ago").arg(double(now - a.lastActiveNs()) / 1e9, 0, 'f', 1);
        else
            text += QLatin1Char('\n') + tr("not seen since start");
        return text;
    };
    for (const auto &r : m_reasonLeds) {
        if (r.led == item)
            return describe(tr("Clock event reason: %1 (0x%2)\n%3")
                                .arg(r.name, QString::number(r.bit, 16), wrapText(r.description)),
                            r.activity);
    }
    if (item == m_cpuThermLed && item >= 0)
        return describe(tr("CPU thermal throttling\n%1")
                            .arg(wrapText(tr("The CPU package or one of its cores was held back for "
                                             "temperature (thermal_throttle in sysfs): its clocks drop until "
                                             "it cools down. Points to cooling: cooler contact, paste, dust, "
                                             "fan curve."))),
                        m_cpuThermActivity);
    if (item == m_cpuPowerLed && item >= 0)
        return describe(tr("CPU power limit\n%1")
                            .arg(wrapText(tr("The CPU package ran at its power limit (RAPL: %1 W long term, "
                                             "%2 W short term): the firmware holds the clocks down for power, "
                                             "not for temperature.")
                                              .arg(number(m_cpuSensors.longTermLimit(), 0),
                                                   number(m_cpuSensors.shortTermLimit(), 0)))),
                        m_cpuPowerActivity);
    if (item == m_fanStopLed && item >= 0)
        return describe(tr("Fan stopped\n%1")
                            .arg(wrapText(tr("A fan of the system that turned before stands while the CPU "
                                             "package is at 70 °C or more. A fan in its zero-rpm mode only "
                                             "stops while it is cool; check the fan and its cable."))),
                        m_fanStopActivity);
    for (const auto &src : m_counters) {
        if (src.led != item)
            continue;
        const QString what =
            src.name == QLatin1String("fix_hits")
                ? tr("Counts each time one of the series' fixes took its path, i.e. a case the "
                     "unpatched driver would have handled wrongly happened. Lights while a "
                     "counter in /proc/driver/nvidia/fix_hits increases; the Driver events page "
                     "shows which.")
                : tr("Counts video memory pressure: refused video memory allocations, retries "
                     "with smaller pages, fallbacks to system memory and failed maps, from "
                     "/proc/driver/nvidia/vram_pressure. Lights while a counter increases; "
                     "frequent activity means video memory is full.");
        return describe(tr("%1: counters increased\n%2").arg(src.name, wrapText(what)), src.activity);
    }
    return {};
}

SeriesStore *MainWindow::newStore()
{
    m_stores.push_back(std::make_unique<SeriesStore>());
    return m_stores.back().get();
}

SensorCard *MainWindow::addCard(const QString &title, const QString &source, Category color)
{
    auto *card = new SensorCard(title, source, color, this);
    int n = int(m_cards.size());
    m_grid->addWidget(card, n / 2, n % 2);
    m_cards.push_back(card);
    return card;
}

int MainWindow::findSensor(const char *type, const char *attr, const char *label) const
{
    static const std::vector<HwmonSensor> none;
    const auto &sensors = m_gpu ? m_gpu->sensors() : none;
    for (size_t i = 0; i < sensors.size(); ++i) {
        const auto &s = sensors[i];
        if (s.type == type && s.attr == attr && (!label || s.label == label))
            return int(i);
    }
    return -1;
}

void MainWindow::buildCards()
{
    const QString gpuSource = m_gpu ? QString::fromStdString(m_gpu->source()) : QStringLiteral("hwmon");
    // What the Intel GPU's values are: RC6 residency and RAPL, not hwmon.
    const bool intel = m_gpuDevice.driver == "i915" || m_gpuDevice.driver == "xe";
    for (SeriesStore **store : {&m_cpuTempStore, &m_cpuCoreTempStore, &m_cpuClockStore, &m_cpuClockMaxStore,
                                &m_cpuPowerStore, &m_cpuPackageThrottleStore, &m_cpuCoreThrottleStore})
        *store = newStore();

    auto bind = [&](SensorCard *card, int sensor, Category c, bool right = false) {
        auto *store = newStore();
        m_bindings.push_back({size_t(sensor), store});
        card->chart()->addSeries({store, c, ChartSeries::Kind::Gauge, right});
        return store;
    };

    // Each card has the GPU as its first series and the CPU second; without
    // the GPU's sensor the CPU alone is the first.
    const int power = findSensor("power", "input");
    if (power >= 0 || m_cpuSensors.hasPowerZone()) {
        const bool gpu = power >= 0;
        const bool cpu = m_cpuSensors.hasPowerZone();
        auto *card = addCard(tr("Power"), !gpu ? tr("CPU: RAPL") : cpu ? tr("GPU: %1 · CPU: RAPL").arg(gpuSource) : gpuSource,
                             Category::Power);
        const int cap = findSensor("power", "cap");
        if (gpu) {
            setAverageSource(card, {bind(card, power, Category::Power)}, tr("W"), 0, false);
            if (cap >= 0)
                card->chart()->setRange(0, 400, tr("W"));
            else
                card->chart()->setRange(0, 0, tr("W"), true);
        } else {
            // Alone, the CPU takes the card's colour, as its value does.
            card->chart()->addSeries({m_cpuPowerStore, Category::Power, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_cpuPowerStore}, tr("W"), 0, false);
            card->chart()->setRange(0, 0, tr("W"), true);
        }
        // The CPU package beside it, from RAPL; where the counter is root
        // only, the key's tooltip says why the value is missing.
        QString tip = tr("CPU package power (RAPL)");
        if (!m_cpuSensors.hasPower())
            tip += QLatin1Char('\n') + wrapText(raplHint());
        if (gpu && cpu) {
            card->chart()->addSeries({m_cpuPowerStore, Category::Clock, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_cpuPowerStore;
            card->setSeriesKeys(tr("GPU"), intel ? tr("GPU power (RAPL uncore)") : tr("GPU board power"), tr("CPU"),
                                Category::Clock, tip);
        } else if (!gpu) {
            card->setToolTip(tip);
        }
        // hwmon reports power in µW with 1 mW steps here: one decimal.
        const int cpuSlot = gpu ? 1 : 0;
        m_valueUpdaters.push_back([this, card, power, cap, cpu, cpuSlot]() {
            if (power >= 0) {
                const double v = smooth("power", m_values[size_t(power)], m_sampleNs);
                const double c = cap >= 0 ? m_values[size_t(cap)] : NAN;
                if (!std::isnan(c))
                    card->chart()->setRange(0, std::ceil(c * 1.08 / 50) * 50, tr("W"));
                card->setValue(number(v, 1), tr("W"));
                card->setValueNote(0, std::isnan(c) ? QString() : tr("%1 W cap").arg(number(c)));
            }
            if (cpu) {
                const QString value = number(smooth("cpupower", m_cpuSample.power, m_sampleNs), 1);
                if (cpuSlot == 0)
                    card->setValue(value, tr("W"));
                else
                    card->setSecondValue(value, tr("W"));
                const double pl1 = m_cpuSensors.longTermLimit();
                if (!m_cpuSensors.hasPower()) {
                    // Disabled, in the colour of the hint in the settings.
                    const QColor warn = Theme::fromPalette(palette()).color(Category::Pressure);
                    card->setValueNote(cpuSlot, QStringLiteral("<span style=\"color:%1\">%2</span>")
                                                    .arg(warn.name(), tr("disabled")));
                } else {
                    card->setValueNote(cpuSlot, std::isnan(pl1) ? QString() : tr("PL1 %1 W").arg(number(pl1)));
                }
            }
        });
    }

    const int gpuClock = findSensor("freq", "input", "gpu");
    if (gpuClock >= 0 || m_cpuSensors.cpuCount() > 0) {
        // GPU core and CPU mean clock in GHz on one axis; the GPU memory
        // clock and the CPU's highest in the values' tooltips.
        const bool gpu = gpuClock >= 0;
        const bool cpu = m_cpuSensors.cpuCount() > 0;
        auto *card = addCard(tr("Clocks"), !gpu ? tr("CPU: cpufreq") : cpu ? tr("GPU: %1 · CPU: cpufreq").arg(gpuSource) : gpuSource,
                             Category::Clock);
        m_cpuClockGhz = cpu ? newStore() : nullptr;
        if (gpu) {
            m_gpuClockGhz = newStore();
            card->chart()->addSeries({m_gpuClockGhz, Category::Clock, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_gpuClockGhz}, tr("GHz"), 2, false);
        }
        const int mem = findSensor("freq", "input", "mem");
        if (cpu) {
            card->chart()->addSeries({m_cpuClockGhz, gpu ? Category::ClockAlt : Category::Clock,
                                      ChartSeries::Kind::Gauge, false});
            if (gpu) {
                m_averages.back().second = m_cpuClockGhz;
                card->setSeriesKeys(tr("GPU"), tr("GPU core clock"), tr("CPU"), Category::ClockAlt,
                                    tr("Mean clock of all CPUs (cpufreq)"));
            } else {
                setAverageSource(card, {m_cpuClockGhz}, tr("GHz"), 2, false);
                card->setToolTip(tr("Mean clock of all CPUs (cpufreq)"));
            }
        }
        m_averages.back().extra = [this, mem, gpu](int value) {
            if (gpu && value == 0)
                return mem >= 0 ? tr("Memory clock: %1 GHz").arg(number(m_values[size_t(mem)] / 1000, 2)) : QString();
            return tr("Highest CPU clock: %1 GHz").arg(number(m_cpuSample.clockMax / 1000, 2));
        };
        card->chart()->setRange(0, 0, tr("GHz"), true);
        m_valueUpdaters.push_back([this, card, gpuClock, cpu]() {
            if (gpuClock >= 0) {
                const double ghz = m_values[size_t(gpuClock)] / 1000;
                m_gpuClockGhz->add(m_sampleNs, ghz, kSampleMs * int64_t(1000000));
                card->setValue(number(smooth("gpuclock", ghz, m_sampleNs), 2), tr("GHz"));
            }
            if (cpu) {
                const QString value = number(smooth("cpuclock-ghz", m_cpuSample.clockMean / 1000, m_sampleNs), 2);
                if (gpuClock >= 0)
                    card->setSecondValue(value, tr("GHz"));
                else
                    card->setValue(value, tr("GHz"));
            }
        });
    }

    const int gpuTemp = findSensor("temp", "input", "gpu");
    if (gpuTemp >= 0 || m_cpuSensors.hasTemperature()) {
        const bool gpu = gpuTemp >= 0;
        const bool cpu = m_cpuSensors.hasTemperature();
        auto *card = addCard(tr("Temperature"),
                             !gpu ? tr("CPU: coretemp") : cpu ? tr("GPU: %1 · CPU: coretemp").arg(gpuSource) : gpuSource,
                             Category::Temperature);
        if (gpu) {
            setAverageSource(card, {bind(card, gpuTemp, Category::Temperature)}, tr("°C"), 0, false);
        } else {
            card->chart()->addSeries({m_cpuTempStore, Category::Temperature, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_cpuTempStore}, tr("°C"), 0, false);
            card->setToolTip(tr("CPU package temperature (coretemp)"));
        }
        // The CPU package second, the GPU memory (if any) then third.
        if (gpu && cpu) {
            card->chart()->addSeries({m_cpuTempStore, Category::Clock, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_cpuTempStore;
            card->setSeriesKeys(tr("GPU"), tr("GPU temperature"), tr("CPU"), Category::Clock,
                                tr("CPU package temperature (coretemp)"));
        }
        const int mem = gpu ? findSensor("temp", "input", "mem") : -1;
        if (mem >= 0) {
            SeriesStore *store = bind(card, mem, Category::FanAlt);
            if (cpu) {
                card->setThirdKey(tr("Memory"), Category::FanAlt, tr("Memory temperature"));
            } else {
                m_averages.back().second = store;
                card->setSeriesKeys(tr("GPU"), tr("GPU temperature"), tr("Memory"),
                                    Category::FanAlt, tr("Memory temperature"));
            }
        }
        card->chart()->setRange(20, 100, tr("°C"));
        m_valueUpdaters.push_back([this, card, gpuTemp, mem, cpu]() {
            const double cpuTemp = cpu ? smooth("cputemp", m_cpuSample.packageTemp, m_sampleNs) : NAN;
            if (gpuTemp < 0) {
                card->setValue(number(cpuTemp, 1), tr("°C"));
                return;
            }
            // Millidegrees with steps of 1/32 °C here: one decimal.
            card->setValue(number(smooth("gputemp", m_values[size_t(gpuTemp)], m_sampleNs), 1), tr("°C"));
            const double memory = mem >= 0 ? smooth("memtemp", m_values[size_t(mem)], m_sampleNs) : NAN;
            if (cpu) {
                card->setSecondValue(number(cpuTemp, 1), tr("°C"));
                if (mem >= 0)
                    card->setThirdValue(number(memory, 1), tr("°C"));
            } else if (mem >= 0) {
                card->setSecondValue(number(memory, 1), tr("°C"));
            }
        });
    }

    {
        // The CPU's busy share second, the GPU's memory controller third;
        // /proc/stat is always there, so the card is too.
        const int gpuBusy = findSensor("busy", "input", "gpu");
        const bool gpu = gpuBusy >= 0;
        auto *card = addCard(tr("Utilization"), gpu ? tr("GPU: %1 · CPU: /proc/stat").arg(gpuSource) : tr("CPU: /proc/stat"),
                             Category::Utilization);
        m_cpuBusyStore = newStore();
        if (gpu) {
            setAverageSource(card, {bind(card, gpuBusy, Category::Utilization)}, tr("%"), 0, false);
            card->chart()->addSeries({m_cpuBusyStore, Category::Clock, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_cpuBusyStore;
            card->setSeriesKeys(tr("GPU"),
                                intel ? tr("GPU awake: the share of time out of RC6, not the engines' busy time")
                                      : tr("GPU busy"),
                                tr("CPU"), Category::Clock,
                                tr("CPU busy, all cores (/proc/stat)"));
        } else {
            card->chart()->addSeries({m_cpuBusyStore, Category::Utilization, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_cpuBusyStore}, tr("%"), 0, false);
            card->setToolTip(tr("CPU busy, all cores (/proc/stat)"));
        }
        const int mem = gpu ? findSensor("busy", "input", "mem") : -1;
        if (mem >= 0) {
            bind(card, mem, Category::UtilizationAlt);
            card->setThirdKey(tr("Mem ctrl"), Category::UtilizationAlt, tr("Memory controller busy, not VRAM usage"));
        }
        card->chart()->setRange(0, 100, tr("%"));
        m_valueUpdaters.push_back([this, card, gpuBusy, mem]() {
            const double busy = m_overviewCpu.sample();
            const double share = m_overviewCpu.cores() > 0 ? 100.0 * busy / m_overviewCpu.cores() : NAN;
            m_cpuBusyStore->add(m_sampleNs, share, kSampleMs * int64_t(1000000));
            const QString cpuValue = number(smooth("cpubusy", share, m_sampleNs), 1);
            if (gpuBusy < 0) {
                card->setValue(cpuValue, tr("%"));
                return;
            }
            card->setValue(number(smooth("gpubusy", m_values[size_t(gpuBusy)], m_sampleNs), 1), tr("%"));
            card->setSecondValue(cpuValue, tr("%"));
            if (mem >= 0)
                card->setThirdValue(number(smooth("membusy", m_values[size_t(mem)], m_sampleNs), 1), tr("%"));
        });
    }

    // Memory: video memory used and RAM used (MemTotal - MemAvailable) on
    // one axis in GiB; the page cache and swap in the RAM's note. Without
    // video memory (no GPU, or one that shares the RAM) the RAM alone.
    for (SeriesStore **store : {&m_ramStore, &m_ramTotalStore, &m_availStore, &m_vramTotalStore, &m_memPsiFullStore,
                                &m_cacheStore, &m_dirtyStore, &m_freeStore, &m_swapStore,
                                &m_refaultStore, &m_memPsiStore, &m_majorStore, &m_fragStore, &m_compactStore,
                                &m_thpStore})
        *store = newStore();
    m_memoryPressure.setPath("/proc/pressure/memory");
    {
        const int used = findSensor("vram", "input", "used");
        const bool gpu = used >= 0;
        m_ramSlot = gpu ? 1 : 0;
        auto *card = m_memoryCard = addCard(tr("Memory"), gpu ? tr("GPU: %1 · RAM: meminfo").arg(gpuSource) : tr("RAM: meminfo"),
                                            Category::Memory);
        const QString ramTip = tr("Memory used: MemTotal - MemAvailable, without the caches the kernel can drop. "
                                  "Below: the page cache (yellow while evicted pages come back fast, the cache is "
                                  "too small) and swap in use (yellow while it grows).");
        if (gpu) {
            m_vramStore = bind(card, used, Category::Memory);
            setAverageSource(card, {m_vramStore}, tr("GiB"), 1, false);
            card->chart()->addSeries({m_ramStore, Category::Clock, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_ramStore;
            card->setSeriesKeys(tr("VRAM"), tr("Video memory used"), tr("RAM"), Category::Clock, ramTip);
        } else {
            card->chart()->addSeries({m_ramStore, Category::Memory, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_ramStore}, tr("GiB"), 1, false);
            card->setToolTip(ramTip);
        }
        card->chart()->setRange(0, 0, tr("GiB"), true);
        const int total = findSensor("vram", "input", "total");
        m_valueUpdaters.push_back([this, card, used, total]() {
            const double t = total >= 0 ? m_values[size_t(total)] : NAN;
            m_vramTotalStore->add(m_sampleNs, t, kSampleMs * int64_t(1000000));
            const double top = std::max(std::isnan(t) ? 0.0 : t, std::isnan(m_mem.total) ? 0.0 : m_mem.total);
            if (top > 0)
                card->chart()->setRange(0, top, tr("GiB"));
            if (used < 0)
                return;
            card->setValue(number(smooth("vram", m_values[size_t(used)], m_sampleNs), 1), tr("GiB"));
            card->setValueNote(0, std::isnan(t) ? QString() : tr("of %1").arg(number(t, 0)));
        });
    }

    // Driver counters of the series: the sum of all counters per file.
    SensorCard *events = nullptr;
    const std::pair<const char *, Category> files[] = {{"vram_pressure", Category::Pressure},
                                                       {"fix_hits", Category::FixHits}};
    for (const auto &[file, category] : files) {
        CounterSource src;
        src.path = m_options.procDir + '/' + file;
        src.name = QString::fromLatin1(file);
        std::string err;
        if (!readCounterFile(src.path, src.last, err))
            continue;
        src.haveLast = true;
        src.ok = true;
        if (!events)
            events = addCard(tr("Driver events"), QStringLiteral("procfs"), Category::Pressure);
        src.store = newStore();
        src.card = events;
        events->chart()->addSeries({src.store, category, ChartSeries::Kind::Counter, false});
        m_counters.push_back(std::move(src));
    }
    if (events) {
        std::vector<const SeriesStore *> stores;
        for (const auto &src : m_counters)
            stores.push_back(src.store);
        setAverageSource(events, stores, tr("/s"), 1, true);
        if (m_counters.size() > 1)
            events->setSeriesKeys(m_counters[0].name, tr("Events of the last 10 s"), m_counters[1].name,
                                  Category::FixHits, tr("Events of the last 10 s"));
    }
}

void MainWindow::setAverageSource(SensorCard *card, std::vector<const SeriesStore *> stores,
                                  QString unit, int decimals, bool counter)
{
    AverageSource a;
    a.card = card;
    a.stores = std::move(stores);
    a.unit = std::move(unit);
    a.decimals = decimals;
    a.counter = counter;
    m_averages.push_back(std::move(a));
}

double MainWindow::smooth(const char *key, double value, int64_t t_ns)
{
    return m_ema[key].update(t_ns, value);
}

void MainWindow::updateAverages(int64_t now)
{
    for (const auto &a : m_averages) {
        double v = NAN;
        if (a.counter) {
            // Mean count per sample, as a rate.
            v = 0;
            for (const auto *store : a.stores) {
                const double mean = store->recentMean(now, kAverageWindow);
                if (!std::isnan(mean))
                    v += mean * 1000.0 / kSampleMs;
            }
        } else {
            v = a.stores.front()->recentMean(now, kAverageWindow) * a.scale;
        }
        auto withExtra = [&](QString text, int value) {
            const QString more = a.extra ? a.extra(value) : QString();
            if (!more.isEmpty())
                text += (text.isEmpty() ? QString() : QStringLiteral("\n")) + more;
            return text;
        };
        a.card->setAverage(withExtra(std::isnan(v) ? QString()
                                                   : tr("avg 10 s: %1 %2").arg(number(v, a.decimals), a.unit),
                                     0));
        if (a.second) {
            const double s = a.second->recentMean(now, kAverageWindow) * a.scale;
            a.card->setSecondAverage(withExtra(
                std::isnan(s) ? QString() : tr("avg 10 s: %1 %2").arg(number(s, a.decimals), a.unit), 1));
        }
    }
}

void MainWindow::sample()
{
    const int64_t now = monotonicNs();
    m_sampleNs = now;
    sampleCpu(now);
    sampleSystemFans(now);
    sampleMemory(now);

    if (m_gpu) {
        m_gpu->read(m_values);
        for (const auto &b : m_bindings)
            b.store->add(now, m_values[b.sensor], kSampleMs * int64_t(1000000));
    }
    // Also without the GPU: the cards then show the CPU and the RAM.
    for (const auto &update : m_valueUpdaters)
        update();

    for (auto &src : m_counters) {
        CounterSnapshot cur;
        std::string error;
        src.ok = readCounterFile(src.path, cur, error);
        if (!src.ok) {
            src.store->add(now, NAN, kSampleMs * int64_t(1000000));
            continue;
        }
        uint64_t sum = 0;
        if (src.haveLast) {
            for (const auto &d : diffCounters(src.last, cur))
                sum += d.count;
        }
        src.store->add(now, double(sum), kSampleMs * int64_t(1000000));
        src.activity.add(now, sum > 0, kSampleMs * int64_t(1000000));
        src.last = std::move(cur);
        src.haveLast = true;
    }
    sampleFrames(now);
    refreshLeds(now);
    if (m_frames)
        updateAlarms(now);
    updateAverages(now);
    if (const int page = m_pages->currentIndex(); page > 0 && size_t(page - 1) < m_details.size())
        m_details[size_t(page - 1)]->refreshLive(now);
    if (!m_counters.empty()) {
        // Events of the last 10 s, per source: a figure per bar series.
        SensorCard *card = m_counters.front().card;
        for (size_t i = 0; i < m_counters.size() && i < 2; ++i) {
            double recent = 0;
            const auto &t0 = m_counters[i].store->tier(0);
            for (auto it = t0.rbegin(); it != t0.rend() && now - it->end_ns < 10'000'000'000LL; ++it)
                recent += it->sum;
            if (i == 0)
                card->setValue(QStringLiteral("+%1").arg(recent), QString());
            else
                card->setSecondValue(QStringLiteral("+%1").arg(recent), QString());
            card->setValueNote(int(i), tr("last 10 s"));
        }
    }
}

void MainWindow::redraw()
{
    if (m_paused)
        return;
    const int64_t now = monotonicNs();
    for (auto *card : m_cards)
        card->chart()->setNow(now);
    if (m_cpuCard)
        m_cpuCard->chart()->setNow(now);
    if (m_fpsCard)
        m_fpsCard->chart()->setNow(now);
    if (m_framesPageCard)
        m_framesPageCard->chart()->setNow(now);
    for (SensorCard *card : {m_cpuPageCard, m_cpuPowerCard, m_cpuCoreCard}) {
        if (card)
            card->chart()->setNow(now);
    }
    for (SensorCard *card : m_memoryRefCards)
        card->chart()->setNow(now);
    if (m_tempsRefCard)
        m_tempsRefCard->chart()->setNow(now);
    for (SensorCard *card : {m_gpuShareCard, m_waitCard}) {
        if (card)
            card->chart()->setNow(now);
    }
    if (m_verdictStrip && m_pages->currentIndex() == bottleneckPage())
        m_verdictStrip->update();
}

void MainWindow::setRedrawRate(int hz)
{
    if (hz != 1 && hz != 4 && hz != 30 && hz != 60)
        hz = 4;
    QSettings().setValue(QStringLiteral("redrawRate"), hz);
    for (QAction *a : m_rateActions->actions()) {
        if (a->data().toInt() == hz) {
            a->setChecked(true);
            m_rateButton->setText(a->text());
        }
    }
    m_redrawTimer->setTimerType(hz > 4 ? Qt::PreciseTimer : Qt::CoarseTimer);
    m_redrawTimer->start(1000 / hz);
    syncSettingsPage();
}

void MainWindow::updateStatus()
{
    using State = StatusSources::State;
    std::vector<StatusSources::Source> sources;
    sources.push_back({m_gpu ? QString::fromStdString(m_gpu->source()) : QStringLiteral("hwmon"),
                       m_gpu ? State::Ok : State::Missing,
                       m_gpu ? QString::fromStdString(m_gpu->dir()) : m_gpuProblem, QString()});
    // A counter file was readable at the start, or it has no LED at all.
    for (const auto &src : m_counters)
        sources.push_back({src.name, src.ok ? State::Ok : State::Failing,
                           QString::fromStdString(src.path), QString()});
    sources.push_back({QStringLiteral("NVML"),
                       m_nvmlState == NvmlState::Ok ? State::Ok : State::Missing, m_nvmlInfo, QString()});
    m_frames->scan(monotonicNs());
    updateClients();
    {
        QStringList names;
        for (const auto &c : m_frames->clients()) {
            if (c->ended)
                continue;
            names << QString::fromStdString(c->label());
            if (const std::string gpu = c->gpuStatsText(); !gpu.empty())
                names << QStringLiteral("  ") + QString::fromStdString(gpu);
        }
        QString tip = names.isEmpty() ? tr("No application with the gpuwatch layer")
                                      : names.join(QLatin1Char('\n'));
        const auto &other = m_frames->incompatible();
        if (!other.empty())
            tip += QLatin1Char('\n')
                   + tr("%n file(s) of an incompatible layer version, not read; rebuild the layer "
                        "and gpuwatch together", nullptr, int(other.size()));
        sources.push_back({tr("Vulkan"),
                           !names.isEmpty() ? State::Ok
                           : other.empty()  ? State::Missing
                                            : State::Failing,
                           tip, QString()});
    }
    // The CPU's power where its counter is there but closed: disabled,
    // with what to do; a click shows it in the settings.
    if (m_cpuSensors.hasPowerZone() && !m_cpuSensors.hasPower())
        sources.push_back({tr("RAPL"), State::Disabled, wrapText(raplHint()), QStringLiteral("power")});
    m_sources->setSources(sources);
    updateLayerStatus();

    if (!m_pciDir.empty()) {
        m_haveLink = readPciLink(m_pciDir, m_link);
        m_linkStore->add(monotonicNs(), m_haveLink ? m_link.gen * 100.0 + m_link.width : NAN,
                         1'000'000'000);
        m_badges->setValue(m_linkBadge,
                           m_haveLink ? tr("Gen%1 x%2").arg(m_link.gen).arg(m_link.width) : QString(),
                           tr("PCIe link, current; maximum Gen%1 x%2")
                               .arg(m_link.maxGen)
                               .arg(m_link.maxWidth));
    }
    // Badges appear and change with the first readings.
    updateMinimumWidth();

    const int page = m_pages->currentIndex();
    if (page > 0 && size_t(page - 1) < m_details.size())
        m_details[size_t(page - 1)]->refresh(monotonicNs());

    const int64_t cpu = cpuNs(), wall = monotonicNs();
    if (m_lastWallNs) {
        double share = 100.0 * double(cpu - m_lastCpuNs) / double(wall - m_lastWallNs);
        m_selfShare = share;
        updateSelfText();
    }
    m_lastCpuNs = cpu;
    m_lastWallNs = wall;
}

void MainWindow::buildFrames()
{
    // After all other cards: it shows only while a client presents.
    m_framesCard = addCard(tr("Frames"), tr("Vulkan layer"), Category::Frames);
    m_framesCard->chart()->setShowAverage(m_showAverage);
    m_fpsView = newStore();
    m_frameTimeView = newStore();
    m_busiestView = newStore();
    m_gpuView = newStore();
    m_processCpuView = newStore();
    m_framesCard->chart()->addSeries({m_fpsView, Category::Frames, ChartSeries::Kind::Gauge, false});
    m_framesCard->chart()->addSeries({m_frameTimeView, Category::FanAlt, ChartSeries::Kind::Gauge, true});
    // From zero: a steady 60 fps is a flat line, not jitter blown up.
    m_framesCard->chart()->setRange(0, 0, tr("fps"), true);
    m_framesCard->chart()->setRightRange(0, 0, tr("ms"), true);
    m_framesCard->reserveValueWidth(QStringLiteral("9999.9"));
    m_framesCard->setSeriesKeys(tr("FPS"), tr("Frames per second"), tr("Frame time"), Category::FanAlt,
                                tr("Time between presents: the band spans the fastest to the "
                                   "slowest frame, so single slow frames show"));
    m_framesCard->setVisible(false);

    // The reference chart of the Frames page; never on the overview.
    m_cpuCard = new SensorCard(tr("Busiest thread"), tr("procfs"), Category::ClockAlt, this);
    m_cpuCard->hide();
    m_cpuCard->chart()->addSeries({m_busiestView, Category::ClockAlt, ChartSeries::Kind::Gauge, false});
    m_cpuCard->chart()->setRange(0, 0, tr("%"), true);
    m_fpsCard = new SensorCard(tr("FPS"), tr("Vulkan layer"), Category::Frames, this);
    m_fpsCard->hide();
    m_fpsCard->chart()->addSeries({m_fpsView, Category::Frames, ChartSeries::Kind::Gauge, false});
    m_fpsCard->chart()->setRange(0, 0, tr("fps"), true);

    // The Frames page: frame time and the GPU's share of it on one axis.
    m_framesPageCard = new SensorCard(tr("Frames"), tr("Vulkan layer"), Category::Frames, this);
    m_framesPageCard->hide();
    m_framesPageCard->chart()->setShowAverage(m_showAverage);
    m_framesPageCard->chart()->addSeries({m_frameTimeView, Category::FanAlt, ChartSeries::Kind::Gauge, false});
    m_framesPageCard->chart()->addSeries({m_gpuView, Category::Utilization, ChartSeries::Kind::Gauge, false});
    m_framesPageCard->chart()->setRange(0, 0, tr("ms"), true);
    m_framesPageCard->reserveValueWidth(QStringLiteral("9999.9"));
    m_framesPageCard->setSeriesKeys(tr("Frame time"),
                                    tr("Time between presents: the band spans the fastest to the "
                                       "slowest frame, so single slow frames show"),
                                    tr("GPU time"), Category::Utilization,
                                    tr("GPU busy time per frame, measured by the gpuwatch layer"));
}

void MainWindow::restartCpu()
{
    m_threadCpu.reset(m_clientPid, m_clientStart);
    m_cpu = ThreadCpu::Result();
    if (m_busiestView) {
        *m_busiestView = SeriesStore();
        *m_processCpuView = SeriesStore();
    }
    m_ranking.clear();
    // The application's cgroup for its pressure, if this gpuwatch sees it.
    const std::string cgroup = m_clientPid ? cgroupDir(m_clientPid) : std::string();
    m_ioCgroup.setPath(cgroup.empty() ? std::string() : cgroup + "/io.pressure");
    m_memoryCgroup.setPath(cgroup.empty() ? std::string() : cgroup + "/memory.pressure");
    m_ioSystem.setPath("/proc/pressure/io");
    m_memorySystem.setPath("/proc/pressure/memory");
    m_cpuCgroup.setPath(cgroup.empty() ? std::string() : cgroup + "/cpu.pressure");
    m_cpuSystem.setPath("/proc/pressure/cpu");
    for (SeriesStore *store : {m_gpuShareView, m_waitShareView, m_delayView, m_stallView,
                               m_verdictViews[0], m_verdictViews[1], m_verdictViews[2],
                               m_verdictViews[3], m_verdictViews[4], m_verdictViews[5],
                               m_verdictViews[6]}) {
        if (store)
            *store = SeriesStore();
    }
    m_verdicts.clear();
    m_shownVerdict = bottleneck::Result();
    // The shown figures of the other client don't glide into this one's,
    // and the Bottleneck page shows this one once, also before it presents.
    for (auto it = m_ema.begin(); it != m_ema.end();) {
        const std::string &key = it->first;
        const bool client = key == "fps" || key == "frametime" || key == "gputime" || key.rfind("kpi-", 0) == 0
                            || key.rfind("bn-", 0) == 0;
        it = client ? m_ema.erase(it) : std::next(it);
    }
    m_bottleneckStale = true;
}

void MainWindow::freezeFrames(int64_t at)
{
    if (!m_framesDetail)
        return;
    m_framesDetail->freezeAt(at);
    for (SensorCard *card : {m_framesCard, m_framesPageCard, m_gpuShareCard, m_waitCard}) {
        if (card)
            card->chart()->freezeAt(at);
    }
    if (m_verdictStrip)
        m_verdictStrip->update();
}

const FrameClient *MainWindow::selectedClient() const
{
    for (const auto &c : m_frames->clients()) {
        if (c->pid == m_clientPid && c->startTime == m_clientStart)
            return c.get();
    }
    return nullptr;
}

void MainWindow::selectClient(const FrameClient *client)
{
    const int pid = client ? client->pid : 0;
    const uint64_t start = client ? client->startTime : 0;
    if (pid == m_clientPid && start == m_clientStart)
        return;
    m_clientPid = pid;
    m_clientStart = start;
    restartCpu();
    updateClients();
    sampleFrames(monotonicNs());
}

void MainWindow::updateClients()
{
    const auto &clients = m_frames->clients();
    // The newest presenting client, unless the user picked one that is
    // still there.
    const FrameClient *selected = selectedClient();
    if (!selected || !m_clientPicked) {
        const FrameClient *newest = nullptr;
        for (const auto &c : clients) {
            // The most recently started process, not the one found last.
            if (!c->ended && (!newest || c->startTime > newest->startTime))
                newest = c.get();
        }
        if (newest || !selected) {
            if (!selected)
                m_clientPicked = false;
            selected = newest ? newest : (clients.empty() ? nullptr : clients.back().get());
        }
        if (selected && (selected->pid != m_clientPid || selected->startTime != m_clientStart)) {
            m_clientPid = selected->pid;
            m_clientStart = selected->startTime;
            restartCpu();
        }
    }

    if (m_framesCard) {
        m_framesCard->setVisible(m_frames->activeCount() > 0);
        m_framesCard->setSource(selected ? QString::fromStdString(selected->name()) : tr("Vulkan layer"));
        m_framesPageCard->setSource(selected ? QString::fromStdString(selected->name()) : tr("Vulkan layer"));
        m_framesCard->setToolTip(selected ? QString::fromStdString(selected->label()) : QString());
    }
    if (m_clientBoxes.empty())
        return;
    QStringList items;
    int current = -1;
    for (size_t i = 0; i < clients.size(); ++i) {
        const FrameClient &c = *clients[i];
        items << (c.ended ? tr("%1 (ended)").arg(QString::fromStdString(c.label()))
                          : QString::fromStdString(c.label()));
        if (&c == selected)
            current = int(i);
    }
    const bool changed = items != m_clientItems;
    m_clientItems = items;
    for (QComboBox *box : m_clientBoxes) {
        const QSignalBlocker block(box);
        if (changed) {
            box->clear();
            box->addItems(items);
        }
        if (box->currentIndex() != current)
            box->setCurrentIndex(current);
        box->setEnabled(!items.isEmpty());
    }
    m_framesStack->setCurrentIndex(items.isEmpty() ? 0 : 1);
    if (items.isEmpty())
        updateNotes();
    if (m_bottleneckStack)
        m_bottleneckStack->setCurrentIndex(items.isEmpty() ? 0 : 1);
    if (!m_kpis.empty())
        m_kpis.front()->parentWidget()->setVisible(!items.isEmpty());
}

void MainWindow::sampleFrames(int64_t now)
{
    const int64_t interval = kSampleMs * int64_t(1000000);
    m_frames->sample(now, interval);
    if (!m_fpsView)
        return;
    const FrameClient *c = selectedClient();
    // A client that ended: its pages hold their last picture, at the time
    // of its last frame, and take no more samples; the other pages go on.
    const int64_t frozen = c && c->ended ? std::max<int64_t>(c->lastFrameNs(), 1) : 0;
    freezeFrames(frozen);
    if (frozen) {
        *m_fpsView = c->fps;
        *m_frameTimeView = c->frameTime;
        *m_gpuView = c->gpuTime;
        for (ClickBadge *badge : m_badgeWidgets)
            badge->setValue(QString(), QString());
        m_framesCard->setValue(QStringLiteral("–"), tr("fps"));
        m_framesCard->setSecondValue(QStringLiteral("–"), tr("ms"));
        m_framesPageCard->setValue(QStringLiteral("–"), tr("ms"));
        m_framesPageCard->setSecondValue(QStringLiteral("–"), tr("ms"));
        if (m_framesDetail && m_pages->currentIndex() == int(m_details.size()))
            updateKpis(c, frozen);
        return;
    }
    if (c) {
        // Copies of the chosen client's series: the charts keep their
        // stores whichever client is shown.
        *m_fpsView = c->fps;
        *m_frameTimeView = c->frameTime;
        *m_gpuView = c->gpuTime;
    } else {
        m_fpsView->add(now, NAN, interval);
        m_frameTimeView->add(now, NAN, interval);
        m_gpuView->add(now, NAN, interval);
    }
    // CPU time of the chosen client's threads, only of that one.
    m_cpu = c && !c->ended ? m_threadCpu.sample(now) : ThreadCpu::Result();
    m_busiestView->add(now, m_cpu.busiest, interval);
    m_processCpuView->add(now, m_cpu.process, interval);
    updateBottleneck(c, now);

    const bool live = c && c->presenting(now);
    const Bucket *fps = live && !c->fps.tier(0).empty() ? &c->fps.tier(0).back() : nullptr;
    const Bucket *ft = live && !c->frameTime.tier(0).empty() ? &c->frameTime.tier(0).back() : nullptr;
    m_framesCard->setValue(number(fps && fps->n ? smooth("fps", fps->last, now) : NAN, 1), tr("fps"));
    const double frameTime = ft && ft->n ? smooth("frametime", ft->last, now) : NAN;
    m_framesCard->setSecondValue(number(frameTime, 1), tr("ms"));
    auto average = [](const SeriesStore *store, int64_t at, int decimals, const QString &unit) {
        const double v = store->recentMean(at, kAverageWindow);
        return std::isnan(v) ? QString() : tr("avg 10 s: %1 %2").arg(number(v, decimals), unit);
    };
    m_framesCard->setAverage(average(m_fpsView, now, 0, tr("fps")));
    m_framesCard->setSecondAverage(average(m_frameTimeView, now, 1, tr("ms")));
    // GPU times come a few frames late: the newest interval that has one.
    const Bucket *gpu = live && !c->gpuTime.tier(0).empty() ? &c->gpuTime.tier(0).back() : nullptr;
    m_framesPageCard->setValue(number(frameTime, 1), tr("ms"));
    m_framesPageCard->setSecondValue(number(gpu && gpu->n ? smooth("gputime", gpu->last, now) : NAN, 2),
                                     tr("ms"));
    m_framesPageCard->setAverage(average(m_frameTimeView, now, 1, tr("ms")));
    m_framesPageCard->setSecondAverage(average(m_gpuView, now, 2, tr("ms")));

    if (m_framesDetail && m_pages->currentIndex() == int(m_details.size()))
        updateKpis(c, now);
}

void MainWindow::updateKpis(const FrameClient *c, int64_t now)
{
    const FrameClient::Stats s = c ? c->stats(now) : FrameClient::Stats();
    auto fps = [](double v) { return std::isnan(v) ? QStringLiteral("–") : number(v); };
    auto tenSeconds = [&](double v, const QString &unit) {
        return tr("10 s: %1 %2").arg(fps(v), unit);
    };
    const double mean = m_fpsView->recentMean(now, 60'000'000'000LL);
    m_kpis[Low1]->setValue(fps(s.low1_60s), tr("fps"), tenSeconds(s.low1_10s, tr("fps")),
                           m_kpiGlow[Low1].update(now, !std::isnan(mean) && s.low1_60s < 0.5 * mean));
    m_kpis[Low01]->setValue(fps(s.low01_60s), tr("fps"),
                        std::isnan(s.low01_60s) ? tr("needs 1000 frames")
                                                : tenSeconds(s.low01_10s, tr("fps")));
    m_kpis[Slowest]->setValue(fps(s.min60s), tr("fps"), tenSeconds(s.min10s, tr("fps")));
    // The percentiles behind the lows, for both windows.
    auto percentiles = [&](int w) {
        auto one = [](const char *name, double ms) {
            return std::isnan(ms) ? QStringLiteral("%1: –").arg(QLatin1String(name))
                                  : QStringLiteral("%1: %2 ms (%3 fps)")
                                        .arg(QLatin1String(name), number(ms, 1), number(1000.0 / ms));
        };
        return QStringList{one("P95", s.p95[w]), one("P99", s.p99[w]), one("P99.9", s.p999[w])}
            .join(QStringLiteral(", "));
    };
    const QString table = c ? tr("Frame time, 10 s: %1\nFrame time, 1 min: %2")
                                  .arg(percentiles(0), percentiles(1))
                            : QString();
    m_kpis[Low1]->setDetails(table);
    m_kpis[Low01]->setDetails(table);
    // GPU time and what it would allow, with the clocks it was taken at.
    const bool haveGpu = !std::isnan(s.gpu10s);
    const double frameMs = s.frames10s ? 1000.0 / m_fpsView->recentMean(now, kAverageWindow) : NAN;
    QString share;
    if (!haveGpu)
        share = tr("no measurement");
    else if (s.gpuLimited)
        share = tr("GPU-limited");
    else if (!std::isnan(frameMs))
    {
        const double percent = std::min(100.0, 100 * s.gpu10s / frameMs);
        share = tr("%1 % of the frame").arg(number(percent, percent < 10 ? 1 : 0));
    }
    m_kpis[GpuTime]->setValue(haveGpu ? number(s.gpu10s, 2) : QStringLiteral("–"), tr("ms"), share);
    m_kpis[GpuTime]->setDetails(c ? QString::fromStdString(c->gpuStatsText()) : QString());
    QString clocks;
    if (const SeriesStore *clock = gpuClockStore(); clock && !clock->tier(0).empty()
        && clock->tier(0).back().n)
        clocks = tr("at %1 MHz").arg(number(clock->tier(0).back().last * 1000));
    if (m_pstate >= 0)
        clocks += (clocks.isEmpty() ? QString() : QStringLiteral(" · "))
                  + QStringLiteral("P%1").arg(m_pstate);
    m_kpis[GpuMax]->setValue(haveGpu ? number(s.gpuMax) : QStringLiteral("–"), tr("fps"), clocks);
    m_kpis[Busiest]->setValue(m_cpu.ok ? number(smooth("kpi-busiest", m_cpu.busiest, now), 1)
                                       : QStringLiteral("–"),
                              tr("%"),
                              m_cpu.ok ? QString::fromStdString(m_cpu.busiestName) : QString(),
                              m_kpiGlow[Busiest].update(now, m_cpu.ok && m_cpu.busiest > 90));
    m_kpis[ProcessCpu]->setValue(m_cpu.ok ? number(smooth("kpi-process", m_cpu.process, now), 2)
                                          : QStringLiteral("–"),
                                 tr("cores"), tr("all threads"));
    m_kpis[Waiting]->setValue(std::isnan(s.acquire10s) ? QStringLiteral("–")
                                                       : number(s.acquire10s, 1),
                              tr("ms"), tr("per frame, 10 s"));
}

const SeriesStore *MainWindow::gpuClockStore() const
{
    for (const auto &a : m_averages) {
        if (a.card->title() == tr("Clocks"))
            return a.stores.front();
    }
    return nullptr;
}

void MainWindow::updateNotes()
{
    if (!m_framesNote)
        return;
    // A running application whose layer writes another version: its
    // frames can't be read, so say why there are none.
    QStringList other;
    uint32_t version = 0;
    for (const auto &i : m_frames->incompatible()) {
        if (!i.version || !i.running())
            continue;
        const QString name = i.comm.empty() ? tr("pid %1").arg(i.pid)
                                            : tr("%1 (pid %2)").arg(QString::fromStdString(i.comm)).arg(i.pid);
        if (!other.contains(name))
            other << name;
        version = i.version;
    }
    if (!other.isEmpty()) {
        const QString title = other.size() == 1
                                  ? tr("An application runs with another version of the gpuwatch layer")
                                  : tr("%1 applications run with another version of the gpuwatch layer")
                                        .arg(other.size());
        const QString text =
            tr("%1 uses layer protocol version %2, this gpuwatch reads version %3, so its frames "
               "cannot be read. A running application keeps the layer it loaded: install the layer "
               "built with this gpuwatch and restart the application.")
                .arg(other.join(QStringLiteral(", ")).toHtmlEscaped())
                .arg(version)
                .arg(GPUWATCH_SHM_VERSION);
        m_framesNote->setNote(title, text);
        m_bottleneckNote->setNote(title, text);
        return;
    }
    const QString title = tr("No Vulkan application with the gpuwatch layer is running");
    m_framesNote->setNote(title,
                          tr("The implicit layer VK_LAYER_OGKM_gpuwatch records the frames of Vulkan "
                             "applications, DXVK and vkd3d-proton games included. See the gpuwatch README "
                             "for installing it, or load it from the build directory with "
                             "<code>VK_ADD_IMPLICIT_LAYER_PATH</code>."));
    m_bottleneckNote->setNote(title,
                              tr("This page tells what limits the frame rate of a Vulkan application: the GPU, a "
                                 "thread on the CPU, vsync or a frame limiter. It needs the gpuwatch layer; see the "
                                 "Frames page."));
}

QComboBox *MainWindow::newClientBox(QWidget *parent)
{
    auto *box = new QComboBox(parent);
    box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    // Room for a typical "<game> · DXVK · 2560×1440 · FIFO" even while empty.
    box->setMinimumWidth(fontMetrics().horizontalAdvance(QLatin1Char('x')) * 40);
    box->setPlaceholderText(tr("No application"));
    box->setToolTip(tr("Application: the Vulkan applications that presented with the gpuwatch layer"));
    box->setAccessibleName(tr("Application"));
    connect(box, &QComboBox::activated, this, [this](int index) {
        const auto &clients = m_frames->clients();
        if (index < 0 || size_t(index) >= clients.size())
            return;
        m_clientPicked = true;
        selectClient(clients[size_t(index)].get());
    });
    m_clientBoxes.push_back(box);
    return box;
}

void MainWindow::buildBottleneckPage()
{
    m_gpuShareView = newStore();
    m_waitShareView = newStore();
    m_delayView = newStore();
    m_stallView = newStore();
    for (SeriesStore *&store : m_verdictViews)
        store = newStore();

    m_bottleneckPage = new QWidget(this);
    auto *layout = new QVBoxLayout(m_bottleneckPage);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *bar = new QHBoxLayout;
    bar->setContentsMargins(20, 16, 20, 0);
    bar->addWidget(newClientBox(m_bottleneckPage));
    // The verdict on one line next to the choice: in bold, the rule that
    // decided muted after it.
    bar->addSpacing(16);
    m_verdict = new QLabel(m_bottleneckPage);
    QFont bold = m_verdict->font();
    bold.setPointSizeF(bold.pointSizeF() * 1.15);
    bold.setWeight(QFont::DemiBold);
    m_verdict->setFont(bold);
    m_verdictRule = new ElidedLabel(m_bottleneckPage);
    m_verdictDot = new QLabel(QStringLiteral("●"), m_bottleneckPage);
    m_verdictDot->setFont(bold);
    m_verdictDot->hide();
    bar->addWidget(m_verdictDot);
    bar->addSpacing(4);
    bar->addWidget(m_verdict);
    bar->addSpacing(8);
    bar->addWidget(m_verdictRule, 1);
    layout->addLayout(bar);

    m_bottleneckStack = new QStackedWidget(m_bottleneckPage);
    auto *empty = new QWidget(m_bottleneckStack);
    auto *emptyLayout = new QVBoxLayout(empty);
    emptyLayout->setContentsMargins(20, 16, 20, 20);
    auto *note = new NoteCard(QString(), QString(), empty);
    m_bottleneckNote = note;
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(note, 100);
    row->addStretch(1);
    emptyLayout->addStretch(1);
    emptyLayout->addLayout(row);
    emptyLayout->addStretch(2);
    m_bottleneckStack->addWidget(empty);

    auto *content = new QWidget(m_bottleneckStack);
    auto *col = new QVBoxLayout(content);
    col->setContentsMargins(20, 12, 20, 20);
    col->setSpacing(12);

    // GPU share of the frame time and the busiest thread, both in %, and
    // under the chart a thin bar of the verdicts on its time axis.
    m_gpuShareCard = new SensorCard(tr("GPU and CPU"), tr("GPU time in % of the frame time; "
                                                          "busiest thread in % of a core"),
                                    Category::Utilization, content);
    m_gpuShareCard->chart()->addSeries({m_gpuShareView, Category::Utilization, ChartSeries::Kind::Gauge, false});
    m_gpuShareCard->chart()->addSeries({m_busiestView, Category::ClockAlt, ChartSeries::Kind::Gauge, false});
    m_gpuShareCard->chart()->setRange(0, 100, tr("%"));
    m_gpuShareCard->chart()->setShowAverage(m_showAverage);
    m_gpuShareCard->setSeriesKeys(tr("GPU share"), tr("GPU time in % of the frame time"),
                                  tr("Busiest thread"), Category::ClockAlt,
                                  tr("The application's busiest thread, in % of one core"));
    m_gpuShareCard->reserveValueWidth(QStringLiteral("100.0"));
    using Row = StateStrip::Row;
    m_verdictStrip = new StateStrip(m_gpuShareCard->chart(),
                                    {{tr("Bottleneck"), m_verdictViews[0], Category::Frames, Row::Kind::Stack}},
                                    m_gpuShareCard);
    // Stacked bottom to top in a fixed order; older buckets show the
    // shares of the verdicts in their time.
    m_verdictStrip->setStack(0, {{tr("GPU"), m_verdictViews[1], Category::Utilization},
                                 {tr("CPU"), m_verdictViews[2], Category::ClockAlt},
                                 {tr("CPU · all cores"), m_verdictViews[6], Category::Power},
                                 {tr("CPU · other load"), m_verdictViews[3], Category::Pressure},
                                 {tr("I/O / memory stalls"), m_verdictViews[5], Category::Memory},
                                 {tr("VSync / cap"), m_verdictViews[0], Category::Clock},
                                 {tr("Unclear"), m_verdictViews[4], Category::Bus}});

    static_cast<QVBoxLayout *>(m_gpuShareCard->layout())->addWidget(m_verdictStrip);

    m_waitCard = new SensorCard(tr("Waiting"),
                                tr("present wait in % of the frame time; run delay and I/O or memory "
                                   "stalls in % of the time"),
                                Category::Clock, content);
    m_waitCard->setToolTip(tr("Purple: the share of time the application's tasks stalled on I/O or "
                              "memory (pressure stall information of its cgroup, or of the system "
                              "where the cgroup is out of sight)."));
    m_waitCard->chart()->addSeries({m_waitShareView, Category::Clock, ChartSeries::Kind::Gauge, false});
    m_waitCard->chart()->addSeries({m_delayView, Category::Pressure, ChartSeries::Kind::Gauge, false});
    // Third, without a key: I/O and memory stalls, explained in the source
    // line and the tooltip.
    m_waitCard->chart()->addSeries({m_stallView, Category::Memory, ChartSeries::Kind::Gauge, false});
    m_waitCard->chart()->setRange(0, 100, tr("%"));
    m_waitCard->chart()->setShowAverage(m_showAverage);
    m_waitCard->setSeriesKeys(tr("Present wait"),
                              tr("Acquire, present and fence waits of the presenting thread"),
                              tr("Run delay"), Category::Pressure,
                              tr("Time the busiest thread was ready but waited for a core"));
    m_waitCard->setThirdKey(tr("I/O / memory stalls"), Category::Memory,
                            tr("The share of time the application's tasks stalled on I/O or memory "
                               "(pressure stall information of its cgroup, or of the system where "
                               "the cgroup is out of sight)"));
    m_waitCard->reserveValueWidth(QStringLiteral("100.0"));

    // The cards share the height 2:1, the table keeps its own.
    col->addWidget(m_gpuShareCard, 2);
    col->addWidget(m_waitCard, 1);

    // The crosshair over both charts and the verdict bar, as on the detail
    // pages, with the values at that time.
    auto *crosshair = m_bottleneckCrosshair = new Crosshair(
        m_gpuShareCard->chart(),
        [this](double age) {
            const int64_t now = m_gpuShareCard->chart()->now();
            const int seconds = int(std::round(age));
            QStringList lines;
            lines << (seconds < 60 ? tr("-%1 s").arg(seconds)
                                   : tr("-%1:%2 min").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')));
            auto value = [&](const QString &name, const SeriesStore *store) {
                const Bucket *b = store->bucketAt(now, int64_t(age * 1e9));
                return (!b || b->empty()) ? tr("%1: –").arg(name)
                                          : tr("%1: %2 %").arg(name, number(b->avg(), 1));
            };
            lines << value(tr("GPU share"), m_gpuShareView) << value(tr("Busiest thread"), m_busiestView)
                  << value(tr("Present wait"), m_waitShareView) << value(tr("Run delay"), m_delayView)
                  << value(tr("I/O / memory stalls"), m_stallView);
            const QString verdicts = m_verdictStrip->describe(age);
            if (!verdicts.isEmpty())
                lines << verdicts;
            return lines.join(QLatin1Char('\n'));
        },
        m_bottleneckPage);
    crosshair->addChart(m_gpuShareCard->chart());
    crosshair->addChart(m_waitCard->chart());
    crosshair->addStrip(m_verdictStrip);

    // The busiest threads right now.
    auto *table = new NoteCard(QString(), QString(), content);
    table->setMaximumWidth(QWIDGETSIZE_MAX);
    for (QLabel *l : table->findChildren<QLabel *>())
        l->hide();
    auto *grid = new QGridLayout;
    grid->setVerticalSpacing(1);
    grid->setHorizontalSpacing(12);
    const QStringList heads = {tr("Thread"), tr("TID"), tr("Core"), tr("CPU, % of a core"), tr("Run delay, %"),
                               tr("Major faults/s"), tr("I/O wait, %"), QString()};
    for (int c = 0; c < heads.size(); ++c) {
        auto *h = new QLabel(heads[c], table);
        h->setContentsMargins(6, 0, 6, 0);
        QFont bold = h->font();
        bold.setBold(true);
        h->setFont(bold);
        h->setForegroundRole(QPalette::WindowText);
        grid->addWidget(h, 0, c, c == 0 ? Qt::AlignLeft : Qt::AlignRight);
    }
    for (int r = 0; r < int(kTableRows); ++r) {
        // Before the labels, so it lies under them.
        auto *tint = new RowTint(table);
        tint->hide();
        grid->addWidget(tint, r + 1, 0, 1, int(heads.size()));
        m_rowTints.push_back(tint);
        std::vector<QLabel *> cells;
        for (int c = 0; c < int(heads.size()); ++c) {
            auto *l = new QLabel(table);
            l->setContentsMargins(6, 0, 6, 0);
            l->setForegroundRole(QPalette::WindowText);
            grid->addWidget(l, r + 1, c, c == 0 || c == 7 ? Qt::AlignLeft : Qt::AlignRight);
            cells.push_back(l);
        }
        m_threadRows.push_back(cells);
    }
    grid->setColumnStretch(8, 1);
    // Block I/O waits per thread need kernel.task_delayacct.
    m_threadGrid = grid;
    static_cast<QVBoxLayout *>(table->layout())->setContentsMargins(20, 10, 20, 10);
    static_cast<QVBoxLayout *>(table->layout())->addLayout(grid);
    col->addWidget(table);
    m_bottleneckStack->addWidget(content);
    layout->addWidget(m_bottleneckStack, 1);

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(m_bottleneckPage);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_pages->addWidget(scroll);
    m_sidebar->addEntry(tr("Bottleneck"), int(Category::Frames));

    // The badge on the overview's Frames card; both open this page.
    auto *cardBadge = new ClickBadge(tr("Bottleneck"), m_framesCard);
    m_framesCard->addTitleWidget(cardBadge);
    m_badgeWidgets.push_back(cardBadge);
    for (ClickBadge *b : m_badgeWidgets)
        b->onClick = [this]() { showPage(bottleneckPage()); };
}

void MainWindow::updateBottleneck(const FrameClient *c, int64_t now)
{
    if (!m_gpuShareView)
        return;
    const int64_t interval = kSampleMs * int64_t(1000000);
    using namespace bottleneck;
    Result result;
    FrameClient::Window w;
    const PressureSource::Share ioC = m_ioCgroup.sample(now), memC = m_memoryCgroup.sample(now);
    const PressureSource::Share ioS = m_ioSystem.sample(now), memS = m_memorySystem.sample(now);
    const PressureSource::Share cpuC = m_cpuCgroup.sample(now), cpuS = m_cpuSystem.sample(now);
    const double systemCores = m_systemCpu.sample();
    double faults = 0;
    for (const auto &u : m_cpu.top)
        faults += u.majorFaults;
    if (c && c->presenting(now)) {
        w = c->window(now, 1'000'000'000LL);
        Input in;
        in.frameMs = w.frameMs;
        in.jitter = w.jitter;
        in.blockedMs = w.blockedMs;
        in.gpuMs = w.gpuMs;
        in.gpuShare = w.gpuShare;
        in.vsync = c->presentMode == 2 || c->presentMode == 3;    // FIFO, FIFO relaxed
        in.spike = w.spike;
        in.ioStall = ioC.some;
        in.memoryStall = memC.some;
        in.systemIoStall = ioS.some;
        in.systemMemoryStall = memS.some;
        in.majorFaults = m_cpu.ok ? faults : NAN;
        in.cpuPressure = cpuC.some;
        in.systemCpuPressure = cpuS.some;
        in.processCores = m_cpu.ok ? m_cpu.process : NAN;
        in.systemBusyCores = systemCores;
        in.busyThreads = m_cpu.ok ? m_cpu.busyThreads : 0;
        in.cpuThrottled = m_cpuSample.packageThrottled || m_cpuSample.coreThrottled;
        in.cpuPowerLimited = m_cpuSample.powerLimited;
        if (m_cpu.ok) {
            in.busiest = m_cpu.busiest;
            in.busiestName = m_cpu.busiestName;
            in.busiestDelay = m_cpu.busiestDelay;
        }
        result = classify(in);
    }
    m_gpuShareView->add(now, 100 * w.gpuShare, interval);
    m_waitShareView->add(now, 100 * w.blockedMs / w.frameMs, interval);
    m_delayView->add(now, m_cpu.ok ? m_cpu.busiestDelay : NAN, interval);
    const bool cgroupSeen = !m_ioCgroup.path().empty();
    const double io = cgroupSeen ? ioC.some : ioS.some, memory = cgroupSeen ? memC.some : memS.some;
    const double stall = std::isnan(io) && std::isnan(memory)
                             ? NAN
                             : 100 * std::max(std::isnan(io) ? 0.0 : io, std::isnan(memory) ? 0.0 : memory);
    m_stallView->add(now, c && !c->ended ? stall : NAN, interval);
    for (int v = 0; v < 7; ++v)
        m_verdictViews[v]->add(now, result.verdict == Verdict::None ? NAN : double(int(result.verdict) == v + 1),
                               interval);
    // Without frames (the client paused, or ending) the page keeps its last
    // verdict, table and values rather than going blank.
    const bool presenting = c && c->presenting(now);
    // Who the other load is: a scan of all processes, once a second and
    // only while the verdict is (or just turned) other load.
    if (presenting) {
        if (result.verdict == Verdict::Contention || m_shownVerdict.verdict == Verdict::Contention) {
            if (now - m_processCpu.lastNs() >= ::ProcessCpu::kInterval)
                m_otherLoad = m_processCpu.sample(now, c->pid);
        } else if (m_processCpu.lastNs()) {
            m_processCpu.reset();
            m_otherLoad.clear();
        }
    }
    if (presenting)
        m_ranking.update(now, m_cpu.top);

    // Shown: the most frequent verdict of the last 2 s, so one odd
    // sample doesn't flip it.
    if (presenting || !c)
        m_verdicts.push_back(result);
    while (m_verdicts.size() > 8)
        m_verdicts.pop_front();
    // One count per Verdict, CpuAll the last.
    constexpr int kVerdicts = int(Verdict::CpuAll) + 1;
    int counts[kVerdicts] = {};
    for (const Result &r : m_verdicts)
        ++counts[int(r.verdict)];
    int best = 0;
    for (int v = 1; v < kVerdicts; ++v) {
        if (counts[v] > counts[best] || (best == 0 && counts[v] > 0))
            best = v;
    }
    m_shownVerdict = Result();
    for (auto it = m_verdicts.rbegin(); it != m_verdicts.rend(); ++it) {
        if (int(it->verdict) == best) {
            m_shownVerdict = *it;
            break;
        }
    }
    const QString text = QString::fromStdString(label(m_shownVerdict));
    // "cc1plus ×12 5.2 cores, firefox 1.1, kworker 0.3"
    QString otherLoad;
    if (m_shownVerdict.verdict == Verdict::Contention) {
        QStringList names;
        for (const ::ProcessCpu::Group &g : m_otherLoad) {
            QString name = QString::fromStdString(g.name);
            if (g.processes > 1)
                name += QStringLiteral(" ×%1").arg(g.processes);
            names << (names.isEmpty() ? tr("%1 %2 cores") : tr("%1 %2")).arg(name, number(g.cores, 1));
        }
        otherLoad = names.join(QStringLiteral(", "));
    }

    // The tooltip: what the verdict rests on.
    QStringList tip;
    if (m_shownVerdict.verdict != Verdict::None) {
        tip << tr("Bottleneck: %1").arg(text) << tr("Rule: %1").arg(QLatin1String(m_shownVerdict.rule));
        if (!otherLoad.isEmpty())
            tip << tr("Busiest other processes: %1").arg(otherLoad);
        tip << tr("Frame time %1 ms, GPU time %2 ms (%3 %), waiting %4 ms per frame")
                   .arg(number(w.frameMs, 1), number(w.gpuMs, 2), number(100 * w.gpuShare),
                        number(w.blockedMs, 1));
        for (const auto &u : m_cpu.top)
            tip << tr("%1: %2 % of a core, run delay %3 %%4")
                       .arg(QString::fromStdString(u.name), number(u.cpu), number(u.delay),
                            u.foreign ? tr(" (overlay, ignored)") : QString());
        auto pct = [](double v) { return std::isnan(v) ? QStringLiteral("–") : number(100 * v, 1); };
        tip << tr("I/O and memory stalls, the application's cgroup: %1 % / %2 %%3")
                   .arg(pct(ioC.some), pct(memC.some),
                        cgroupSeen ? QString() : tr(" (cgroup out of sight)"))
            << tr("I/O and memory stalls, system-wide: %1 % / %2 %").arg(pct(ioS.some), pct(memS.some))
            << tr("Waits for a core, the application's cgroup: %1 %%2; system-wide: %3 %")
                   .arg(pct(cpuC.some), cgroupSeen ? QString() : tr(" (out of sight)"), pct(cpuS.some))
            << tr("Cores busy: %1 by the application, %2 of %3 in all")
                   .arg(number(m_cpu.ok ? m_cpu.process : NAN, 1), number(systemCores, 1))
                   .arg(m_systemCpu.cores())
            << tr("Major page faults: %1/s; longest frame %2 × the median")
                   .arg(number(faults, 0), number(w.spike, 1));
        if (m_cpuSensors.hasThrottle())
            tip << tr("CPU throttled for temperature: package %1 %, most throttled core %2 % of the time")
                       .arg(number(100 * m_cpuSample.packageThrottle, 0), number(100 * m_cpuSample.coreThrottle, 0));
        if (m_cpuSensors.hasPower())
            tip << (m_cpuSample.powerLimited
                        ? tr("CPU package at its power limit: %1 W of %2 W")
                              .arg(number(m_cpuSample.power, 0), number(m_cpuSample.powerLimit, 0))
                        : tr("CPU package power: %1 W (limits %2 W long term, %3 W short term)")
                              .arg(number(m_cpuSample.power, 0), number(m_cpuSensors.longTermLimit(), 0),
                                   number(m_cpuSensors.shortTermLimit(), 0)));
        if (!m_shownVerdict.certain)
            tip << (m_shownVerdict.verdict == Verdict::Io
                        ? tr("The application's cgroup is out of sight: from the system's pressure, "
                             "a guess.")
                        : tr("No GPU time: the gpuwatch layer could not measure it, so the verdict is "
                             "a guess."));
    }
    const QString toolTip = tip.join(QLatin1Char('\n'));
    for (ClickBadge *b : m_badgeWidgets)
        b->setValue(text, toolTip.isEmpty() ? QString() : toolTip + tr("\nClick for the Bottleneck page."));

    if (m_pages->currentIndex() != bottleneckPage() || (!presenting && c && !m_bottleneckStale))
        return;
    m_bottleneckStale = false;
    m_verdict->setText(text.isEmpty() ? tr("No frames") : text);
    const QString rule = m_shownVerdict.verdict == Verdict::None
                             ? QString()
                             : otherLoad.isEmpty()
                                 ? tr("over the last second: %1").arg(QLatin1String(m_shownVerdict.rule))
                                 : tr("%1 · over the last second: %2")
                                       .arg(otherLoad, QLatin1String(m_shownVerdict.rule));
    // Elided to the room it has; the whole rule is in the tooltip.
    m_verdictRule->setFullText(rule);
    // The dot in the verdict's colour of the bar under the first chart.
    static const Category colors[] = {Category::Clock, Category::Clock, Category::Utilization,
                                      Category::ClockAlt, Category::Pressure, Category::Bus,
                                      Category::Memory, Category::Power};
    const Theme theme = Theme::fromPalette(palette());
    QPalette dot = m_verdictDot->palette();
    if (const QColor c = theme.color(colors[int(m_shownVerdict.verdict)]); dot.color(QPalette::WindowText) != c) {
        dot.setColor(QPalette::WindowText, c);
        m_verdictDot->setPalette(dot);
    }
    m_verdictDot->setVisible(m_shownVerdict.verdict != Verdict::None);
    QPalette muted = m_verdictRule->palette();
    if (const QColor c = Theme::fromPalette(palette()).muted; muted.color(QPalette::WindowText) != c) {
        muted.setColor(QPalette::WindowText, c);
        m_verdictRule->setPalette(muted);
    }
    m_verdict->setToolTip(toolTip);
    m_verdictRule->setToolTip(toolTip);
    if (m_verdictStrip->updateRows())
        m_verdictStrip->updateGeometry();
    m_bottleneckCrosshair->refresh();
    // Shown numbers smoothed over about a second, as on the other cards.
    auto shown = [&](const char *key, double v) { return number(smooth(key, v, now), 1); };
    m_gpuShareCard->setValue(shown("bn-gpu", 100 * w.gpuShare), tr("%"));
    m_gpuShareCard->setSecondValue(shown("bn-busiest", m_cpu.ok ? m_cpu.busiest : NAN), tr("%"));
    m_waitCard->setValue(shown("bn-wait", 100 * w.blockedMs / w.frameMs), tr("%"));
    m_waitCard->setSecondValue(shown("bn-delay", m_cpu.ok ? m_cpu.busiestDelay : NAN), tr("%"));
    m_waitCard->setThirdValue(shown("bn-stall", stall), tr("%"));
    const auto &rows = m_ranking.rows();
    for (size_t r = 0; r < m_threadRows.size(); ++r) {
        const bool have = r < rows.size();
        const auto *u = have ? &rows[r] : nullptr;
        m_threadRows[r][0]->setText(have ? QString::fromStdString(u->name) : QString());
        m_threadRows[r][1]->setText(have ? QString::number(u->tid) : QString());
        // The CPU it last ran on, P- or E-core on a hybrid CPU, and whether
        // that core was throttled for temperature in the last sample.
        QString core;
        bool coreThrottled = false;
        if (have && u->processor >= 0) {
            const auto type = m_cpuSensors.coreType(u->processor);
            core = (type == CpuSensors::CoreType::Performance ? tr("P %1")
                    : type == CpuSensors::CoreType::Efficient ? tr("E %1")
                                                              : QStringLiteral("%1"))
                       .arg(u->processor);
            coreThrottled = size_t(u->processor) < m_cpuSample.cpuThrottled.size()
                            && m_cpuSample.cpuThrottled[size_t(u->processor)];
        }
        m_threadRows[r][2]->setText(core);
        m_threadRows[r][3]->setText(have ? number(u->cpu, 1) : QString());
        m_threadRows[r][4]->setText(have ? number(u->delay, 1) : QString());
        m_threadRows[r][5]->setText(have ? number(u->majorFaults, 0) : QString());
        m_threadRows[r][6]->setText(have ? number(u->ioWait, 1) : QString());
        // The thread that presents the frames, tinted.
        const bool presents = have && c && c->presentTid() && u->tid == c->presentTid();
        QStringList notes;
        if (have && u->foreign)
            notes << tr("overlay, ignored");
        else if (presents)
            notes << tr("presents the frames");
        if (coreThrottled)
            notes << tr("core throttled");
        m_threadRows[r][7]->setText(notes.join(QStringLiteral(" · ")));
        m_rowTints[r]->setVisible(presents);
        // A thread of the application that holds a core or waits for one
        // shows red, and fades back after.
        double glow = 0;
        if (have) {
            const bool hot = !u->foreign && (u->cpu >= bottleneck::kThreadBusy
                                             || u->delay >= bottleneck::kContentionDelay || coreThrottled);
            glow = m_threadGlow[u->tid].update(now, hot);
        }
        const Theme theme = Theme::fromPalette(palette());
        const QColor a = theme.text, red = theme.color(Category::Pressure);
        const float t = float(glow);
        const QColor color = QColor::fromRgbF(a.redF() + t * (red.redF() - a.redF()),
                                              a.greenF() + t * (red.greenF() - a.greenF()),
                                              a.blueF() + t * (red.blueF() - a.blueF()));
        for (QLabel *cell : m_threadRows[r]) {
            QPalette p = cell->palette();
            if (p.color(QPalette::WindowText) != color) {
                p.setColor(QPalette::WindowText, color);
                cell->setPalette(p);
            }
        }
    }
    // Glows of threads that are gone.
    for (auto it = m_threadGlow.begin(); it != m_threadGlow.end();) {
        const bool listed = std::any_of(rows.begin(), rows.end(), [&](const auto &row) { return row.tid == it->first; });
        it = listed ? std::next(it) : m_threadGlow.erase(it);
    }
    // The I/O wait column only with delay accounting.
    const bool ioWait = m_threadCpu.hasIoWait();
    if (QLayoutItem *head = m_threadGrid->itemAtPosition(0, 6); head && head->widget())
        head->widget()->setVisible(ioWait);
    for (const auto &row : m_threadRows)
        row[6]->setVisible(ioWait);
}
