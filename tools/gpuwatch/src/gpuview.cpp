// SPDX-License-Identifier: MIT
#include "gpuview.h"
#include "optimizetext.h"
#include "pageorder.h"

#include "processtable.h"
#include "mainwindow.h"

#include "audiochannel.h"
#include "gpuchannel.h"

#include <QActionGroup>
#include <QSignalBlocker>
#include <QDateTime>
#include <QLocale>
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
#include <QButtonGroup>
#include <QComboBox>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QStandardItemModel>
#include <QMenu>
#include <QMouseEvent>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QBoxLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLinearGradient>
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
#include <unistd.h>

#include "chartwidget.h"
#include "crosshair.h"
#include "rangewindow.h"
#include "detailview.h"
#include "frameclients.h"
#include "kpitiles.h"
#include "keepabove.h"
#include "gpuinfo.h"
#include "gridcolumns.h"
#include "emblembutton.h"
#include "headerbadges.h"
#include "statestrip.h"
#include "nvmlworker.h"
#include "screenshot.h"
#include "sensorcard.h"
#include "sidebar.h"
#include "statusleds.h"
#include "windowframe.h"
#include "windowoutputs.h"
#include "seriesstore.h"
#include "theme.h"
#include "tintedicon.h"
#include "vidmemview.h"

namespace {

// Sampling stays at 4 Hz, the interval the store's tiers are sized for;
// the rate buttons only change how often the charts are redrawn.
constexpr int kSampleMs = 250;
// The most columns of cards on the overview, where its height is short.
constexpr int kMaxGridColumns = 5;
// Below this window width the sidebar collapses to its squares, unless
// it is kept expanded, and leaves the room to the pages.
constexpr int kSidebarCollapseBelow = 1200;

// Exclusive buttons for a chart's modes, like the reference charts' chips,
// at the right of a card's header: one group per key, the choice kept in
// the settings under key (chosen when there is none), pick called with
// it now and on each click. Groups added to the same box are set apart.
void addModeButtons(QHBoxLayout *box, QObject *context, const QString &key,
                    const std::vector<std::pair<QString, QString>> &options, int chosenByDefault,
                    std::function<void(int)> pick)
{
    QWidget *parent = box->parentWidget();
    if (box->count())
        box->addSpacing(12);
    auto *group = new QButtonGroup(parent);
    group->setExclusive(true);
    int chosen = QSettings().value(key, chosenByDefault).toInt();
    if (chosen < 0 || chosen >= int(options.size()))
        chosen = chosenByDefault;
    for (int i = 0; i < int(options.size()); ++i) {
        auto *b = new QToolButton(parent);
        b->setText(options[size_t(i)].first);
        b->setToolTip(options[size_t(i)].second);
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setChecked(i == chosen);
        group->addButton(b, i);
        box->addWidget(b);
    }
    QObject::connect(group, &QButtonGroup::idClicked, context, [key, pick](int id) {
        QSettings().setValue(key, id);
        pick(id);
    });
    pick(chosen);
}

// A box for mode buttons in a card's header.
QHBoxLayout *modeBox(QWidget *parent)
{
    auto *widget = new QWidget(parent);
    auto *box = new QHBoxLayout(widget);
    box->setContentsMargins(0, 0, 0, 0);
    box->setSpacing(6);
    return box;
}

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
    // In the muted colour of secondary text.
    void setMuted(bool muted)
    {
        m_muted = muted;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        QColor color = palette().color(QPalette::WindowText);
        if (m_muted)
            color.setAlphaF(0.65f);
        p.setPen(color);
        const QRect r = contentsRect();
        p.drawText(r, m_alignment | Qt::AlignVCenter, fontMetrics().elidedText(m_text, Qt::ElideRight, r.width()));
    }
    QSize sizeHint() const override { return {0, fontMetrics().height()}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

private:
    QString m_text;
    Qt::Alignment m_alignment = Qt::AlignLeft;
    bool m_muted = false;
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

// Lays a row of widgets out side by side while the view's scroll area is
// wide enough for that, else one under the other, so a narrow window does
// not scroll sideways.
class SideBySide : public QObject
{
public:
    SideBySide(QBoxLayout *row, QWidget *view)
        : QObject(view)
        , m_row(row)
        , m_view(view)
    {
        view->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *, QEvent *event) override
    {
        if (event->type() == QEvent::Resize || event->type() == QEvent::Show)
            apply();
        return false;
    }

private:
    void apply()
    {
        // The width it needs side by side, known while it is.
        if (m_row->direction() == QBoxLayout::LeftToRight)
            m_need = m_view->minimumSizeHint().width();
        const QWidget *room = m_view->parentWidget() ? m_view->parentWidget() : m_view;
        const bool wide = room->width() >= m_need;
        if (wide == (m_row->direction() == QBoxLayout::LeftToRight))
            return;
        m_row->setDirection(wide ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
        m_row->setSpacing(wide ? 32 : 16);
    }

    QBoxLayout *m_row;
    QWidget *m_view;
    int m_need = 0;
};

// A data rate in MB/s with one decimal; a fixed unit, as a switching one
// would make the number jump.
QString megabytesPerSec(double bytesPerSec)
{
    return number(bytesPerSec / 1e6, 1);
}

} // namespace

GpuView::GpuView(MainWindow &window, GpuChannel &channel, QWidget *parent)
    : QWidget(parent)
    , m_window(window)
    , m_options(window.options())
    , m_gpus(window.gpus())
    , m_recorder(&window.recorder())
    , m_gpuDevice(channel.device())
    , m_channel(&channel)
{
    m_clientDecorations = window.clientDecorations();
    m_sensorsConfig = window.sensorsConfig();
    m_keepAbove = window.keepAbove();
    m_gpuPowerProblem = QString::fromStdString(m_channel->powerProblem());
    if (!m_channel->sensors())
        m_gpuProblem = m_gpuDevice.pci.empty() ? window.noGpuReason() : QString::fromStdString(m_channel->problem());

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
    // The emblem, the sidebar's button, a toggle: down keeps it expanded,
    // up leaves it to the window's width.
    m_sidebarButton = new EmblemButton(this);
    connect(m_sidebarButton, &QAbstractButton::clicked, this, [this](bool on) {
        setSidebarMode(on ? QStringLiteral("expanded") : QStringLiteral("auto"));
    });
    header->addWidget(m_sidebarButton);
    // The GPU over the CPU: the GPU's name (or the choice of GPUs) with
    // performance state and PCIe link, under it the CPU's name, smaller
    // and muted.
    auto *gpuRow = new QHBoxLayout;
    gpuRow->setSpacing(8);
    gpuRow->addWidget(m_device);
    buildGpuChoice();
    if (m_gpuChoice)
        gpuRow->addWidget(m_gpuChoice);
    // The badges take the room that is left and shrink first.
    m_badges = new HeaderBadges(this);
    m_pstateBadge = m_badges->addBadge(tr("Perf"));
    m_linkBadge = m_badges->addBadge(tr("PCIe"));
    m_badges->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    gpuRow->addWidget(m_badges);
    gpuRow->addStretch(1);
    auto *names = new QVBoxLayout;
    names->setSpacing(1);
    names->addLayout(gpuRow);
    {
        // A plain label that lets the mouse through, so the header still
        // moves the window.
        auto *cpu = new ElidedLabel(this);
        cpu->setMuted(true);
        cpu->setAttribute(Qt::WA_TransparentForMouseEvents);
        QFont small = cpu->font();
        small.setPointSizeF(small.pointSizeF() * 0.85);
        cpu->setFont(small);
        if (m_gpuChoice) {
            // Under the text in the choice's box.
            QStyleOptionComboBox option;
            option.initFrom(m_gpuChoice);
            const QRect field = m_gpuChoice->style()->subControlRect(QStyle::CC_ComboBox, &option,
                                                                     QStyle::SC_ComboBoxEditField, m_gpuChoice);
            cpu->setContentsMargins(field.left(), 0, 0, 0);
        }
        QFile info(QStringLiteral("/proc/cpuinfo"));
        QString name = info.open(QIODevice::ReadOnly)
                           ? QString::fromStdString(CpuSensors::modelName(info.read(1 << 16).toStdString()))
                           : QString();
        if (!name.isEmpty() && m_recorder->cpu().sensors().hybrid())
            name += QStringLiteral(" · %1P+%2E").arg(m_recorder->cpu().sensors().performanceCores()).arg(m_recorder->cpu().sensors().efficientCores());
        cpu->setFullText(name);
        names->addWidget(cpu);
    }
    // The emblem as high as both lines, its top with the GPU's line; the
    // glow's room around it is taken from the header's margins.
    m_sidebarButton->setSide(names->sizeHint().height());
    header->setAlignment(m_sidebarButton, Qt::AlignTop);
    names->setContentsMargins(0, EmblemButton::kGlow, 0, 0);
    header->addLayout(names, 0);
    {
        // The product's name, centred in the room that is left; it gives
        // way first.
        auto *title = new ElidedLabel(this);
        title->setTextAlignment(Qt::AlignHCenter);
        title->setAttribute(Qt::WA_TransparentForMouseEvents);
        QFont font = title->font();
        font.setPointSizeF(font.pointSizeF() * 1.15);
        font.setBold(true);
        font.setLetterSpacing(QFont::PercentageSpacing, 104);
        title->setFont(font);
        title->setFullText(QStringLiteral("gpuwatch"));
        header->addWidget(title, 1);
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
    connect(m_fullScreen, &QToolButton::clicked, this, [this](bool on) { m_window.setFullScreen(on); });
    header->addWidget(m_fullScreen);
    updateFullScreenButton();

    // Keep above other windows: a window flag on X11; on Wayland there is
    // no protocol for it, so it asks KWin through a script.
    m_pin = new QToolButton(this);
    m_pin->setCheckable(true);
    connect(m_pin, &QToolButton::toggled, this, [this](bool on) {
        m_keepAbove->set(on);
        QSettings().setValue(QStringLiteral("keepAbove"), on);
    });
    header->addWidget(m_pin);
    updatePinButton();

    // The buttons a little larger and heavier, on a frosted plate where
    // they lie over the ornament (AccentStyle), so they read clearly.
    for (QToolButton *button : {m_rateButton, m_smoothButton, m_pause, m_shotButton, m_themeButton,
                                m_fullScreen, m_pin}) {
        button->setProperty("gpuwatchPlate", true);
        button->setIconSize(QSize(20, 20));
        QFont font = button->font();
        font.setWeight(QFont::DemiBold);
        button->setFont(font);
        button->setMinimumHeight(30);
    }

    if (m_clientDecorations) {
        // A thin separator, then the window buttons.
        auto *separator = new Separator(this);
        header->addSpacing(5);
        header->addWidget(separator);
        header->addSpacing(5);
        auto *minimize = new WindowButton(WindowButton::Kind::Minimize, this);
        minimize->setToolTip(tr("Minimise"));
        connect(minimize, &QAbstractButton::clicked, &m_window, &QWidget::showMinimized);
        m_maximize = new WindowButton(WindowButton::Kind::Maximize, this);
        connect(m_maximize, &QAbstractButton::clicked, this, [this]() { m_window.toggleMaximized(); });
        // F11 and Esc do fullscreen; the header needs no button for it.
        m_fullScreen->hide();
        auto *close = new WindowButton(WindowButton::Kind::Close, this);
        close->setToolTip(tr("Close"));
        connect(close, &QAbstractButton::clicked, &m_window, &QWidget::close);
        header->addWidget(minimize);
        header->addWidget(m_maximize);
        header->addWidget(close);
    }
    auto *toggle = new QShortcut(QKeySequence(Qt::Key_F11), this);
    connect(toggle, &QShortcut::activated, this, [this]() { m_window.setFullScreen(!m_window.isFullScreen()); });
    auto *leave = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(leave, &QShortcut::activated, this, [this]() { m_window.setFullScreen(false); });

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
    // Transparent between the cards, where the ornament may show
    // (setWidget() made the content fill its background).
    scroll->viewport()->setAutoFillBackground(false);
    content->setAutoFillBackground(false);

    // Sidebar on the left; the header with the controls above the pages.
    m_pages = new QStackedWidget(this);
    m_pages->addWidget(scroll);
    m_sidebar = new Sidebar(this);
    m_sidebar->addEntry(tr("Overview"));
    m_sidebar->setCurrent(0);
    m_sidebar->onSelect = [this](int page) { showPage(page); };
    m_header = new QWidget(this);
    // The emblem's left edge with the sidebar's colour squares', as far
    // from the window's top as from its left.
    const int emblemInset = int(std::round(Sidebar::squareLeft()));
    header->setContentsMargins(emblemInset - EmblemButton::kGlow, emblemInset - EmblemButton::kGlow,
                               m_clientDecorations ? 12 : 20, 10 - EmblemButton::kGlow);
    m_header->setLayout(header);
    // The header across the window, so its buttons stay where they are
    // when the sidebar collapses; the sidebar under it, left of the pages
    // and the status bar.
    auto *right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    right->addWidget(m_pages, 1);
    auto *columns = new QHBoxLayout;
    columns->setContentsMargins(0, 0, 0, 0);
    columns->setSpacing(0);
    columns->addWidget(m_sidebar);
    columns->addLayout(right, 1);
    auto *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(0);
    rows->addWidget(m_header);
    rows->addLayout(columns, 1);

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
            {tr("GPU or CPU hot"), tr("HOT"), Category::Critical},
            {tr("Fan stopped"), tr("FAN"), Category::Critical},
            {tr("Power delivery"), tr("POWER"), Category::GpuPower},
            {tr("PCIe link downgraded under load"), tr("PCIe"), Category::PcieRx},
            {tr("Video memory allocation failed"), tr("VRAM"), Category::Critical},
            {tr("Xid error"), tr("XID"), Category::Critical},
        };
        for (const auto &[name, shortName, color] : alarms)
            m_alarms->setLedVisible(m_alarms->addLed(name, shortName, color), false);
        m_alarms->setToolTipProvider([this](int item) {
            for (const BackgroundAlarm &b : m_backgroundAlarms) {
                if (b.led != item)
                    continue;
                const QString what[] = {
                    tr("at 90 °C or more or throttled for temperature"),
                    tr("its hardware cut the clocks by half or more (HW slowdown, power brake)"),
                    tr("its PCIe link runs below its maximum generation or width while it is busy"),
                };
                return tr("%1, not shown: %2. Click to show it.").arg(b.view->gpuTag(), what[b.alarm]);
            }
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
        m_systemFanShown.assign(m_recorder->fans().fans().fans().size(), false);
        m_systemFanColors.assign(m_recorder->fans().fans().fans().size(), Category::SystemFan1);
    }
    buildCards();
    buildLeds();
    updateMinimumWidth();
    // Before the detail pages: the Frames page reads the clients.
    m_frameRecorder = &m_recorder->frames();
    m_frames = &m_frameRecorder->clients();
    m_selection = m_frameRecorder->selection();
    // Without NVML (not an NVIDIA GPU) all pages at once, else once it is
    // known which cards there are.
    if (m_channel->nvmlStatus() == GpuChannel::NvmlStatus::Unavailable)
        buildDetails();

    // The choices of the last run.
    QSettings settings;
    m_redrawTimer = new QTimer(this);
    connect(m_redrawTimer, &QTimer::timeout, this, &GpuView::redraw);
    setRedrawRate(settings.value(QStringLiteral("redrawRate"), 4).toInt());
    smooth->setChecked(settings.value(QStringLiteral("smooth"), false).toBool());
    setShowAverage(settings.value(QStringLiteral("average"), true).toBool());
    m_sidebarMode = settings.value(QStringLiteral("sidebar"), QStringLiteral("auto")).toString();
    applySidebarMode();
    {
        // The vendor's colour: an ornament and a line in it, nothing of
        // the vendor's own marks.
        const std::string &driver = m_gpuDevice.driver;
        const char *vendor = driver == "nvidia" || m_gpuDevice.vendor == 0x10de  ? "nvidia"
                             : driver == "amdgpu" || m_gpuDevice.vendor == 0x1002 ? "amd"
                             : driver == "i915" || driver == "xe" || m_gpuDevice.vendor == 0x8086 ? "intel"
                                                                                                  : nullptr;
        if (vendor) {
            // The originals as drawn, their glow inside these rects.
            const QRect crop = std::string(vendor) == "nvidia" ? QRect(176, 43, 1317, 620)
                               : std::string(vendor) == "amd"  ? QRect(158, 28, 1348, 685)
                                                               : QRect(175, 32, 1332, 666);
            m_ornamentImage = QImage(QStringLiteral(":/ornament-%1.png").arg(QLatin1String(vendor))).copy(crop);
            m_vendorColor = QColor(QLatin1String(std::string(vendor) == "nvidia" ? "#76B900"
                                                 : std::string(vendor) == "amd" ? "#ED1C24"
                                                                                : "#0071C5"));
            // Gold after the green, amber after the red, cyan after the blue.
            m_vendorAccent = QColor(QLatin1String(std::string(vendor) == "nvidia" ? "#D4C21A"
                                                  : std::string(vendor) == "amd" ? "#F59A23"
                                                                                 : "#2BC0E4"));
            m_sidebarButton->setEmblem(QImage(QStringLiteral(":/emblem-%1.png").arg(QLatin1String(vendor))),
                                       m_vendorColor);
        }
        setOrnament(settings.value(QStringLiteral("ornament"), true).toBool());
    }
    if (m_keepAbove->isAvailable() && settings.value(QStringLiteral("keepAbove"), false).toBool()) {
        // Before the window is shown: KeepAbove's KWin script waits for it.
        m_pin->setChecked(true);
    }
    const QString scheme = settings.value(QStringLiteral("colorScheme")).toString();
    if (scheme == QLatin1String("light"))
        setColorScheme(ColorScheme::Light);
    else if (scheme == QLatin1String("dark"))
        setColorScheme(ColorScheme::Dark);

    watchConfig();

    m_statusTimer = new QTimer(this);
    connect(m_statusTimer, &QTimer::timeout, this, &GpuView::updateStatus);
    m_statusTimer->start(1000);
    updateStatus();
}

GpuView::~GpuView() = default;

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

QIcon GpuView::tinted(const QIcon &icon, bool checkable) const
{
    // The icon theme's monochrome icons in our colours, so they read on a
    // dark palette too: for a checkable button in the text colour when off
    // and in the accent colour when on, as AccentStyle draws the header's.
    // Tinted at the size and device pixel ratio they are drawn at, which
    // can change after this (tintedicon.h).
    const QColor text = palette().color(QPalette::ButtonText);
    const QColor on = checkable ? Theme::fromPalette(palette()).color(Category::Accent) : text;
    return tintedIcon(icon, text, on, palette().color(QPalette::Disabled, QPalette::ButtonText));
}

void GpuView::takeScreenshot(bool ask)
{
    const int page = m_pages->currentIndex();
    if (DetailView *d = detailOn(page))
        d->clearCrosshair();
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

void GpuView::updatePinButton()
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
    icon.addPixmap(pin(theme.color(Category::Accent), true), QIcon::Normal, QIcon::On);
    m_pin->setIcon(icon);
}

void GpuView::updatePauseIcon()
{
    const QIcon icon = QIcon::fromTheme(QStringLiteral("media-playback-pause"));
    if (!icon.isNull() && m_pause)
        m_pause->setIcon(tinted(icon, true));
    if (m_shotButton) {
        // The symbolic one first: Breeze's camera-photo is a full-colour
        // camera from 24 px on, which KDE's icon engine also takes for a
        // 20 px button at a scale of 1.25, and which tinted becomes a
        // filled block. The symbolic one is monochrome at every size.
        QIcon camera = QIcon::fromTheme(QStringLiteral("camera-photo-symbolic"));
        if (camera.isNull())
            camera = QIcon::fromTheme(QStringLiteral("camera-photo"));
        if (camera.isNull())
            camera = QIcon::fromTheme(QStringLiteral("document-save"));
        if (camera.isNull())
            m_shotButton->setText(tr("Save"));
        else
            m_shotButton->setIcon(tinted(camera));
    }
}

void GpuView::setColorScheme(ColorScheme scheme)
{
    // Every view first, so none takes the palette for one of its own.
    m_window.followScheme(int(scheme));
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

void GpuView::applySchemePalette()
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

void GpuView::updateThemeButton()
{
    const int s = int(m_scheme);
    // Own icons: the icon themes draw these in colour, or not at all.
    const QIcon icon = schemeIcon(s, palette().color(QPalette::ButtonText), devicePixelRatioF());
    m_themeButton->setIcon(icon);
    const QString state[] = {tr("System"), tr("Light"), tr("Dark")};
    m_themeButton->setToolTip(tr("Colour scheme: %1").arg(state[s]));
}

void GpuView::updateDeviceLabel()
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
    if (!gpuSensors())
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

void GpuView::buildGpuChoice()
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
            [this](int index) { m_window.switchGpu(m_gpuChoice->itemData(index).toString()); });
}

void GpuView::changeEvent(QEvent *event)
{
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
        updateSidebarButton();
        applyTint();
        applyGlass();
        retintSettings();
    }
    QWidget::changeEvent(event);
}

void GpuView::windowStateChanged()
{
    updateFullScreenButton();
    if (!m_clientDecorations)
        return;
    const bool full = m_window.isFullScreen(), maximized = m_window.isMaximized();
    m_maximize->setKind(full || maximized ? WindowButton::Kind::Restore : WindowButton::Kind::Maximize);
    m_maximize->setToolTip(full ? tr("Leave fullscreen") : maximized ? tr("Restore") : tr("Maximise (F11: fullscreen)"));
}

std::vector<QWidget *> GpuView::dragAreas() const
{
    return {m_header, m_device, m_badges};
}

void GpuView::updateFullScreenButton()
{
    const bool on = m_window.isFullScreen();
    m_fullScreen->setChecked(on);
    const QIcon icon = tinted(QIcon::fromTheme(on ? QStringLiteral("view-restore")
                                                  : QStringLiteral("view-fullscreen")),
                              true);
    m_fullScreen->setIcon(icon);
    m_fullScreen->setText(icon.isNull() ? tr("Fullscreen") : QString());
}

void GpuView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    applySidebarMode();
}

void GpuView::setShowAverage(bool on)
{
    m_showAverage = on;
    for (auto *card : m_cards)
        card->chart()->setShowAverage(on);
    if (m_framesPageCard)
        m_framesPageCard->chart()->setShowAverage(on);
    if (m_vramMapCard)
        m_vramMapCard->chart()->setShowAverage(on);
    if (m_cpuPageCard)
        m_cpuPageCard->chart()->setShowAverage(on);
}

void GpuView::setSidebarMode(const QString &mode)
{
    m_sidebarMode = mode == QLatin1String("expanded") ? mode : QStringLiteral("auto");
    QSettings().setValue(QStringLiteral("sidebar"), m_sidebarMode);
    applySidebarMode();
    syncSettingsPage();
}

void GpuView::setOrnament(bool on)
{
    m_ornament = on;
    // The ornament's line replaces the sidebar's top divider.
    m_sidebar->setTopDivider(!m_ornament || m_ornamentImage.isNull());
    applyTint();
    applyGlass();
    update();
}

QColor GpuView::tintColor() const
{
    // A slight cast of the vendor's colour on a dark palette, fainter on a
    // light one; none without the ornament.
    if (!m_ornament || !m_vendorColor.isValid())
        return QColor();
    QColor tint = m_vendorColor;
    tint.setAlphaF(Theme::fromPalette(QApplication::palette()).dark ? 0.04 : 0.02);
    return tint;
}

void GpuView::applyTint()
{
    // For the cards' corners and frames (paintCard()), and this view's
    // background (paintEvent()).
    const QColor tint = tintColor();
    if (property("gpuwatchTint").value<QColor>() == tint && property("gpuwatchTint").isValid() == tint.isValid())
        return;
    setProperty("gpuwatchTint", tint.isValid() ? QVariant(tint) : QVariant());
    for (QWidget *w : findChildren<QWidget *>())
        w->update();
    update();
}

double GpuView::crossfade() const
{
    if (!m_fadeStart || m_fadeFrom.isNull())
        return 1;
    return std::clamp(double(monotonicNs() - m_fadeStart) / (kCrossfadeMs * 1e6), 0.0, 1.0);
}

void GpuView::prepareOrnament()
{
    if (!m_ornament || m_ornamentImage.isNull())
        return;
    const qreal dpr = devicePixelRatioF();
    const int height = kOrnamentHeight;
    if (!m_ornamentScaled.isNull() && m_ornamentScaled.devicePixelRatio() == dpr
        && int(std::round(m_ornamentScaled.deviceIndependentSize().height())) == height)
        return;
    // Downscaled from the original by area averaging: each pixel the mean
    // of the pixels it covers, so the fine lines neither alias nor blur.
    const int h = int(std::round(height * dpr));
    const int w = int(std::round(double(h) * m_ornamentImage.width() / m_ornamentImage.height()));
    const QImage scaled = m_ornamentImage.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_ornamentScaled = QPixmap::fromImage(scaled);
    m_ornamentScaled.setDevicePixelRatio(dpr);
    // The frosted glass: the same, with room for the blur to the left and
    // below, blurred by scaling down to a tenth and up again, twice. Once
    // per size; the cards and charts only copy their part of it.
    const int pad = int(std::round(kGlassBlur * dpr));
    QImage glass(w + pad, h + pad, QImage::Format_ARGB32_Premultiplied);
    glass.fill(Qt::transparent);
    {
        QPainter p(&glass);
        p.drawImage(pad, 0, scaled);
    }
    const QSize full = glass.size();
    for (int i = 0; i < 2; ++i)
        glass = glass.scaled(std::max(1, full.width() / 10), std::max(1, full.height() / 10), Qt::IgnoreAspectRatio,
                             Qt::SmoothTransformation)
                    .scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m_glass = QPixmap::fromImage(glass);
    m_glass.setDevicePixelRatio(dpr);
    applyGlass();
}

void GpuView::applyGlass()
{
    // For paintGlass(): the cards and charts over the corner.
    if (!m_ornament || m_glass.isNull()) {
        if (property("gpuwatchGlass").isValid()) {
            setProperty("gpuwatchGlass", QVariant());
            update();
        }
        return;
    }
    setProperty("gpuwatchGlass", QVariant::fromValue(m_glass));
    setProperty("gpuwatchGlassOpacity", Theme::fromPalette(QApplication::palette()).dark ? kGlassDark : kGlassLight);
    // The glass stays with the window while the pages scroll: what moves
    // must be drawn anew, not copied.
    for (QScrollArea *scroll : findChildren<QScrollArea *>()) {
        if (scroll->property("gpuwatchGlassScroll").toBool())
            continue;
        scroll->setProperty("gpuwatchGlassScroll", true);
        connect(scroll->verticalScrollBar(), &QScrollBar::valueChanged, scroll->viewport(), [this, scroll]() {
            if (property("gpuwatchGlass").isValid())
                scroll->viewport()->update();
        });
    }
    update();
}

void GpuView::paintEvent(QPaintEvent *event)
{
    if (!m_ornament || m_ornamentImage.isNull())
        return;
    QPainter p(this);
    // The window's background with the vendor's cast; the sidebar and the
    // cards paint their own. Not faded after a switch: only the corner and
    // the line are repainted while fading, and whatever else repaints then
    // (a table, the status bar) would keep a cast between the two.
    const double fade = crossfade();
    const QColor tint = tintColor();
    p.setRenderHint(QPainter::Antialiasing);
    if (m_window.isFramed()) {
        // The window's rounded top corners stay clear.
        const double r = WindowFrame::kRadius;
        QPainterPath shape;
        shape.setFillRule(Qt::WindingFill);
        shape.addRoundedRect(QRectF(rect()).adjusted(0, 0, 0, r), r, r);
        shape.addRect(QRectF(rect()).adjusted(0, r, 0, 0));
        p.setClipPath(shape.simplified());
    }
    p.fillRect(event->rect(), ::tinted(palette().color(QPalette::Window), tint));
    // The corner in the window's top right, behind the header and the
    // pages: it shows where nothing opaque lies over it, around the header's
    // buttons and between the cards.
    prepareOrnament();
    const QSize size = m_ornamentScaled.deviceIndependentSize().toSize();
    const QRect corner(width() - size.width(), 0, size.width(), size.height());
    const double opacity = Theme::fromPalette(palette()).dark ? 0.42 : 0.32;
    if (fade < 1) {
        // The other GPU's ornament fading out under this one's.
        const QSizeF from = m_fadeFrom.deviceIndependentSize();
        p.setOpacity(opacity * (1 - fade));
        p.drawPixmap(QPointF(width() - from.width(), 0), m_fadeFrom);
    }
    if (event->rect().intersects(corner)) {
        p.setOpacity(opacity * fade);
        p.drawPixmap(corner.topLeft(), m_ornamentScaled);
    }
    p.setOpacity(1);
    // Under the header a line in the vendor's colour, through a lighter
    // neighbour of it and back, that runs out
    // through darker shades into the frame's colour toward the right.
    const QColor frame = Theme::fromPalette(palette()).frame;
    const QColor window = palette().color(QPalette::Window);
    auto mix = [](const QColor &a, const QColor &b, double t) {
        return QColor::fromRgbF(float(a.redF() + (b.redF() - a.redF()) * t),
                                float(a.greenF() + (b.greenF() - a.greenF()) * t),
                                float(a.blueF() + (b.blueF() - a.blueF()) * t));
    };
    const double y = m_header->geometry().bottom() + 0.5;
    // Gone where the ornament begins.
    const double end = std::max(width() * 0.5, width() - m_ornamentScaled.deviceIndependentSize().width());
    const QColor vendor = fade < 1 ? mix(m_fadeFromColor, m_vendorColor, fade) : m_vendorColor;
    const QColor accent = fade < 1 ? mix(m_fadeFromAccent, m_vendorAccent, fade) : m_vendorAccent;
    QLinearGradient line(0, y, end, y);
    line.setColorAt(0.0, vendor);
    line.setColorAt(0.12, vendor);
    line.setColorAt(0.28, accent);
    line.setColorAt(0.45, vendor);
    line.setColorAt(0.65, mix(vendor, window, 0.45));
    line.setColorAt(0.85, frame);
    QColor gone = frame;
    gone.setAlpha(0);
    line.setColorAt(1.0, gone);
    p.setPen(QPen(QBrush(line), 1.5));
    p.drawLine(QPointF(0, y), QPointF(end, y));
}

void GpuView::applySidebarMode()
{
    // Automatic: below this the sidebar shows its colour squares only.
    const bool collapsed = m_sidebarMode != QLatin1String("expanded") && width() < kSidebarCollapseBelow;
    if (m_sidebar->isCollapsed() != collapsed)
        m_sidebar->setCollapsed(collapsed);
    updateSidebarButton();
}

void GpuView::updateSidebarButton()
{
    if (!m_sidebarButton)
        return;
    const bool on = m_sidebarMode == QLatin1String("expanded");
    m_sidebarButton->setChecked(on);
    // Without the vendor's emblem.
    m_sidebarButton->setFallbackIcon(tinted(QIcon::fromTheme(QStringLiteral("application-menu")), true));
    m_sidebarButton->setToolTip(tr("Keep the sidebar expanded, also in a narrow window"));
}

int GpuView::gridColumns() const
{
    // How many columns of the widest card's minimum fit beside each other,
    // with the spacing and margins, and room for the vertical scroll bar
    // whether it shows or not, so the switch doesn't toggle it; how many
    // rows of the highest card's minimum fit the height. Up to 3 columns,
    // balanced, more where the height is short (see gridcolumns.h).
    int width = 0, height = 0, shown = 0;
    for (const SensorCard *c : m_cards) {
        if (c->isHidden())
            continue;
        ++shown;
        width = std::max(width, c->minimumSizeHint().width());
        height = std::max(height, c->minimumSizeHint().height());
    }
    const QMargins margins = m_overviewScroll->widget()->layout()->contentsMargins();
    const int bar = m_overviewScroll->verticalScrollBar()->isVisible() ? 0 : m_overviewScroll->verticalScrollBar()->sizeHint().width();
    const int room = m_overviewScroll->viewport()->width() - bar - margins.left() - margins.right();
    const int spacing = m_grid->horizontalSpacing();
    const int widthFit = width > 0 ? std::max(1, (room + spacing) / (width + spacing)) : 1;
    const int vroom = m_overviewScroll->viewport()->height() - margins.top() - margins.bottom();
    const int vspacing = m_grid->verticalSpacing();
    const int rowsFit = height > 0 ? std::max(1, (vroom + vspacing) / (height + vspacing)) : 1;
    return ::gridColumns(shown, std::min(widthFit, kMaxGridColumns), 3, rowsFit);
}

void GpuView::relayoutGrid()
{
    // The categories, GPU and CPU side by side in each, in a fixed order;
    // Video, Audio and Frames last, as they show only while they have something
    // to show.
    std::vector<SensorCard *> order;
    const QString titles[] = {tr("Power"), tr("Clocks"), tr("Temperature"), tr("Utilization"), tr("Memory"),
                              tr("Driver events"), tr("PCIe"), tr("Fans"), tr("Video"), tr("Audio"), tr("Frames")};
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
    // The shown cards in their order, the hidden ones after them.
    std::stable_partition(order.begin(), order.end(), [](const SensorCard *c) { return !c->isHidden(); });
    m_gridColumns = gridColumns();
    const size_t columns = size_t(m_gridColumns);
    for (size_t n = 0; n < order.size(); ++n)
        m_grid->addWidget(order[n], int(n / columns), int(n % columns));
    for (int c = 0; c < kMaxGridColumns; ++c)
        m_grid->setColumnStretch(c, c < m_gridColumns ? 1 : 0);
    m_overviewScroll->widget()->updateGeometry();
}

void GpuView::showPage(int page)
{
    // A page built since takes the glass too.
    applyGlass();
    m_pages->setCurrentIndex(page);
    m_sidebar->setCurrent(page);
    if (m_settingsPage >= 0)
        settingsPageShown(page == m_settingsPage);
    if (page == m_settingsPage)
        updateSensorSettingValues();
    if (DetailView *d = detailOn(page))
        d->refresh(monotonicNs());
}

DetailView *GpuView::detailOn(int page) const
{
    const auto it = m_pageDetails.find(page);
    return it == m_pageDetails.end() ? nullptr : it->second;
}

void GpuView::queuePage(const QString &name, QWidget *widget, Category category, DetailView *detail)
{
    m_builtPages.push_back({name, widget, category, detail});
}

void GpuView::placePages()
{
    std::vector<QString> names;
    for (const BuiltPage &p : m_builtPages)
        names.push_back(p.name);
    for (const pageorder::Slot &slot : pageorder::arrange(names)) {
        const BuiltPage &p = m_builtPages[slot.page];
        const int page = m_pages->addWidget(p.widget);
        if (slot.groupStart)
            m_sidebar->startGroup();
        m_sidebar->addEntry(p.name, int(p.category));
        if (p.detail)
            m_pageDetails[page] = p.detail;
        if (p.widget == m_bottleneckScroll)
            m_bottleneckPageIndex = page;
        if (p.widget == m_optimizeScroll) {
            m_optimizePageIndex = page;
            m_sidebar->setMark(page, QStringLiteral("*"),
                               tr("Experimental: the rules and the catalog of options are experience, to be "
                                  "sharpened with measurements."));
        }
    }
    m_builtPages.clear();
}

void GpuView::buildDetails()
{
    if (m_detailsBuilt)
        return;
    m_detailsBuilt = true;
    addFansCard();
    buildFrames();
    const QString order[] = {tr("Power"), tr("Clocks"), tr("Temperature"), tr("Utilization"), tr("Video"),
                             tr("Memory"), tr("PCIe"), tr("Fans"), tr("Driver events"), tr("Audio")};
    for (const QString &title : order) {
        auto it = std::find_if(m_averages.begin(), m_averages.end(),
                               [&](const AverageSource &a) { return a.card->title() == title; });
        if (it == m_averages.end())
            continue;
        const AverageSource &a = *it;
        std::vector<DetailView::Series> series;
        if (a.counter) {
            for (const auto &src : m_counters) {
                DetailView::Series one{src.name, &src.counter->store, a.unit, 1, true};
                for (const auto &e : src.counter->entries)
                    one.parts.emplace_back(QString::fromStdString(e->name), &e->store);
                series.push_back(std::move(one));
            }
        } else {
            const QStringList names = a.card->seriesNames();
            series.push_back({names.value(0), a.stores.front(), a.unit, a.decimals, false, a.scale});
            if (a.second)
                series.push_back({names.value(1), a.second, a.unit, a.decimals, false, a.scale});
        }
        // The powers' energy since the start; the CPU's where RAPL is
        // closed with why.
        if (title == tr("Power")) {
            for (DetailView::Series &s : series) {
                if (s.store && s.store == gpuPowerStore()) {
                    s.energy = &m_gpuEnergy;
                } else if (s.store == m_recorder->cpu().power()) {
                    s.energy = &m_cpuEnergy;
                    if (!m_recorder->cpu().sensors().hasPower())
                        s.energyMissing = raplHint();
                }
            }
        }
        // The engines beside what the cards show.
        if (title == tr("Utilization") && hasGpu(GpuQuantity::EngineRender))
            series.push_back({tr("Render engine"), m_channel->store(GpuQuantity::EngineRender), tr("%"), 1});
        const bool video = a.card == m_videoCard;
        if (video) {
            if (hasGpu(GpuQuantity::EngineRender))
                series.push_back({tr("Render engine"), m_channel->store(GpuQuantity::EngineRender), tr("%"), 1});
            if (hasGpu(GpuQuantity::EngineCopy))
                series.push_back({m_gpuDevice.driver == "amdgpu" ? tr("Copy engine (SDMA)") : tr("Copy engine (blitter)"),
                                  m_channel->store(GpuQuantity::EngineCopy), tr("%"), 1});
            // NVIDIA: the engines beside NVDEC and NVENC.
            if (SeriesStore *jpeg = m_channel->engineStore(NvmlEngine::Jpeg))
                series.push_back({tr("JPEG decoder (NVJPG)"), jpeg, tr("%"), 1});
            if (SeriesStore *ofa = m_channel->engineStore(NvmlEngine::Ofa))
                series.push_back({tr("Optical flow (OFA)"), ofa, tr("%"), 1});
        }
        const bool memory = a.card == m_memoryCard;
        // The memory's use in three groups stacked in one table, beside
        // how it holds up; the NVIDIA driver's group folds away. The
        // totals are in the card's header.
        const QString systemGroup = tr("System"), gpuGroup = tr("GPU"), driverGroup = tr("NVIDIA driver"),
                      health = tr("Pressure & health");
        const bool driverRows = memory && m_recorder->memory().hasDriverSysmem();
        if (memory) {
            const QString system = systemGroup;
            series = {
                {tr("RAM used"), m_recorder->memory().used(), tr("GiB"), 1, false, 1.0, system},
                {tr("Available"), m_recorder->memory().available(), tr("GiB"), 1, false, 1.0, system},
                {tr("Page cache"), m_recorder->memory().cache(), tr("GiB"), 1, false, 1.0, system},
                {tr("Dirty and writeback"), m_recorder->memory().dirty(), tr("MiB"), 0, false, 1.0, system},
                {tr("Free"), m_recorder->memory().free(), tr("GiB"), 1, false, 1.0, system},
                {tr("Swap used"), m_recorder->memory().swap(), tr("GiB"), 1, false, 1.0, system},
                {tr("Cache refaults"), m_recorder->memory().refaultStore(), tr("/s"), 0, false, 1.0, health},
                {tr("Memory pressure, some"), m_recorder->memory().pressureSome(), tr("%"), 1, false, 1.0, health},
                {tr("Memory pressure, full"), m_recorder->memory().pressureFull(), tr("%"), 1, false, 1.0, health},
                {tr("Major faults"), m_recorder->memory().majorFaults(), tr("/s"), 0, false, 1.0, health},
                {tr("Compaction stalls"), m_recorder->memory().compactStalls(), tr("/s"), 1, false, 1.0, health},
                {tr("THP fallbacks"), m_recorder->memory().thpFallbacks(), tr("/s"), 1, false, 1.0, health},
                {tr("Fragmentation"), m_recorder->memory().fragmentationStore(), tr("%"), 0, false, 1.0, health},
            };
        }
        // Before the health rows: after the system's, the GPU's, then the
        // driver's.
        auto beforeHealth = [&]() {
            return std::find_if(series.begin(), series.end(),
                                [&](const DetailView::Series &s) { return s.group == health; });
        };
        if (memory && m_vramStore) {
            // A GPU that shares the RAM (Intel) has its clients' memory.
            const QString gpu = gpuGroup;
            series.insert(beforeHealth(), {m_channel->has(GpuQuantity::VramTotal) ? tr("VRAM used") : tr("GPU memory"),
                                           m_vramStore, tr("GiB"), 2, false, 1.0, gpu});
        }
        if (driverRows) {
            // The NVIDIA driver's system memory (ogkm series): in use by
            // caching type, in its page pools, its reserve and its arena.
            const QString driver = driverGroup;
            const MemoryChannel &mem = m_recorder->memory();
            series.insert(beforeHealth(),
                          {{tr("Driver sysmem, cached"), mem.driverCached(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("Driver sysmem, write-combined"), mem.driverWc(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("Driver sysmem, uncached"), mem.driverUc(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("NVIDIA page pools, cached"), mem.poolCached(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("NVIDIA page pools, uncached"), mem.poolUncached(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("NVIDIA block reserve"), mem.blockReserve(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("NVIDIA small-page arena"), mem.arena(), tr("MiB"), 0, false, 1.0, driver},
                           {tr("NVIDIA small-page arena, used"), mem.arenaUsed(), tr("MiB"), 0, false, 1.0, driver}});
        }
        if (memory) {
            for (DetailView::Series &s : series) {
                if (s.group != health)
                    s.stack = QStringLiteral("usage");
            }
        }
        const bool audio = a.card == m_audioCard;
        if (audio) {
            const AudioChannel &pw = m_recorder->audio();
            series = {
                {tr("Reserve used"), pw.reserve(), tr("%"), 1, false, 1.0, QString(), trend::Direction::LowerBetter},
                {tr("Driver xruns"), pw.driverXruns(), tr("/s"), 2, true},
                {tr("Follower xruns"), pw.followerXruns(), tr("/s"), 2, true},
            };
        }
        if (title == tr("Temperature")) {
            const std::vector<DetailView::Series> cooling = coolingSeries();
            series.insert(series.end(), cooling.begin(), cooling.end());
        }
        // Which way is better, for the rows' trend colours; the
        // temperatures are lower-is-better by their unit.
        {
            using trend::Direction;
            const std::pair<QString, Direction> directions[] = {
                {tr("Available"), Direction::HigherBetter},
                {tr("Swap used"), Direction::LowerBetter},
                {tr("Cache refaults"), Direction::LowerBetter},
                {tr("Memory pressure, some"), Direction::LowerBetter},
                {tr("Memory pressure, full"), Direction::LowerBetter},
                {tr("Major faults"), Direction::LowerBetter},
                {tr("Compaction stalls"), Direction::LowerBetter},
                {tr("THP fallbacks"), Direction::LowerBetter},
                {tr("Fragmentation"), Direction::LowerBetter},
            };
            for (DetailView::Series &s : series) {
                if (s.counter)
                    s.direction = Direction::LowerBetter;     // driver events
                for (const auto &[name, direction] : directions) {
                    if (s.name == name)
                        s.direction = direction;
                }
            }
        }
        auto *detail = new DetailView(a.card, std::move(series), this);
        detail->card()->chart()->setShowAverage(m_showAverage);
        if (driverRows)
            detail->setGroupCollapsible(driverGroup);
        auto *scroll = new QScrollArea(this);
        scroll->setWidget(memory  ? buildMemoryPage(detail)
                          : video ? buildVideoPage(detail)
                          : audio ? buildAudioPage(detail)
                          : a.counter ? buildDriverEventsPage(detail)
                                      : detail);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        queuePage(title, scroll, a.card->category(), detail);
        m_details.push_back(detail);
    }

    buildCpuPage();
    buildVramMapPage();

    {
        std::vector<DetailView::Series> series = {
            {tr("FPS"), m_fpsView, tr("fps"), 0, false, 1.0, QString(), trend::Direction::HigherBetter},
            {tr("Frame time"), m_frameTimeView, tr("ms"), 1, false, 1.0, QString(), trend::Direction::LowerBetter},
            {tr("GPU time"), m_gpuView, tr("ms"), 2},
            {tr("Busiest thread"), m_busiestView, tr("%"), 1, false, 1.0, QString(), trend::Direction::LowerBetter},
            {tr("Application CPU"), m_processCpuView, tr("cores"), 2},
        };
        m_framesDetail = new DetailView(m_framesPageCard, std::move(series), this);
        m_framesDetail->card()->chart()->setShowAverage(m_showAverage);
        m_framesDetail->addReference(tr("FPS"), m_fpsCard, {0}, m_framesDetail->series()[0]);
        m_framesDetail->addReference(tr("Busiest thread"), m_cpuCard, {0}, m_framesDetail->series()[3]);
        addEnergyPerFrame(m_framesDetail);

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
        queuePage(tr("Frames"), scroll, Category::FrameTime, m_framesDetail);
        m_details.push_back(m_framesDetail);
        buildBottleneckPage();
        buildOptimizePage();
        updateClients();
    }
    placePages();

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
        {tr("Video"), tr("Utilization"), tr("Utilization"), {0}},
        {tr("Video"), tr("GPU clock"), tr("Clocks"), {0}},
        {tr("Memory"), tr("PCIe RX"), tr("PCIe"), {0}},
        {tr("Memory"), tr("Utilization"), tr("Utilization"), {0}},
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
        else if (label == tr("Video memory") && !hasGpu(GpuQuantity::VramTotal))
            label = tr("GPU memory");
        page->addReference(label, source->card(), r.only, source->series().front());
    }
    addCoolingReferences(find(tr("Temperature")));
    // The Power page: what a frame cost, after its other references.
    if (DetailView *power = find(tr("Power")))
        addEnergyPerFrame(power);

    // The Fans page: the temperatures the fans answer to, in groups with a
    // chip each: Chips (GPU, CPU package, PECI), Board (the Super I/O's
    // plausible inputs), Drives (where there are).
    if (auto *fans = find(tr("Fans"))) {
        m_tempsRefCard = new SensorCard(tr("Temperatures"), QString(), Category::GpuTemp, this);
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
            add(0, temp->series().front().store, Category::GpuTemp, tr("GPU"));
        if (m_recorder->cpu().sensors().hasTemperature())
            add(0, m_recorder->cpu().packageTemp(), Category::CpuTemp, tr("CPU package"));
        // By the sensor's index, as the fans: hiding one in the sensor
        // settings leaves the others' colours.
        for (size_t i = 0; i < m_recorder->fans().temps().sensors().size(); ++i) {
            const auto &sensor = m_recorder->fans().temps().sensors()[i];
            if (sensor.visible)
                add(int(sensor.group), m_recorder->fans().tempStore(i), sensorColor(i), QString::fromStdString(sensor.name));
        }
        const QString labels[] = {tr("Chips"), tr("Board"), tr("Drives")};
        for (int g = 0; g < 3; ++g) {
            // Its figure: the CPU package for Chips, else the group's first.
            if (!groups[g].empty())
                fans->addReference(labels[g], m_tempsRefCard, groups[g], values[g][g == 0 && values[g].size() > 1 ? 1 : 0]);
        }
    }

    // State strips: clock event reasons, a row per kind (only the thermal
    // ones for Temperature), the performance state, the PCIe link.
    auto reasons = [&](bool thermalOnly) {
        const std::pair<ReasonGroup, Category> groups[] = {
            {ReasonGroup::Power, Category::GpuPower},
            {ReasonGroup::Thermal, Category::GpuTemp},
            {ReasonGroup::Hardware, Category::HwSlowdown},
            {ReasonGroup::Routine, Category::Routine},
        };
        const QString names[] = {tr("Routine"), tr("Power"), tr("Thermal"), tr("Hardware")};
        std::vector<StateStrip::Row> rows;
        for (const auto &[group, color] : groups) {
            if (thermalOnly && group != ReasonGroup::Thermal)
                continue;
            // A row only with a reason the GPU reports.
            StateStrip::Row row{names[int(group)], nullptr, color, StateStrip::Row::Kind::Share};
            for (const auto &r : m_reasonLeds) {
                if (reasonGroup(r.bit) == group && (m_channel->reasonMask() & r.bit))
                    row.parts.push_back({r.name, r.store, r.color, reasonRank(r.bit)});
            }
            if (row.parts.empty())
                continue;
            row.store = row.parts.front().store;
            rows.push_back(std::move(row));
        }
        return rows;
    };
    const StateStrip::Row pstate{tr("P-state"), m_channel->pstateStore(), Category::GpuClock,
                                 StateStrip::Row::Kind::PState};
    const StateStrip::Row link{tr("PCIe link"), m_channel->linkStore(), Category::PcieRx,
                               StateStrip::Row::Kind::Link};
    if (m_channel->nvmlStatus() != GpuChannel::NvmlStatus::Ok && m_channel->reasonMask()) {
        // The driver's reasons (amdgpu), without NVML's P-state.
        for (const QString &page : {tr("Power"), tr("Clocks"), tr("Frames")}) {
            if (auto *d = find(page))
                addStrip(d, reasons(false));
        }
        if (auto *d = find(tr("Temperature")))
            addStrip(d, reasons(true));
    }
    if (m_channel->nvmlStatus() == GpuChannel::NvmlStatus::Ok) {
        if (auto *d = find(tr("Power")))
            addStrip(d, reasons(false));
        if (auto *d = find(tr("Clocks"))) {
            auto rows = reasons(false);
            rows.push_back(pstate);
            addStrip(d, rows);
        }
        if (auto *d = find(tr("Temperature")))
            addStrip(d, reasons(true));
        if (auto *d = find(tr("Utilization")))
            addStrip(d, {pstate});
        if (auto *d = find(tr("Frames"))) {
            auto rows = reasons(false);
            rows.push_back(pstate);
            for (StateStrip::Row &row : vramRows(false))
                rows.push_back(std::move(row));
            addStrip(d, rows);
        }
    }
    if (auto *d = find(tr("PCIe")))
        addStrip(d, {link});
    // An event strip under the video memory: a row per counter file of
    // the driver, VRAM pressure and Driver fixes, coloured by the most
    // severe counter that counted. None without the files.
    // On the VRAM map, besides: the video memory allocations the driver
    // refused (vidmem_alloc_fail, out of memory), and the GEM buffers of
    // nvidia-drm that went to system memory for it (gem_sysmem_fallback).
    // What the driver in user space does after a refusal, e.g. take system
    // memory instead, the kernel does not see.
    if (auto *d = find(tr("VRAM map"))) {
        auto rows = vramRows(true);
        const DriverCounters::Entry *refused = nullptr, *gem = nullptr;
        for (const auto &counter : m_recorder->counters().counters()) {
            if (counter->name != "vram_pressure")
                continue;
            refused = counter->entry("vidmem_alloc_fail");
            gem = counter->entry("gem_sysmem_fallback");
        }
        if (refused)
            rows.insert(rows.begin() + std::min<std::ptrdiff_t>(1, std::ptrdiff_t(rows.size())),
                        StateStrip::Row{tr("Refused VRAM allocations"), &refused->store, Category::EventFailure,
                                        StateStrip::Row::Kind::Events});
        if (gem)
            rows.push_back({tr("GEM buffers in system memory"), &gem->store, Category::EventFallback,
                            StateStrip::Row::Kind::Events});
        addStrip(d, rows);
    }
    if (auto *d = find(tr("Memory"))) {
        auto rows = eventRows(m_recorder->counters());
        for (StateStrip::Row &row : vramRows(true))
            rows.push_back(std::move(row));
        addStrip(d, rows);
    }
    // The rows every page has (the xruns of PipeWire's graph), alone
    // on a page without a strip of its own.
    for (DetailView *d : m_details) {
        if (!d->stateStrip())
            addStrip(d, {});
    }

    // Clicking an LED opens the page of its cause: power reasons Power,
    // thermal ones Temperature, the other reasons Clocks, the counters
    // Driver events.
    auto pageOf = [this](const QString &title) { return pageNamed(title); };
    m_leds->onClick = [this, pageOf](int item) {
        QString title;
        for (const auto &r : m_reasonLeds) {
            if (r.led == item)
                title = r.color == Category::GpuPower ? tr("Power")
                        : r.color == Category::GpuTemp ? tr("Temperature")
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
    // The pages transparent, so the window's background with its cast shows
    // between their cards (setWidget() made the contents fill it).
    for (int i = 0; i < m_pages->count(); ++i) {
        if (auto *scroll = qobject_cast<QScrollArea *>(m_pages->widget(i))) {
            scroll->viewport()->setAutoFillBackground(false);
            if (scroll->widget())
                scroll->widget()->setAutoFillBackground(false);
        }
    }
    relayoutGrid();
    // Once the dynamic lines (the system's fans) had time to show.
    QTimer::singleShot(5000, this, [this]() { checkHeadValues(); });

    for (int page = 1; page < m_pages->count(); ++page) {
        if (pageName(page).compare(m_options.page, Qt::CaseInsensitive) == 0)
            showPage(page);
    }
}

bool GpuView::eventFilter(QObject *watched, QEvent *event)
{
    // Three columns of cards on a wide overview, so a Full HD screen shows
    // all of them, the Frames card included, without scrolling.
    // Decided once the layout has settled: the viewport may not have its
    // new size yet when the scroll area gets the event, e.g. while the
    // sidebar beside it collapses or expands.
    if (watched == m_overviewScroll && event->type() == QEvent::Resize && m_detailsBuilt)
        QTimer::singleShot(0, this, [this]() {
            if (gridColumns() != m_gridColumns)
                relayoutGrid();
        });
    if (watched == m_status && event->type() == QEvent::Resize)
        updateStatusLayout();
    return QWidget::eventFilter(watched, event);
}

void GpuView::updateStatusLayout()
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

void GpuView::updateSelfText()
{
    if (std::isnan(m_selfShare))
        return;
    m_self->setText(m_compactStatus ? tr("%1 %").arg(m_selfShare, 0, 'f', 1)
                                    : tr("self CPU %1 %").arg(m_selfShare, 0, 'f', 1));
}

void GpuView::updateMinimumWidth()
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

void GpuView::nvmlOpened(GpuChannel &channel, const QString &name)
{
    if (&channel != m_channel)
        return;
    if (m_gpuName.isEmpty() && !name.isEmpty()) {
        m_gpuName = QString::fromStdString(shortModelName(name.toStdString()));
        updateDeviceLabel();
    }
    const bool ok = channel.nvmlStatus() == GpuChannel::NvmlStatus::Ok;
    for (const auto &r : m_reasonLeds)
        m_leds->setLedVisible(r.led, (channel.reasonMask() & r.bit) != 0);
    if (ok)
        addNvmlCards();
    buildDetails();
    updateMinimumWidth();
    updateStatus();
}

void GpuView::buildLeds()
{
    using namespace NvmlReason;
    // From the comments of nvml.h where NVIDIA documents a reason; board
    // limit and reliability it names only, so those say what is known.
    const std::tuple<uint64_t, QString, QString, Category, QString> reasons[] = {
        {GpuIdle, tr("GPU idle"), tr("IDLE"), Category::Routine,
         tr("Nothing runs on the GPU, so the clocks drop to the idle state. Normal "
            "on the desktop and between bursts of work.")},
        {ApplicationsClocks, tr("App clocks"), tr("APP"), Category::Routine,
         tr("The clocks are held at the application clocks set with nvidia-smi "
            "(--applications-clocks). Not used by current drivers on GeForce cards.")},
        {SwPowerCap, tr("SW power cap"), tr("PWR"), Category::GpuPower,
         tr("The driver's power algorithm keeps the clocks below what is asked for, "
            "to stay within the power limit. Normal under heavy load; a lower power "
            "limit makes it show earlier.")},
        {HwSlowdown, tr("HW slowdown"), tr("HWS"), Category::HwSlowdown,
         tr("The hardware cut the clocks by half or more: temperature too high, an "
            "external power brake signal (e.g. from the power supply) or the fast "
            "trigger against overcurrent. NVIDIA notes it may also show briefly "
            "during P-state or clock changes.")},
        {SyncBoost, tr("Sync boost"), tr("SYNC"), Category::Routine,
         tr("The clocks follow a sync boost group of several GPUs, set with "
            "nvidia-smi. Not seen on a single desktop GPU.")},
        {SwThermal, tr("SW thermal"), tr("STH"), Category::GpuTemp,
         tr("The driver lowers the clocks to keep the GPU and memory below their "
            "maximum operating temperature. Points to cooling: fan curve, airflow, "
            "dust.")},
        {HwThermal, tr("HW thermal"), tr("HTH"), Category::GpuTemp,
         tr("The hardware cut the clocks by half or more because the temperature "
            "was too high. Should not happen with working cooling.")},
        {HwPowerBrake, tr("HW power brake"), tr("BRK"), Category::GpuPower,
         tr("The hardware cut the clocks by half or more because an external power "
            "brake was asserted, e.g. by the power supply or the system. Points to "
            "the power delivery.")},
        {DisplayClocks, tr("Display clocks"), tr("DISP"), Category::Routine,
         tr("The clocks are limited by the current display clock setting.")},
        {BoardLimit, tr("Board limit"), tr("BRD"), Category::GpuPower,
         tr("A limit of the board rather than the GPU, e.g. of the voltage "
            "regulators or the input power. Rare; NVIDIA does not document the "
            "exact source.")},
        {Reliability, tr("Reliability"), tr("REL"), Category::Routine,
         tr("The reliability voltage limit: the GPU runs at the highest voltage "
            "NVIDIA allows for longevity, so the clocks stop at the top of the "
            "voltage/frequency curve. Normal under full, unlimited load; NVIDIA "
            "names it without further documentation.")},
    };
    for (const auto &[bit, name, shortName, category, description] : reasons) {
        ReasonLed r{bit, name, description, &m_channel->reasonActivity(bit), -1, m_channel->reasonStore(bit),
                    category};
        r.led = m_leds->addLed(name, shortName, category);
        // Until NVML is open, the driver's (amdgpu) where it has them.
        m_leds->setLedVisible(r.led, (m_channel->reasonMask() & bit) != 0);
        m_reasonLeds.push_back(std::move(r));
    }
    for (auto &src : m_counters) {
        const bool fix = src.name == QLatin1String("fix_hits");
        src.led = m_leds->addLed(src.name, fix ? tr("FIX") : tr("VRAM"),
                                 fix ? Category::FixHits : Category::VramPressure, 1);
    }
    if (m_recorder->cpu().sensors().hasThrottle())
        m_cpuThermLed = m_leds->addLed(tr("CPU thermal"), tr("CPU THERM"), Category::CpuTemp, 2);
    if (m_recorder->cpu().sensors().hasPower() && !std::isnan(m_recorder->cpu().sensors().longTermLimit()))
        m_cpuPowerLed = m_leds->addLed(tr("CPU power limit"), tr("CPU PWR"), Category::CpuPower, 2);
    if (!m_recorder->fans().fans().fans().empty())
        m_fanStopLed = m_leds->addLed(tr("Fan stopped"), tr("FAN"), Category::Critical, 2);
    m_leds->setToolTipProvider([this](int item) { return ledToolTip(item); });
}

void GpuView::addNvmlCards()
{
    // New cards follow the average setting.
    auto addCard = [this](const QString &title, const QString &source, Category color) {
        SensorCard *card = GpuView::addCard(title, source, color);
        card->chart()->setShowAverage(m_showAverage);
        return card;
    };
    const QString nvml = QStringLiteral("NVML");

    m_pcieCard = addCard(tr("PCIe"), nvml, Category::PcieRx);
    SeriesStore *rx = m_channel->rxStore(), *tx = m_channel->txStore();
    m_pcieCard->chart()->addSeries({rx, Category::PcieRx, ChartSeries::Kind::Gauge, false});
    m_pcieCard->chart()->addSeries({tx, Category::PcieTx, ChartSeries::Kind::Gauge, false});
    m_pcieCard->chart()->setRange(0, 0, tr("MB/s"));
    setAverageSource(m_pcieCard, {rx}, tr("MB/s"), 1, false);
    m_averages.back().second = tx;
    m_pcieCard->reserveValueWidth(QStringLiteral("25000.0"));
    m_pcieCard->setSeriesKeys(tr("RX"), tr("Received by the GPU"), tr("TX"),
                              Category::PcieTx, tr("Sent by the GPU"));
    addNvmlVideoCard();
}

void GpuView::addNvmlVideoCard()
{
    // Decoding first, as players and browsers do it more often than
    // anything encodes; NVIDIA has an engine for each. The card shows as
    // the one from fdinfo does, while one of them works.
    SeriesStore *decoder = m_channel->engineStore(NvmlEngine::Decoder);
    SeriesStore *encoder = m_channel->engineStore(NvmlEngine::Encoder);
    if (!decoder && !encoder)
        return;
    auto *card = m_videoCard = addCard(tr("Video"), QStringLiteral("NVML"), Category::VideoDecode);
    card->chart()->setShowAverage(m_showAverage);
    const QString decodeTip = tr("Video decoder (NVDEC) busy: decoding video in hardware, for all processes");
    const QString encodeTip = tr("Video encoder (NVENC) busy: encoding video in hardware, for all processes");
    SeriesStore *first = decoder ? decoder : encoder;
    card->chart()->addSeries({first, Category::VideoDecode, ChartSeries::Kind::Gauge, false});
    setAverageSource(card, {first}, tr("%"), 0, false);
    if (decoder && encoder) {
        card->chart()->addSeries({encoder, Category::VideoEncode, ChartSeries::Kind::Gauge, false});
        m_averages.back().second = encoder;
        card->setSeriesKeys(tr("Decode"), decodeTip, tr("Encode"), Category::VideoEncode, encodeTip);
    } else {
        card->setToolTip(decoder ? decodeTip : encodeTip);
    }
    card->chart()->setRange(0, 100, tr("%"));
    card->setVisible(false);
}

void GpuView::showWhileActive(SensorCard *card, int64_t &seenNs, bool active, int64_t now)
{
    if (!card)
        return;
    if (active)
        seenNs = now;
    const bool show = seenNs != 0 && now - seenNs < 30 * int64_t(1000000000);
    if (show != !card->isHidden()) {
        card->setVisible(show);
        if (m_detailsBuilt)
            relayoutGrid();
    }
}

void GpuView::showGpuFans(const std::vector<double> &percent, int64_t now)
{
    if (!m_fanCard || percent.empty() || int(percent.size()) != m_channel->gpuFans())
        return;
    m_fanCard->setValue(number(smooth("fan1", percent.front(), now), 1), tr("%"));
    if (percent.size() > 1)
        m_fanCard->setSecondValue(number(smooth("fan2", percent[1], now), 1), tr("%"));
}

void GpuView::addFansCard()
{
    const bool system = std::any_of(m_recorder->fans().fans().fans().begin(), m_recorder->fans().fans().fans().end(),
                                    [](const SystemFans::Fan &f) { return !f.hidden; });
    const int gpuFans = m_channel->gpuFans();
    if (gpuFans == 0 && !system)
        return;
    QStringList chips;
    for (const auto &f : m_recorder->fans().fans().fans()) {
        if (!f.hidden && !chips.contains(QString::fromStdString(f.chip)))
            chips << QString::fromStdString(f.chip);
    }
    // NVML's fans for NVIDIA, the hwmon device's pwm duty for amdgpu.
    const QString gpuSource = m_channel->nvmlStatus() == GpuChannel::NvmlStatus::Ok
                                  ? QStringLiteral("NVML")
                                  : QString::fromStdString(m_gpuDevice.driver);
    const QString source = gpuFans && system ? tr("GPU: %1 · System: %2").arg(gpuSource, chips.join(QStringLiteral(", ")))
                           : gpuFans         ? gpuSource
                                             : chips.join(QStringLiteral(", "));
    // The card's colour is that of the first fan, whose value it shows.
    const Category colors[] = {Category::GpuFan, Category::GpuFan2};
    m_fanCard = addCard(tr("Fans"), source, gpuFans ? colors[0] : systemFanColor(0));
    m_fanCard->chart()->setShowAverage(m_showAverage);
    for (int i = 0; i < gpuFans; ++i)
        m_fanCard->chart()->addSeries({m_channel->fanStore(i), colors[i % 2], ChartSeries::Kind::Gauge, false});
    if (gpuFans > 0) {
        m_fanCard->chart()->setRange(0, 100, tr("%"));
        setAverageSource(m_fanCard, {m_channel->fanStore(0)}, tr("%"), 0, false);
        if (gpuFans > 1) {
            m_averages.back().second = m_channel->fanStore(1);
            m_fanCard->setSeriesKeys(tr("GPU fan 1"), QString(), tr("GPU fan 2"), colors[1], QString());
        }
        // The system's fans in rpm on the right.
        m_fanCard->chart()->setRightRange(0, 0, tr("rpm"), true);
    } else {
        m_fanCard->chart()->setRange(0, 0, tr("rpm"), true);
        setAverageSource(m_fanCard, {m_recorder->fans().fanStore(0)}, tr("rpm"), 0, false);
    }
    for (size_t i = 0; i < m_recorder->fans().fans().fans().size(); ++i) {
        if (m_recorder->fans().fans().fans()[i].visible())
            showSystemFan(i);
    }
}

void GpuView::showSystemFan(size_t fan)
{
    if (!m_fanCard || m_systemFanShown[fan])
        return;
    m_systemFanShown[fan] = true;
    // By the fan's index, not the order they show in: a fan keeps its
    // colour when another one starts or stops showing.
    const Category color = systemFanColor(fan);
    m_systemFanColors[fan] = color;
    m_fanCard->chart()->addSeries({m_recorder->fans().fanStore(fan), color, ChartSeries::Kind::Gauge, m_channel->gpuFans() > 0});
}

void GpuView::sampleSystemFans(int64_t now)
{
    // Once a second: the Super I/O drivers refresh about that often.
    if (m_recorder->fans().readNs() != now)
        return;
    QStringList lines;
    for (size_t i = 0; i < m_recorder->fans().fans().fans().size(); ++i) {
        const SystemFans::Fan &f = m_recorder->fans().fans().fans()[i];
        if (!f.visible())
            continue;
        showSystemFan(i);
        lines << tr("%1: %2 rpm").arg(QString::fromStdString(f.name), number(m_recorder->fans().rpm()[i]));
    }
    updateSensorSettingValues();
    // A fan that started turning: on the Settings page, its Auto now
    // picks Always.
    if (lines.size() != m_systemFansVisible) {
        m_systemFansVisible = lines.size();
        syncSettingsPage();
    }
    if (!m_fanCard)
        return;
    m_fanCard->setToolTip(lines.join(QLatin1Char('\n')));
    // A figure for every fan's line: after the GPU's fans the third large
    // value, then small ones; smoothed as the other values.
    std::vector<SensorCard::Extra> extras;
    bool first = true;
    for (size_t i = 0; i < m_recorder->fans().fans().fans().size(); ++i) {
        const SystemFans::Fan &f = m_recorder->fans().fans().fans()[i];
        if (!f.visible())
            continue;
        const QString name = QString::fromStdString(f.name);
        const QString key = QStringLiteral("sysfan-") + QString::fromStdString(f.chip + f.channel);
        const QString value = number(smooth(key.toLatin1().constData(), m_recorder->fans().rpm()[i], now), 1);
        if (first && m_channel->gpuFans() == 0) {
            m_fanCard->setValue(value, tr("rpm"));
        } else if (first && m_channel->gpuFans() >= 2) {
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

QString GpuView::sensorsConfigFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
           + QStringLiteral("/ogkm/gpuwatch-sensors.conf");
}

void GpuView::watchConfig()
{
    m_configWatcher = new QFileSystemWatcher(this);
    m_configTimer = new QTimer(this);
    m_configTimer->setSingleShot(true);
    m_configTimer->setInterval(300);
    connect(m_configTimer, &QTimer::timeout, this, &GpuView::reloadConfig);
    auto changed = [this]() { m_configTimer->start(); };
    connect(m_configWatcher, &QFileSystemWatcher::fileChanged, this, changed);
    connect(m_configWatcher, &QFileSystemWatcher::directoryChanged, this, changed);
    const QString settings = QSettings().fileName();
    for (const QString &dir : {QFileInfo(settings).absolutePath(), QFileInfo(sensorsConfigFile()).absolutePath()}) {
        if (QFileInfo::exists(dir) && !m_configWatcher->directories().contains(dir))
            m_configWatcher->addPath(dir);
    }
    for (const QString &file : {settings, sensorsConfigFile(), layerConfigPath()}) {
        if (QFileInfo::exists(file))
            m_configWatcher->addPath(file);
    }
}

void GpuView::reloadConfig()
{
    // A file replaced by renaming drops out of the watcher: again.
    for (const QString &file : {QSettings().fileName(), sensorsConfigFile(), layerConfigPath()}) {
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
    if (const bool average = settings.value(QStringLiteral("average"), true).toBool(); average != m_showAverage)
        setShowAverage(average);
    if (const bool ornament = settings.value(QStringLiteral("ornament"), true).toBool(); ornament != m_ornament)
        setOrnament(ornament);
    if (const QString sidebar = settings.value(QStringLiteral("sidebar"), QStringLiteral("auto")).toString();
        sidebar != m_sidebarMode) {
        m_sidebarMode = sidebar;
        applySidebarMode();
    }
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
    QFile file(sensorsConfigFile());
    const QByteArray text = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    if (text != m_sensorsConfig) {
        m_sensorsConfig = text;
        m_recorder->applyConfig(text.toStdString());
        updateCoolingShown();
        m_systemFanThird = false;
        for (size_t i = 0; i < m_recorder->fans().fans().fans().size(); ++i) {
            if (m_recorder->fans().fans().fans()[i].visible())
                showSystemFan(i);
        }
        rebuildSensorSettings();
    }
    syncSettingsPage();
}

void GpuView::checkHeadValues() const
{
    for (const SensorCard *card : m_cards) {
        const int lines = int(card->chart()->series().size());
        if (card->isVisibleTo(card->parentWidget()) && lines > card->valueCount())
            qWarning("gpuwatch: card %s has %d lines but %d figures", qPrintable(card->title()), lines,
                     card->valueCount());
    }
}

void GpuView::buildCpuPage()
{
    if (!m_recorder->cpu().sensors().hasTemperature() && !m_recorder->cpu().sensors().hasThrottle())
        return;
    // Hidden source cards: the page's chart and its references.
    const QString temps = QString::fromStdString(m_recorder->cpu().sensors().temperatureSource());
    m_cpuPageCard = new SensorCard(tr("CPU"), tr("%1 · cpufreq").arg(temps), Category::CpuTemp, this);
    m_cpuPageCard->hide();
    m_cpuPageCard->chart()->setShowAverage(m_showAverage);
    // One quantity per chart: the temperatures here, the clocks, the
    // power and the fans as references.
    m_cpuPageCard->chart()->addSeries({m_recorder->cpu().packageTemp(), Category::CpuTemp, ChartSeries::Kind::Gauge, false});
    m_cpuPageCard->chart()->addSeries({m_recorder->cpu().maxCoreTemp(), Category::CpuCoreTemp, ChartSeries::Kind::Gauge, false});
    m_cpuPageCard->chart()->setRange(20, 100, tr("°C"));
    m_cpuPageCard->reserveValueWidth(QStringLiteral("100.0"));
    m_cpuPageCard->setSeriesKeys(tr("Package"), tr("CPU package temperature (%1)").arg(temps), tr("Hottest core"),
                                 Category::CpuCoreTemp, tr("The hottest core, on AMD the hottest CCD (%1)").arg(temps));
    m_cpuPowerCard = new SensorCard(tr("CPU power"), tr("RAPL"), Category::CpuPower, this);
    m_cpuPowerCard->hide();
    m_cpuPowerCard->chart()->addSeries({m_recorder->cpu().power(), Category::CpuPower, ChartSeries::Kind::Gauge, false});
    m_cpuPowerCard->chart()->setRange(0, 0, tr("W"), true);
    // The clock of the busiest thread's CPU in the band of the busy CPUs,
    // as on the overview; the mean by load as a chart of its own.
    m_cpuCoreCard = new SensorCard(tr("Clock"), tr("cpufreq"), Category::CpuClock, this);
    m_cpuCoreCard->hide();
    m_cpuCoreCard->chart()->addSeries({m_recorder->cpu().clockGhz(), Category::CpuClock, ChartSeries::Kind::Gauge, false});
    m_cpuCoreCard->chart()->setRange(0, 0, tr("GHz"), true);
    m_cpuMeanCard = new SensorCard(tr("Mean clock"), tr("cpufreq"), Category::CpuClockMean, this);
    m_cpuMeanCard->hide();
    m_cpuMeanCard->chart()->addSeries({m_recorder->cpu().clockMean(), Category::CpuClockMean, ChartSeries::Kind::Gauge, false});
    m_cpuMeanCard->chart()->setRange(0, 0, tr("MHz"), true);

    std::vector<DetailView::Series> series = {
        {tr("Package"), m_recorder->cpu().packageTemp(), tr("°C"), 1},
        {tr("Hottest core"), m_recorder->cpu().maxCoreTemp(), tr("°C"), 1},
        {tr("Busiest thread's CPU"), m_recorder->cpu().clockFocus(), tr("MHz"), 0},
        {tr("Mean clock by load"), m_recorder->cpu().clockMean(), tr("MHz"), 0},
        {tr("Highest clock"), m_recorder->cpu().clockMax(), tr("MHz"), 0},
        {tr("Package power"), m_recorder->cpu().power(), tr("W"), 1},
        {tr("Package throttled"), m_recorder->cpu().packageThrottle(), tr("%"), 1, false, 100.0, QString(),
         trend::Direction::LowerBetter},
        {tr("Core throttled"), m_recorder->cpu().coreThrottle(), tr("%"), 1, false, 100.0, QString(),
         trend::Direction::LowerBetter},
    };
    m_cpuDetail = new DetailView(m_cpuPageCard, std::move(series), this);
    m_cpuDetail->card()->chart()->setShowAverage(m_showAverage);
    m_cpuDetail->addReference(tr("Clock"), m_cpuCoreCard, {},
                              {tr("Clock"), m_recorder->cpu().clockGhz(), tr("GHz"), 2});
    m_cpuDetail->addReference(tr("Mean clock"), m_cpuMeanCard, {}, m_cpuDetail->series()[3]);
    if (m_recorder->cpu().sensors().hasPowerZone())
        m_cpuDetail->addReference(tr("Power"), m_cpuPowerCard, {0}, m_cpuDetail->series()[5]);
    if (m_fanCard && !m_fanCard->chart()->series().empty()) {
        // The first line: the GPU's first fan in %, else a system fan in rpm.
        const QString unit = m_channel->gpuFans() > 0 ? tr("%") : tr("rpm");
        m_cpuDetail->addReference(tr("Fans"), m_fanCard, {},
                                  {tr("Fans"), m_fanCard->chart()->series().front().store, unit, 0});
    }
    // Throttling as a strip: the share of each bucket the package and the
    // most throttled core were held back.
    if (m_recorder->cpu().sensors().hasThrottle())
        addStrip(m_cpuDetail, {{tr("Package throttled"), m_recorder->cpu().packageThrottle(), Category::CpuTemp,
                                StateStrip::Row::Kind::Share},
                               {tr("Core throttled"), m_recorder->cpu().coreThrottle(), Category::CpuCoreTemp,
                                StateStrip::Row::Kind::Share}});
    auto *scroll = new QScrollArea(this);
    scroll->setWidget(m_cpuDetail);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    queuePage(tr("CPU"), scroll, Category::CpuTemp, m_cpuDetail);
    m_details.push_back(m_cpuDetail);
}

namespace {

// Page cache refaults per second at which the cache counts as too small:
// pages evicted from it come back soon after, about 4 MiB/s with 4 KiB
// pages.
constexpr double kRefaultsPerSecond = 1000;

} // namespace

QString GpuView::uncountedClients() const
{
    QStringList names;
    if (const DrmClients::Totals *clients = m_channel->clients()) {
        for (const std::string &name : clients->unreadable) {
            if (DrmClients::isCompositor(name))
                names << QString::fromStdString(name);
        }
    }
    return names.join(QStringLiteral(", "));
}

void GpuView::updateNvmlVideoClients()
{
    // NVML's processes on a video engine, smoothed and in calm order;
    // JPEG and OFA only where one of them uses it, as most GPUs lack or
    // seldom use these.
    const auto &rows = m_channel->videoRanking().rows();
    bool jpeg = false, ofa = false;
    std::vector<QStringList> table;
    for (const VideoRanking::Row &r : rows) {
        jpeg |= r.jpeg >= 0.05;
        ofa |= r.ofa >= 0.05;
        table.push_back({r.name.empty() ? tr("?") : QString::fromStdString(r.name), QString::number(r.pid),
                         number(r.decoder, 1), number(r.encoder, 1), number(r.jpeg, 1), number(r.ofa, 1),
                         number(r.sm, 1)});
    }
    m_videoClients->setColumnVisible(4, jpeg);
    m_videoClients->setColumnVisible(5, ofa);
    m_videoClients->setRows(table);
    if (!m_videoUncounted->text().isEmpty())
        m_videoUncounted->clear();
}

void GpuView::buildVramMapPage()
{
    const VidmemChannel *vidmem = m_channel->vidmem();
    if (!vidmem)
        return;
    const ContigFail &contig = m_recorder->contigFail();
    const double totalMiB = double(vidmem->layout().frameSize) * double(vidmem->stats().totalFrames) / (1024.0 * 1024.0);

    // The free memory and its largest run over time, on one axis; hidden,
    // the page's detail view mirrors it.
    m_vramMapCard = new SensorCard(tr("VRAM map"), tr("vidmem_stats · vidmem_bitmap"), Category::Vram, this);
    m_vramMapCard->hide();
    m_vramMapCard->chart()->setShowAverage(m_showAverage);
    m_vramMapCard->chart()->addSeries({&vidmem->freeStore(), Category::Vram, ChartSeries::Kind::Gauge, false});
    m_vramMapCard->chart()->addSeries({&vidmem->largestStore(), Category::MemFree, ChartSeries::Kind::Gauge, false});
    m_vramMapCard->chart()->setRange(0, totalMiB > 0 ? totalMiB : 0, tr("MiB"), true);
    m_vramMapCard->reserveValueWidth(QStringLiteral("99999"));
    m_vramMapCard->setSeriesKeys(tr("Free"), tr("Free video memory, from vidmem_stats"), tr("Largest free run"),
                                 Category::MemFree,
                                 tr("The largest run of free 64 KiB frames in the map: the largest contiguous "
                                    "allocation that can still succeed"));

    std::vector<DetailView::Series> series = {
        {tr("Free VRAM"), &vidmem->freeStore(), tr("MiB"), 0, false, 1.0, QString(), trend::Direction::HigherBetter},
        {tr("Largest free run"), &vidmem->largestStore(), tr("MiB"), 0, false, 1.0, QString(),
         trend::Direction::HigherBetter},
        {tr("Fragmentation"), &vidmem->fragmentationStore(), tr("%"), 0, false, 100.0, QString(),
         trend::Direction::LowerBetter},
    };
    if (contig.available())
        series.push_back({tr("Fragmentation failures"), &contig.fragStore(), tr("/s"), 2, true, 1.0, QString(),
                          trend::Direction::LowerBetter});
    auto *detail = new DetailView(m_vramMapCard, std::move(series), this);
    detail->card()->chart()->setShowAverage(m_showAverage);
    // The map takes the height; the chart under it is a small one, as tall
    // as a chart wants by itself.
    detail->card()->chart()->setFixedHeight(detail->card()->chart()->sizeHint().height());

    m_vramMapPage = new QWidget(this);
    auto *layout = new QVBoxLayout(m_vramMapPage);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *tiles = new QWidget;
    auto *flow = new FlowLayout(tiles, 8);
    flow->setContentsMargins(0, 0, 0, 0);
    const std::pair<QString, QString> figures[] = {
        {tr("Free VRAM"), tr("Free video memory from the driver's own sums (vidmem_stats); below, the total.")},
        {tr("Largest free run"),
         tr("The largest run of free 64 KiB frames in the map: no contiguous allocation larger than this can "
            "succeed now. Below, its share of the free memory.")},
        {tr("Free 2 MiB blocks"),
         tr("Blocks of 32 frames that are wholly free and start at a multiple of 2 MiB in physical memory, "
            "counted in the map: room for a 2 MiB page, which PMA aligns so. Below, the driver's own count "
            "(free_2m_pages of vidmem_stats), which counts the blocks from each region's start and differs "
            "when a region does not start at a multiple of 2 MiB.")},
        {tr("Free runs"), tr("The number of runs of free frames the free memory is split into; below, how many "
                             "of them are too small for a 2 MiB page.")},
        {tr("Last refused"),
         tr("The last contiguous allocation the driver refused (last_bytes of /proc/driver/nvidia/pma_contig_fail); "
            "below, the largest free run at that time. Yellow while fragmentation refuses allocations although "
            "enough memory is free in total (frag_fail).")},
    };
    for (const auto &[label, tip] : figures) {
        if (label == tr("Last refused") && !contig.available())
            continue;
        m_vramMapTiles.push_back(new KpiTile(label, tip, tiles));
        m_vramMapTiles.back()->setWarnColor(Category::Warn);
        flow->addWidget(m_vramMapTiles.back());
    }
    // Beside the figures, as wide as is left: the free runs by size and,
    // with pma_latency, how long allocations waited.
    m_runHistogram = new RunHistogram(*vidmem, contig);
    m_runHistogram->setFixedHeight(m_vramMapTiles.front()->sizeHint().height());
    auto *wide = new QWidget;
    auto *wideBox = new QHBoxLayout(wide);
    wideBox->setContentsMargins(0, 0, 0, 0);
    wideBox->setSpacing(8);
    wideBox->addWidget(m_runHistogram, 1);
    if (m_recorder->pmaLatency().available()) {
        m_latencyHistogram = new LatencyHistogram(m_recorder->pmaLatency());
        m_latencyHistogram->setFixedHeight(m_vramMapTiles.front()->sizeHint().height());
        wideBox->addWidget(m_latencyHistogram, 1);
    }
    auto *row = new TilesRow(tiles, wide, m_vramMapPage);
    auto *rowBox = new QVBoxLayout;
    rowBox->setContentsMargins(20, 12, 20, 0);
    rowBox->addWidget(row);
    layout->addLayout(rowBox);

    // The map in a card of its own, under the figures.
    auto *mapCard = new SensorCard(tr("Frames by state"), tr("vidmem_bitmap · 1 cell = 2 MiB (32 frames of 64 KiB)"),
                                   Category::Vram, m_vramMapPage);
    mapCard->chart()->hide();
    mapCard->setValue(QString(), QString());
    m_vramMap = new VidmemMapWidget(*vidmem, mapCard);
    static_cast<QVBoxLayout *>(mapCard->layout())->addWidget(m_vramMap, 1);     // the spare height to the map
    // The map's modes as exclusive buttons at the right of the header,
    // like the reference charts' chips; the choice is kept.
    QHBoxLayout *mapModesBox = modeBox(mapCard);
    addModeButtons(mapModesBox, this, QStringLiteral("vramMap/colouring"),
                   {{tr("State"), tr("Colour used cells by the state of their frames")},
                    {tr("Heatmap"), tr("Colour used cells by how badly their island of used frames splits the free "
                                       "memory around it, from grey to orange")}},
                   0, [this](int id) {
                       m_vramMap->setMode(id ? VidmemMapWidget::Mode::Heat : VidmemMapWidget::Mode::State);
                   });
    addModeButtons(mapModesBox, this, QStringLiteral("vramMap/order"),
                   {{tr("Linear"), tr("Lay the cells out row by row in address order")},
                    {tr("Hilbert"), tr("Lay the cells out along Hilbert curves through bands of rows, so that memory "
                                       "near each other stays near each other; the bands follow each other in "
                                       "address order")}},
                   0, [this](int id) {
                 m_vramMap->setArrangement(id ? VidmemMapWidget::Arrangement::Hilbert
                                              : VidmemMapWidget::Arrangement::Linear);
             });
    mapCard->addHeaderWidget(mapModesBox->parentWidget());
    auto *mapBox = new QVBoxLayout;
    mapBox->setContentsMargins(20, 12, 20, 0);
    mapBox->addWidget(mapCard);
    layout->addLayout(mapBox, 1);
    layout->addWidget(detail);

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(m_vramMapPage);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    queuePage(tr("VRAM map"), scroll, Category::Vram, detail);
    m_details.push_back(detail);
}

void GpuView::sampleVramMap(int64_t now)
{
    const VidmemChannel *vidmem = m_channel->vidmem();
    if (!vidmem || !m_vramMapCard)
        return;
    const vidmem::Summary &s = vidmem->summary();
    const vidmem::Stats &stats = vidmem->stats();
    const double frame = double(vidmem->layout().frameSize);
    const double MiB = 1024.0 * 1024.0;
    const double freeMiB = double(stats.freeFrames) * frame / MiB;
    const double largestMiB = double(s.largestRun) * frame / MiB;
    m_vramMapCard->setValue(vidmem->ok() ? number(freeMiB) : QStringLiteral("–"), tr("MiB"));
    m_vramMapCard->setSecondValue(vidmem->ok() ? number(largestMiB, largestMiB < 10 ? 1 : 0) : QStringLiteral("–"),
                                  tr("MiB"));
    // The map, the histogram and the figures only while the page is in sight.
    if (!m_vramMapPage || !m_vramMapPage->isVisible())
        return;
    int64_t refused = -1;
    for (const auto &counter : m_recorder->counters().counters()) {
        if (const DriverCounters::Entry *e = counter->name == "vram_pressure" ? counter->entry("vidmem_alloc_fail") : nullptr)
            refused = int64_t(e->count);
    }
    m_vramMap->refresh(refused);
    m_runHistogram->refresh();
    if (m_latencyHistogram)
        m_latencyHistogram->refresh();
    if (m_vramMapTiles.size() < 4)
        return;
    if (!vidmem->ok() && !vidmem->snapshotNs()) {
        for (KpiTile *tile : m_vramMapTiles)
            tile->setValue(QStringLiteral("–"), QString(), QString::fromStdString(vidmem->error()));
        return;
    }
    const QString stale = vidmem->ok() ? QString() : tr("stale: %1").arg(QString::fromStdString(vidmem->error()));
    m_vramMapTiles[0]->setValue(number(freeMiB), tr("MiB"),
                                stale.isEmpty() ? tr("of %1 GiB").arg(number(double(stats.totalFrames) * frame / MiB / 1024, 1))
                                                : stale);
    m_vramMapTiles[1]->setValue(number(largestMiB, largestMiB < 10 ? 1 : 0), tr("MiB"),
                                tr("%1 % of the free").arg(number(s.freeFrames ? 100.0 * double(s.largestRun) / double(s.freeFrames) : 0)));
    m_vramMapTiles[2]->setValue(QString::number(s.free2mAligned), QString(),
                                tr("of %1, driver %2").arg(s.blocks2mAligned).arg(stats.free2m));
    // Runs below 2 MiB (32 frames): buckets 0 to 4.
    uint64_t small = 0;
    for (size_t i = 0; i < s.bucketRuns.size() && i < 5; ++i)
        small += s.bucketRuns[i];
    m_vramMapTiles[3]->setValue(QString::number(s.runs), QString(),
                                tr("%1 under 2 MiB").arg(small));
    const ContigFail &contig = m_recorder->contigFail();
    if (m_vramMapTiles.size() > 4 && contig.available()) {
        const uint64_t frag = contig.value("frag_fail");
        const uint64_t last = contig.value("last_bytes"), largest = contig.value("last_largest_free");
        const bool any = contig.value("count") > 0;
        m_vramMapTiles[4]->setValue(any ? number(double(last) / MiB, 1) : QStringLiteral("–"), any ? tr("MiB") : QString(),
                                    any ? tr("free run %1 MiB").arg(number(double(largest) / MiB, 1)) : tr("none yet"));
        QString details =
            any ? tr("Since the driver was loaded: %1 contiguous allocations refused, %2 of them by fragmentation; "
                     "the largest refused request was %3 MiB. At the last one %4 MiB were free.")
                      .arg(contig.value("count"))
                      .arg(frag)
                      .arg(number(double(contig.value("max_bytes")) / MiB, 0),
                           number(double(contig.value("last_free_bytes")) / MiB, 0))
                : QString();
        // The driver's other counters of it, from vram_pressure.
        for (const auto &counter : m_recorder->counters().counters()) {
            if (counter->name != "vram_pressure")
                continue;
            const DriverCounters::Entry *refused = counter->entry("vidmem_alloc_fail");
            const DriverCounters::Entry *gem = counter->entry("gem_sysmem_fallback");
            if (refused)
                details += (details.isEmpty() ? QString() : QStringLiteral(" "))
                           + tr("All video memory allocations refused for lack of memory: %1 (%2 GiB).")
                                 .arg(refused->count)
                                 .arg(number(double(refused->bytes) / MiB / 1024, 1));
            if (gem)
                details += QStringLiteral(" ")
                           + tr("GEM buffers of nvidia-drm put in system memory instead: %1.").arg(gem->count);
        }
        m_vramMapTiles[4]->setDetails(details);
        m_vramMapTiles[4]->setWarning(now, contig.fragStore().recentMean(now, 10'000'000'000LL) > 0);
    }
}

QWidget *GpuView::buildVideoPage(DetailView *detail)
{
    // Left of the table: who the engines work for. Beside it, a list
    // that comes and goes with the processes leaves the charts' height
    // alone.
    auto *page = new QWidget(detail);
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(0, 4, 0, 0);
    // In the statistics' style, without a title: the heads say what it
    // is, the first one's tooltip the rest.
    if (m_channel->nvmlEngines()) {
        m_videoClients = new ProcessTable({tr("Process"), tr("PID"), tr("Decode (%)"), tr("Encode (%)"), tr("JPEG (%)"),
                                           tr("OFA (%)"), tr("3D/compute (%)")},
                                          tr("The processes on the video engines, from NVML, smoothed over a few "
                                             "seconds: a player or browser listed here decodes or encodes in "
                                             "hardware. NVML samples a process that uses the engines little only "
                                             "now and then, so a process stays listed for 10 s after its last "
                                             "sample with video."),
                                          page);
    } else if (m_gpuDevice.driver == "amdgpu") {
        m_videoClients = new ProcessTable({tr("Process"), tr("PID"), tr("Decode (%)"), tr("Encode (%)"), tr("3D/compute (%)")},
                                          tr("Your processes the video codec (VCN) worked for in the last second, from "
                                             "their fdinfo: a player or browser listed here decodes or encodes in "
                                             "hardware. VCN 4 and later count decoding as encoding. Processes of "
                                             "other users are not seen."),
                                          page);
    } else {
        m_videoClients = new ProcessTable({tr("Process"), tr("PID"), tr("Video (%)"), tr("Enhance (%)"), tr("Render (%)")},
                                          tr("Your processes the video engines worked for in the last second, from "
                                             "their fdinfo: a player or browser listed here decodes or encodes in "
                                             "hardware. Processes of other users are not seen."),
                                          page);
    }
    m_videoClients->setEmptyText(tr("No process uses the video engines now."));
    box->addWidget(m_videoClients);
    m_videoUncounted = new QLabel(page);
    m_videoUncounted->setWordWrap(true);
    m_videoUncounted->setEnabled(false);    // muted
    m_videoUncounted->setToolTip(tr("The kernel lets only root read the file descriptors of a program that has file "
                                    "capabilities (KWin: cap_sys_nice) or made itself undumpable, also for its own "
                                    "user. What the GPU does for such a process is in none of the values here."));
    box->addSpacing(8);
    box->addWidget(m_videoUncounted);
    box->addStretch(1);
    detail->setBesideTable(page);
    updateVideoClients();
    return detail;
}

QWidget *GpuView::buildDriverEventsPage(DetailView *detail)
{
    // Left of the table: each counter of the files, as the chart and the
    // table only show their sums.
    // The files side by side, so the page keeps its height; the fixes
    // first, as on the card.
    auto *page = new QWidget(detail);
    auto *row = new QHBoxLayout(page);
    row->setContentsMargins(0, 4, 0, 0);
    row->setSpacing(32);
    std::vector<const CounterSource *> sources;
    for (const auto &src : m_counters)
        sources.push_back(&src);
    std::stable_partition(sources.begin(), sources.end(),
                          [](const CounterSource *s) { return s->name == QLatin1String("fix_hits"); });
    for (const CounterSource *source : sources) {
        const CounterSource &src = *source;
        auto *column = new QWidget(page);
        auto *box = new QVBoxLayout(column);
        box->setContentsMargins(0, 0, 0, 0);
        box->setSpacing(0);
        const bool fix = src.name == QLatin1String("fix_hits");
        EventTable t;
        t.counter = src.counter;
        t.table = new ProcessTable({src.name, tr("Total"), tr("Last 10 s"), tr("Bytes"), tr("Last hit")},
                                   fix ? tr("The fixes of the series that took their path since the driver "
                                            "was loaded, from /proc/driver/nvidia/fix_hits: how often, the "
                                            "bytes involved and when last.")
                                       : tr("The kinds of video memory pressure the driver counted since it "
                                            "was loaded, from /proc/driver/nvidia/vram_pressure: how often, "
                                            "the bytes involved and when last."),
                                   column);
        t.table->setEmptyText(fix ? tr("No fix took its path since the driver was loaded.")
                                  : tr("No video memory pressure since the driver was loaded."));
        t.idle = new QLabel(column);
        t.idle->setWordWrap(true);
        t.idle->setEnabled(false);      // muted
        box->addWidget(t.table);
        box->addSpacing(8);
        box->addWidget(t.idle);
        box->addStretch(1);
        row->addWidget(column, 1);
        m_eventTables.push_back(t);
    }
    detail->setBesideTable(page);
    new SideBySide(row, detail);
    updateDriverEvents(monotonicNs());
    return detail;
}

void GpuView::updateDriverEvents(int64_t now)
{
    if (m_eventTables.empty())
        return;
    // now is when this refresh started, before the sampling: the wall
    // clock comes from its own pair of readings, kept stable over refreshes.
    m_eventClock.sync();
    const QDate today = QDate::currentDate();
    for (const EventTable &t : m_eventTables) {
        std::vector<QStringList> rows;
        QStringList idle;
        for (const auto &e : t.counter->entries) {
            const QString name = QString::fromStdString(e->name);
            if (e->count == 0) {
                idle << name;
                continue;
            }
            double recent = 0;
            const auto &t0 = e->store.tier(0);
            for (auto it = t0.rbegin(); it != t0.rend() && now - it->end_ns < 10'000'000'000LL; ++it)
                recent += it->sum;
            // The driver's clock is CLOCK_MONOTONIC.
            QString last = QStringLiteral("–");
            if (e->last_ns > 0) {
                const QDateTime at = QDateTime::fromMSecsSinceEpoch(m_eventClock.msecsSinceEpoch(int64_t(e->last_ns)));
                last = QLocale().toString(at, at.date() == today ? QStringLiteral("HH:mm:ss")
                                                                 : QStringLiteral("dd.MM. HH:mm:ss"));
            }
            rows.push_back({name, QString::number(e->count),
                            recent > 0 ? QStringLiteral("+%1").arg(recent, 0, 'f', 0) : QStringLiteral("–"),
                            e->bytes > 0 ? QLocale().formattedDataSize(qint64(e->bytes)) : QStringLiteral("–"),
                            last});
        }
        t.table->setRows(rows);
        t.idle->setText(idle.isEmpty() ? QString() : tr("Not hit: %1").arg(idle.join(QStringLiteral(", "))));
        t.idle->setVisible(!idle.isEmpty());
    }
}

void GpuView::updateVideoClients()
{
    if (!m_videoClients)
        return;
    if (m_channel->nvmlEngines()) {
        updateNvmlVideoClients();
        return;
    }
    const DrmClients::Totals *clients = m_channel->clients();
    std::vector<QStringList> rows;
    if (clients) {
        const auto share = [](const DrmClients::Totals::Client &c, const char *engine) {
            const auto it = c.busy.find(engine);
            return it == c.busy.end() ? 0.0 : it->second;
        };
        const bool amd = m_gpuDevice.driver == "amdgpu";
        for (const DrmClients::Totals::Client &c : clients->active) {
            if (amd) {
                // JPEG decoding counts as decoding.
                const double dec = std::max(share(c, "dec"), share(c, "jpeg")), enc = share(c, "enc");
                if (dec > 0 || enc > 0)
                    rows.push_back({QString::fromStdString(c.name), QString::number(c.pid), number(dec, 1),
                                    number(enc, 1), number(std::max(share(c, "gfx"), share(c, "compute")), 1)});
                continue;
            }
            const double video = share(c, "video"), enhance = share(c, "video-enhance");
            if (!(video > 0 || enhance > 0))
                continue;
            rows.push_back({QString::fromStdString(c.name), QString::number(c.pid), number(video, 1),
                            number(enhance, 1), number(share(c, "render"), 1)});
        }
    }
    m_videoClients->setRows(rows);

    QString note;
    if (clients && !clients->unreadable.empty()) {
        QStringList names;
        for (const std::string &name : clients->unreadable)
            names << QString::fromStdString(name);
        note = tr("Not readable, so not counted if they use the GPU: %1").arg(names.join(QStringLiteral(", ")));
    }
    if (note != m_videoUncounted->text())
        m_videoUncounted->setText(note);
    m_videoUncounted->setVisible(!note.isEmpty());
}

void GpuView::updateXrunNote()
{
#ifdef GPUWATCH_PIPEWIRE
    // The nodes with xruns in the last 10 s, drivers first, each with its
    // count; the colour of the most severe.
    const AudioChannel &pw = m_recorder->audio();
    const int64_t now = pw.xruns()->newestNs();
    QStringList drivers, followers;
    long total = 0;
    for (const auto &x : pw.xrunSources()) {
        const long n = std::lround(x->store.rangeStats(now, kAverageWindow, 0).sum);
        if (n <= 0)
            continue;
        total += n;
        (x->isDriver ? drivers : followers)
            << QStringLiteral("%1 %2").arg(QString::fromStdString(x->label)).arg(n);
    }
    QString text, tip;
    if (total > 0) {
        text = total == 1 ? tr("Audio: 1 xrun in 10 s") : tr("Audio: %1 xruns in 10 s").arg(total);
        if (!drivers.isEmpty())
            tip += tr("Device (driver) ran dry: %1").arg(drivers.join(QStringLiteral(", ")));
        if (!followers.isEmpty())
            tip += (tip.isEmpty() ? QString() : QStringLiteral("\n"))
                   + tr("Node late: %1").arg(followers.join(QStringLiteral(", ")));
        text += QStringLiteral(" · ") + (drivers + followers).join(QStringLiteral(", "));
        tip += tr("\nXruns of PipeWire's audio graph; a note, not part of the verdict. The Audio page has "
                  "the details.");
    }
    if (text != m_xrunNote->text()) {
        m_xrunNote->setText(text);
        m_xrunNote->setToolTip(tip);
    }
    if (total > 0) {
        QPalette p = m_xrunNote->palette();
        const QColor c = Theme::fromPalette(palette()).color(drivers.isEmpty() ? Category::EventFallback
                                                                               : Category::EventFailure);
        if (p.color(QPalette::WindowText) != c) {
            p.setColor(QPalette::WindowText, c);
            m_xrunNote->setPalette(p);
        }
    }
    m_xrunNote->setVisible(total > 0);
#endif
}

std::vector<StateStrip::Row> GpuView::vramRows(bool failures)
{
    std::vector<StateStrip::Row> rows;
    if (const VidmemChannel *vidmem = m_channel->vidmem())
        rows.push_back({tr("VRAM fragmented"), &vidmem->fragmentationStore(), Category::VramFragmentation,
                        StateStrip::Row::Kind::Share});
    const ContigFail &contig = m_recorder->contigFail();
    if (failures && contig.available()) {
        rows.push_back({tr("Fragmentation failures"), &contig.fragStore(), Category::EventFailure,
                        StateStrip::Row::Kind::Events});
    }
    return rows;
}

std::vector<StateStrip::Row> GpuView::commonStripRows()
{
    // The gaps without frames of the chosen application, as while a game
    // loads: on every page, so they line up with what else happened.
    std::vector<StateStrip::Row> rows = {
        {tr("No frames"), &m_frameRecorder->gaps(), Category::Fps, StateStrip::Row::Kind::Share}};
#ifdef GPUWATCH_PIPEWIRE
    // The xruns of PipeWire's graph, each node a part: a driver's (the
    // device ran dry) more severe than a follower's (a node was late).
    syncXrunParts();
    StateStrip::Row xruns{tr("Xruns"), m_recorder->audio().xruns(), Category::EventFallback,
                          StateStrip::Row::Kind::Events};
    xruns.source = &m_xrunParts;
    rows.push_back(std::move(xruns));
#endif
    return rows;
}

void GpuView::addStrip(DetailView *detail, std::vector<StateStrip::Row> rows)
{
    for (StateStrip::Row &row : commonStripRows())
        rows.push_back(std::move(row));
    if (!rows.empty())
        detail->addStateStrip(std::move(rows));
}

void GpuView::syncXrunParts()
{
    const auto &sources = m_recorder->audio().xrunSources();
    for (size_t i = m_xrunParts.size(); i < sources.size(); ++i) {
        const AudioChannel::XrunSource &x = *sources[i];
        const QString label = QString::fromStdString(x.label);
        m_xrunParts.push_back({x.isDriver ? tr("%1 (driver)").arg(label) : label, &x.store,
                               x.isDriver ? Category::EventFailure : Category::EventFallback, x.isDriver ? 1 : 0});
    }
}

QWidget *GpuView::buildAudioPage(DetailView *detail)
{
    // Left of the table, as on the Video page: the drivers, each with
    // the nodes it drives under it, as pw-top lists them.
    auto *page = new QWidget(detail);
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(0, 4, 0, 0);
    m_audioNodes = new ProcessTable(
        {tr("Node"), tr("Name"), tr("Quantum (frames)"), tr("Rate (Hz)"), tr("Wait (µs)"), tr("Busy (µs)"),
         tr("B/Q (%)"), tr("Graph (%)"), tr("Xruns")},
        tr("PipeWire's drivers, each with the nodes it drives indented under it, from its profiler as pw-top "
           "shows them, the busiest cycle of the latest sample: Wait from the signal to waking up, Busy from "
           "waking up to finishing, B/Q the busy time over the driver's quantum, Graph (drivers) the time the "
           "whole graph needed over the quantum. Xruns since gpuwatch started: of a driver, its device's buffer "
           "ran empty or full; of a node, it had not finished when the next cycle began. A row with an xrun in "
           "the last 10 s is red. Quantum and rate of a node are the ones it asks for."),
        page);
    m_audioNodes->setEmptyText(tr("No audio driver cycles now."));
    m_audioNodes->setColumnAlignment(1, Qt::AlignLeft);
    m_audioNodes->reserveRowTints();
    box->addWidget(m_audioNodes);
    m_audioStatus = new QLabel(page);
    m_audioStatus->setWordWrap(true);
    m_audioStatus->setEnabled(false);   // muted
    box->addSpacing(8);
    box->addWidget(m_audioStatus);
    box->addStretch(1);
    detail->setBesideTable(page);
    updateAudioNodes();
    return detail;
}

void GpuView::updateAudioNodes()
{
    if (!m_audioNodes)
        return;
    const AudioChannel &pw = m_recorder->audio();
    const int64_t now = pw.reserve()->newestNs();
    const auto &nodes = pw.nodes();
    // ALSA's node names run to 90 characters and differ at their end:
    // shortened in the middle, so the table leaves room for the
    // statistics beside it.
    const auto shorten = [](const std::string &text, int keep) {
        const QString t = QString::fromStdString(text);
        return t.size() <= keep ? t : t.left(keep / 2 - 1) + QStringLiteral("…") + t.right(keep - keep / 2);
    };
    std::vector<QStringList> rows;
    for (const AudioChannel::Node &n : nodes) {
        const QString label = shorten(n.label(), 26);
        rows.push_back({n.isDriver ? label : QStringLiteral("    ") + label, shorten(n.nodeName(), 26),
                        n.quantum ? QString::number(n.quantum) : QString(),
                        n.rate ? QString::number(n.rate) : QString(), number(n.waitUs, 1), number(n.busyUs, 1),
                        number(n.busyShare, 2), n.isDriver ? number(n.reserve, 2) : QString(),
                        QString::number(n.xruns)});
    }
    m_audioNodes->setRows(rows);
    const Theme theme = Theme::fromPalette(palette());
    for (size_t r = 0; r < nodes.size(); ++r) {
        const bool recent = nodes[r].xrun_ns != 0 && now - nodes[r].xrun_ns < kAverageWindow;
        m_audioNodes->setRowColor(r, recent ? theme.color(Category::EventFailure) : QColor());
    }
    const QString status = pw.connected() ? QString() : QString::fromStdString(pw.error());
    if (status != m_audioStatus->text())
        m_audioStatus->setText(status);
    m_audioStatus->setVisible(!status.isEmpty());
}

QWidget *GpuView::buildMemoryPage(DetailView *detail)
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
    ref(tr("Page cache"), m_recorder->memory().cache(), tr("GiB"), Category::PageCache);
    ref(tr("Dirty"), m_recorder->memory().dirty(), tr("MiB"), Category::Dirty);
    ref(tr("Free"), m_recorder->memory().free(), tr("GiB"), Category::MemFree);
    ref(tr("Swap"), m_recorder->memory().swap(), tr("GiB"), Category::Swap);
    ref(tr("Refaults"), m_recorder->memory().refaultStore(), tr("/s"), Category::Faults);
    ref(tr("Pressure"), m_recorder->memory().pressureSome(), tr("%"), Category::Pressure);
    ref(tr("Major faults"), m_recorder->memory().majorFaults(), tr("/s"), Category::Faults);
    ref(tr("Fragmentation"), m_recorder->memory().fragmentationStore(), tr("%"), Category::Fragmentation);

    // Health above the chart: what holds allocations up.
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *tiles = new QWidget(page);
    auto *flow = new FlowLayout(tiles, 8);
    flow->setContentsMargins(0, 0, 0, 0);
    const std::pair<QString, QString> health[] = {
        {tr("Fragmentation"),
         tr("The share of free memory in blocks smaller than 32 KiB (below order 3, the kernel's costly "
            "order; Normal zone of /proc/buddyinfo, of the NUMA node worst off where there are several). "
            "It is how free memory is split, not the chance of a given allocation. Up to 32 KiB the "
            "kernel tries hard to allocate, "
            "with reclaim and compaction: driver and network buffers and kernel stacks live there. "
            "Yellow while the zone's free memory is below its low watermark (kswapd reclaims), red "
            "below min (allocations reclaim themselves) or without any free block of 32 KiB or "
            "more (allocations up to 32 KiB compact themselves); both stall them. Below, whether "
            "any 2 MiB block is left for huge pages: without, the system runs, a little slower.")},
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
        m_memoryTiles.back()->setWarnColor(Category::Warn);
        flow->addWidget(m_memoryTiles.back());
    }
    if (m_recorder->memory().hasDriverSysmem()) {
        m_sysmemTile = new KpiTile(
            tr("Driver sysmem"),
            tr("System memory the NVIDIA driver has allocated right now, cached, write-combined and uncached "
               "together (/proc/driver/nvidia/sysmem of the ogkm series). Below, the freed pages its page "
               "pools keep for reuse; the uncached pools share a cap (uncached_pool_max_mb). The details also "
               "give the free pageblocks the driver keeps in reserve for large allocations "
               "(sysmem_block_reserve_mb)."),
            tiles);
        flow->addWidget(m_sysmemTile);
    }
    // Beside the figures, as on the VRAM map: the free memory by block
    // size, of the zone and node the Fragmentation figure reads.
    m_buddyHistogram = new SizeHistogram;
    m_buddyHistogram->setFixedHeight(m_memoryTiles.front()->sizeHint().height());
    auto *row = new TilesRow(tiles, m_buddyHistogram, page);
    auto *rowBox = new QVBoxLayout;
    rowBox->setContentsMargins(20, 12, 20, 0);
    rowBox->addWidget(row);
    layout->addLayout(rowBox);
    layout->addWidget(detail, 1);
    return page;
}

void GpuView::updateBuddyHistogram()
{
    // The kernel's free blocks per order, 2^order pages each: 4 KiB to
    // 4 MiB with 4 KiB pages. Free memory in larger pieces is counted as
    // several blocks of the largest order.
    const std::vector<uint64_t> &buddy = m_recorder->memory().buddy();
    static const double page = double(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
    // Powers of two: whole KiB or MiB.
    auto exact = [](double size) {
        return size >= 1024 * 1024 ? tr("%1 MiB").arg(size / (1024 * 1024), 0, 'f', 0)
                                   : tr("%1 KiB").arg(size / 1024, 0, 'f', 0);
    };
    std::vector<SizeHistogram::Bucket> buckets(buddy.size());
    for (size_t o = 0; o < buddy.size(); ++o) {
        const double size = page * double(uint64_t(1) << o);
        buckets[o].label = size >= 1024 * 1024 ? QStringLiteral("%1M").arg(size / (1024 * 1024), 0, 'f', 0)
                                               : QStringLiteral("%1K").arg(size / 1024, 0, 'f', 0);
        buckets[o].range = exact(size);
        if (o + 1 == buddy.size())
            buckets[o].label += QLatin1Char('+');
        buckets[o].count = buddy[o];
        buckets[o].bytes = size * double(buddy[o]);
    }
    const QString largest = buddy.empty() ? QString() : exact(page * double(uint64_t(1) << (buddy.size() - 1)));
    const QString node = m_recorder->memory().nodeCount() > 1 ? tr(", node %1").arg(m_recorder->memory().node())
                                                               : QString();
    m_buddyHistogram->setTitle(tr("Free blocks by size: MiB free per size (Normal zone%1)").arg(node), tr("blocks"),
                               tr("%1+: larger free memory counts as several %1 blocks").arg(largest));
    m_buddyHistogram->setBuckets(std::move(buckets));
}

void GpuView::sampleMemory(int64_t now)
{
    const memstats::MemInfo &mem = m_recorder->memory().info();
    const std::vector<uint64_t> &buddy = m_recorder->memory().buddy();
    const double refaults = m_recorder->memory().refaults();
    const double frag = m_recorder->memory().fragmentation();
    const PressureSource::Share &pressure = m_recorder->memory().pressure();
    const double psi = 100 * pressure.some;
    const double compact = m_recorder->memory().compactRate();
    const double thp = m_recorder->memory().thpRate();
    const bool swapGrows = m_recorder->memory().swapGrows();

    const double refaultsS = smooth("mem-refaults", refaults, now);
    const QString yellow = Theme::fromPalette(palette()).color(Category::Warn).name();
    auto mark = [&](const QString &text, bool on) {
        return on ? QStringLiteral("<span style=\"color:%1\">%2</span>").arg(yellow, text) : text;
    };
    if (m_memoryCard) {
        if (m_ramSlot == 0)
            m_memoryCard->setValue(number(mem.used(), 1), tr("GiB"));
        else
            m_memoryCard->setSecondValue(number(mem.used(), 1), tr("GiB"));
        QString note = tr("of %1").arg(number(m_recorder->memory().info().total, 0));
        note += QStringLiteral(" · ")
                + mark(tr("cache %1").arg(number(mem.cache(), 0)), refaultsS >= kRefaultsPerSecond);
        if (mem.swapTotal > 0)
            note += QStringLiteral(" · ") + mark(tr("swap %1").arg(number(mem.swapUsed(), 1)), swapGrows);
        m_memoryCard->setValueNote(m_ramSlot, note);
    }
    if (m_memoryTiles.empty() || m_pages->currentWidget() == nullptr)
        return;
    if (m_buddyHistogram && m_buddyHistogram->isVisible())
        updateBuddyHistogram();
    // The orders as bars in the tooltip, as rich text: the block size, a
    // bar as wide as the share of free memory in such blocks, the share.
    double pages = 0;
    for (size_t o = 0; o < buddy.size(); ++o)
        pages += double(buddy[o]) * double(uint64_t(1) << o);
    const QString barColor = Theme::fromPalette(palette()).color(Category::Fragmentation).name();
    constexpr int kBarWidth = 120;
    QString rows;
    for (size_t o = 0; o < buddy.size() && pages > 0; ++o) {
        const double share = double(buddy[o]) * double(uint64_t(1) << o) / pages;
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
    // Yellow and red by the watermarks of the free memory in blocks of
    // 32 KiB or more; the huge pages only as a note. Red fades into the
    // yellow when it gets better.
    const MemoryChannel::Level level = m_recorder->memory().level();
    m_memoryTiles[0]->setValue(number(fragS, 1), tr("%"),
                               m_recorder->memory().hugeBlocks() ? tr("free in < 32 KiB")
                                                                 : tr("no 2 MiB block left"));
    m_memoryTiles[0]->setWarning(now, level != MemoryChannel::Level::Ok,
                                 level == MemoryChannel::Level::Min ? Category::Critical : Category::Warn);
    const memstats::Watermarks &wm = m_recorder->memory().watermarks();
    const auto mib = [](uint64_t pages) { return number(double(pages) * 4096 / (1 << 20), 0); };
    // With several NUMA nodes, the figures are the node's worst off.
    const int nodes = m_recorder->memory().nodeCount();
    const QString zone = nodes > 1 ? tr("Normal zone of node %1 (the worst off of %2 nodes)")
                                         .arg(m_recorder->memory().node())
                                         .arg(nodes)
                                   : tr("Normal zone");
    const QString marks = wm.ok ? tr("<p>%1: %2 MiB free, %3 MiB of it in blocks of 32 KiB or more; "
                                     "watermarks min %4, low %5, high %6 MiB.</p>")
                                      .arg(zone, mib(wm.free), mib(m_recorder->memory().costlyFreePages()),
                                           mib(wm.min), mib(wm.low), mib(wm.high))
                                : QString();
    m_memoryTiles[0]->setDetails(
        marks + tr("<p>Free memory per block size:</p><table cellspacing=\"2\" cellpadding=\"1\">%1</table>").arg(rows));
    m_memoryTiles[1]->setValue(number(compactS, 1), tr("/s"), tr("over 10 s"));
    m_memoryTiles[1]->setWarning(now, compactS >= 0.05);
    m_memoryTiles[2]->setValue(number(thpS, 1), tr("/s"), tr("over 10 s"));
    m_memoryTiles[2]->setWarning(now, thpS >= 0.05);
    m_memoryTiles[3]->setValue(number(refaultsS, 1), tr("/s"), tr("cache %1 GiB").arg(number(mem.cache(), 1)));
    m_memoryTiles[3]->setWarning(now, refaultsS >= kRefaultsPerSecond);
    m_memoryTiles[4]->setValue(number(psiS, 1), tr("%"),
                               tr("some; full %1 %").arg(number(smooth("mem-psi-full", 100 * pressure.full, now), 1)));
    if (m_sysmemTile) {
        const memstats::DriverSysmem &sys = m_recorder->memory().driverSysmem();
        const auto pmib = [](uint64_t pages) { return number(memstats::pagesToMiB(pages), 0); };
        if (!sys.ok) {
            m_sysmemTile->setValue(QStringLiteral("–"), tr("MiB"), tr("file not readable"));
            m_sysmemTile->setDetails(QString());
            return;
        }
        m_sysmemTile->setValue(pmib(sys.usedCached + sys.usedWc + sys.usedUc), tr("MiB"),
                               sys.uncachedLimit ? tr("pools %1 · uc %2/%3")
                                                       .arg(pmib(sys.poolCached), pmib(sys.poolUncached),
                                                            pmib(sys.uncachedLimit))
                                                 : tr("pools %1").arg(pmib(sys.poolCached)));
        // An older driver has no reserve figures, a disabled reserve a target
        // of 0; the CMA part only shows while the reserve holds CMA blocks
        QString reserve;
        if (sys.reserveTarget)
            reserve = sys.reserveCma ? tr("<p>Block reserve: %1 MiB of %2 MiB, %3 MiB of it from CMA.</p>")
                                           .arg(pmib(sys.reserve), pmib(sys.reserveTarget), pmib(sys.reserveCma))
                                     : tr("<p>Block reserve: %1 MiB of %2 MiB.</p>")
                                           .arg(pmib(sys.reserve), pmib(sys.reserveTarget));
        // An older driver or a disabled arena has a limit of 0
        QString arena;
        if (sys.arenaLimit)
            arena = tr("<p>Small-page arena: %1 MiB used of %2 MiB, limit %3 MiB.</p>")
                        .arg(pmib(sys.arenaUsed), pmib(sys.arena), pmib(sys.arenaLimit));
        m_sysmemTile->setDetails(
            tr("<p>In use: cached %1 MiB, write-combined %2 MiB, uncached %3 MiB.</p>"
               "<p>Page pools: cached %4 MiB, uncached %5 MiB of %6 MiB.</p>")
                .arg(pmib(sys.usedCached), pmib(sys.usedWc), pmib(sys.usedUc), pmib(sys.poolCached),
                     pmib(sys.poolUncached), pmib(sys.uncachedLimit)) +
            reserve + arena);
    }
}

void GpuView::sampleCpu(int64_t now)
{
    const CpuSensors::Sample &s = m_recorder->cpu().last();
    if (m_cpuPageCard) {
        m_cpuPageCard->setValue(number(smooth("cpupkg", s.packageTemp, now), 1), tr("°C"));
        m_cpuPageCard->setSecondValue(number(smooth("cpucore", s.maxCoreTemp, now), 1), tr("°C"));
        m_cpuPageCard->setAverage(QString());
    }
}

void GpuView::nvmlSampled(GpuChannel &channel, const NvmlSample &s)
{
    if (&channel != m_channel)
        return;
    if (m_pcieCard) {
        m_pcieCard->setValue(megabytesPerSec(smooth("rx", s.rxBytesPerSec, s.t_ns)), tr("MB/s"));
        m_pcieCard->setSecondValue(megabytesPerSec(smooth("tx", s.txBytesPerSec, s.t_ns)),
                                   tr("MB/s"));
    }
    if (!s.fanPercent.empty())     // fans are read once a second
        showGpuFans(s.fanPercent, s.t_ns);
    if (m_videoCard && m_channel->nvmlEngines()) {
        const bool both = !std::isnan(s.decoderPercent) && !std::isnan(s.encoderPercent);
        const double first = std::isnan(s.decoderPercent) ? s.encoderPercent : s.decoderPercent;
        m_videoCard->setValue(number(smooth("decoder", first, s.t_ns), 1), tr("%"));
        if (both)
            m_videoCard->setSecondValue(number(smooth("encoder", s.encoderPercent, s.t_ns), 1), tr("%"));
        showWhileActive(m_videoCard, m_videoSeenNs, s.decoderPercent > 0 || s.encoderPercent > 0 || s.jpegPercent > 0 || s.ofaPercent > 0, s.t_ns);
        updateVideoClients();      // smoothed with every sample
    }
    if (s.pstate != m_pstate) {
        m_pstate = s.pstate;
        m_badges->setValue(m_pstateBadge, m_pstate >= 0 ? QStringLiteral("P%1").arg(m_pstate) : QString(),
                           tr("Performance state (P0 is the fastest)"));
    }
    refreshLeds(s.t_ns);
}

void GpuView::buildSidebarStatus(const std::function<int(const QString &)> &pageOf)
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
        if (!(m_channel->reasonMask() & r.bit))
            continue;
        const QString page = r.color == Category::GpuPower ? tr("Power")
                             : r.color == Category::GpuTemp ? tr("Temperature")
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
        add(tr("Driver events"), fix ? tr("Fix hits") : tr("VRAM pressure"), fix ? Category::FixHits : Category::VramPressure, src.led,
            nullptr, fix ? statusfit::kRoutine : statusfit::kCritical);
    }
    add(tr("Frames"), tr("Presenting"), Category::Fps, -1, &m_layerActivity, statusfit::kRoutine);
    if (m_fanStopLed >= 0)
        add(tr("Fans"), tr("Fan stopped"), Category::Critical, m_fanStopLed, nullptr, statusfit::kCritical);
    if (m_cpuThermLed >= 0)
        add(tr("CPU"), tr("Thermal"), Category::CpuTemp, m_cpuThermLed, nullptr, statusfit::kCritical);
    if (m_cpuPowerLed >= 0)
        add(tr("CPU"), tr("Power limit"), Category::CpuPower, m_cpuPowerLed, nullptr, statusfit::kCritical);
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

const Activity *GpuView::ledActivity(int led) const
{
    for (const auto &r : m_reasonLeds) {
        if (r.led == led)
            return r.activity;
    }
    for (const auto &src : m_counters) {
        if (src.led == led)
            return &src.counter->activity;
    }
    if (led >= 0 && led == m_cpuThermLed)
        return &m_recorder->cpu().thermal();
    if (led >= 0 && led == m_cpuPowerLed)
        return &m_recorder->cpu().powerLimited();
    if (led >= 0 && led == m_fanStopLed)
        return &m_recorder->fans().stopped();
    return nullptr;
}

Activity::Level GpuView::ledLevel(int led, int64_t now) const
{
    const Activity *a = ledActivity(led);
    return a ? a->level(now) : Activity::Level::Off;
}

void GpuView::updateAlarms(int64_t now)
{
    const int64_t interval = kSampleMs * int64_t(1000000);
    const double temp = gpuValue(GpuQuantity::Temp);
    const double load = gpuValue(GpuQuantity::Busy);
    bool thermal = false, power = false;
    for (const auto &r : m_reasonLeds) {
        const bool on = r.activity->level(now) == Activity::Level::On;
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
    const double cpuThrottled = m_recorder->cpu().thermal().activeShare(now);
    const bool hot = temp >= 90 || thermal || m_recorder->cpu().last().packageTemp >= 95
                     || (!std::isnan(cpuThrottled) && cpuThrottled >= 0.2);
    const bool stopped = m_recorder->fans().stopped().level(now) == Activity::Level::On;
    const PciLink &link = m_channel->link();
    const bool downgraded = m_channel->hasLink() && load >= 50
                            && (link.gen < link.maxGen || link.width < link.maxWidth);
    bool vram = false;
    for (const auto &src : m_counters) {
        if (src.name == QLatin1String("vram_pressure") && src.counter->activity.level(now) == Activity::Level::On)
            vram = true;
    }
    // The GPU's own, for the other views' status bars.
    const bool gpu[kGpuAlarms] = {temp >= 90 || thermal, power, downgraded};
    for (int a = 0; a < kGpuAlarms; ++a)
        m_gpuAlarms[a].add(now, gpu[a], interval);
    if (m_backgroundAlarms.empty() && m_window.views().size() > 1)
        addBackgroundAlarms();
    for (const BackgroundAlarm &b : m_backgroundAlarms) {
        const Activity::Level level = b.view->gpuAlarmLevel(b.alarm, now);
        m_alarms->setLedVisible(b.led, level != Activity::Level::Off);
        m_alarms->setLevel(b.led, level);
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

void GpuView::addBackgroundAlarms()
{
    const std::tuple<GpuAlarm, QString, Category> alarms[] = {
        {GpuHot, tr("HOT"), Category::Critical},
        {GpuPower, tr("POWER"), Category::GpuPower},
        {GpuPcie, tr("PCIe"), Category::PcieRx},
    };
    for (GpuView *view : m_window.views()) {
        if (view == this)
            continue;
        for (const auto &[alarm, name, color] : alarms) {
            const QString text = QStringLiteral("%1 %2").arg(view->gpuTag(), name);
            const int led = m_alarms->addLed(text, text, color);
            m_alarms->setLedVisible(led, false);
            m_backgroundAlarms.push_back({view, alarm, led});
        }
    }
    // A click shows that GPU.
    m_alarms->onClick = [this](int item) {
        for (const BackgroundAlarm &b : m_backgroundAlarms) {
            if (b.led == item)
                m_window.switchGpu(QString::fromStdString(b.view->channel().device().pci));
        }
    };
    m_alarms->setCursor(Qt::PointingHandCursor);
}

QString GpuView::gpuTag() const
{
    if (m_gpuMinor >= 0)
        return tr("GPU %1").arg(m_gpuMinor);
    if (m_gpuDevice.integrated)
        return tr("iGPU");
    // The bus and device of the PCI address, "03:00".
    const QString pci = QString::fromStdString(m_gpuDevice.pci);
    return pci.size() >= 10 ? pci.mid(5, 5) : pci;
}

void GpuView::refreshLeds(int64_t now)
{
    for (const auto &r : m_reasonLeds)
        m_leds->setLevel(r.led, r.activity->level(now));
    for (const auto &src : m_counters)
        m_leds->setLevel(src.led, src.counter->activity.level(now));
    if (m_cpuThermLed >= 0)
        m_leds->setLevel(m_cpuThermLed, m_recorder->cpu().thermal().level(now));
    if (m_cpuPowerLed >= 0)
        m_leds->setLevel(m_cpuPowerLed, m_recorder->cpu().powerLimited().level(now));
    if (m_fanStopLed >= 0)
        m_leds->setLevel(m_fanStopLed, m_recorder->fans().stopped().level(now));
}

QString GpuView::amdReasonText(uint64_t bit) const
{
    // As amdThrottleReasons() sorts the firmware's throttle bits.
    switch (bit) {
    case NvmlReason::SwPowerCap:
        return tr("The firmware holds the clocks at a power limit (PPT, on APUs also SPL, fast and slow PPT): "
                  "the GPU, or on an APU the whole chip, draws what the cap allows.");
    case NvmlReason::BoardLimit:
        return tr("The firmware holds the clocks at a current limit of the voltage regulators (TDC, EDC) or "
                  "for power alignment with the CPU (APCC).");
    case NvmlReason::SwThermal:
        return tr("The firmware lowers the clocks to keep a temperature below its limit: the edge, the "
                  "hotspot, the memory or a voltage regulator. Points to cooling: fan curve, airflow, dust.");
    case NvmlReason::HwThermal:
        return tr("A voltage regulator signalled that it is too hot (VRHOT). Should not happen with working "
                  "cooling.");
    case NvmlReason::HwSlowdown:
        return tr("PROCHOT was asserted from outside the GPU, by the board or the CPU, and the clocks cut.");
    case NvmlReason::Reliability:
        return tr("The firmware's limit for the chip's lifetime (FIT): the clocks stop below what voltage and "
                  "temperature would allow.");
    default:
        break;
    }
    return QString();
}

QString GpuView::ledToolTip(int item) const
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
        if (r.led != item)
            continue;
        if (m_channel->nvmlStatus() != GpuChannel::NvmlStatus::Ok) {
            // amdgpu: what of gpu_metrics' throttle status the LED shows.
            return describe(tr("Clock event reason: %1\n%2").arg(r.name, wrapText(amdReasonText(r.bit))), *r.activity);
        }
        return describe(tr("Clock event reason: %1 (0x%2)\n%3")
                            .arg(r.name, QString::number(r.bit, 16), wrapText(r.description)),
                        *r.activity);
    }
    if (item == m_cpuThermLed && item >= 0)
        return describe(tr("CPU thermal throttling\n%1")
                            .arg(wrapText(tr("The CPU package or one of its cores was held back for "
                                             "temperature (thermal_throttle in sysfs): its clocks drop until "
                                             "it cools down. Points to cooling: cooler contact, paste, dust, "
                                             "fan curve."))),
                        m_recorder->cpu().thermal());
    if (item == m_cpuPowerLed && item >= 0)
        return describe(tr("CPU power limit\n%1")
                            .arg(wrapText(tr("The CPU package ran at its power limit (RAPL: %1 W long term, "
                                             "%2 W short term): the firmware holds the clocks down for power, "
                                             "not for temperature.")
                                              .arg(number(m_recorder->cpu().sensors().longTermLimit(), 0),
                                                   number(m_recorder->cpu().sensors().shortTermLimit(), 0)))),
                        m_recorder->cpu().powerLimited());
    if (item == m_fanStopLed && item >= 0)
        return describe(tr("Fan stopped\n%1")
                            .arg(wrapText(tr("A fan of the system that turned before stands while the CPU "
                                             "package is at 70 °C or more. A fan in its zero-rpm mode only "
                                             "stops while it is cool; check the fan and its cable."))),
                        m_recorder->fans().stopped());
    for (const auto &src : m_counters) {
        if (src.led != item)
            continue;
        const QString what =
            src.name == QLatin1String("fix_hits")
                ? tr("Counts each time one of the series' fixes took its path, i.e. a case the "
                     "unpatched driver would have handled wrongly happened. Lights while a "
                     "counter in /proc/driver/nvidia/fix_hits increases; the Driver events page "
                     "lists each counter.")
                : tr("Counts video memory pressure: refused video memory allocations, retries "
                     "with smaller pages, fallbacks to system memory and failed maps, from "
                     "/proc/driver/nvidia/vram_pressure. Lights while a counter increases; "
                     "frequent activity means video memory is full.");
        // The counters that grew lately, the latest first.
        std::vector<const DriverCounters::Entry *> hit;
        for (const auto &e : src.counter->entries) {
            if (e->last_ns > 0 && eventClass(src.counter->name, e->name) != EventClass::Info)
                hit.push_back(e.get());
        }
        std::sort(hit.begin(), hit.end(), [](auto *a, auto *b) { return a->last_ns > b->last_ns; });
        QString latest;
        WallClock clock;
        clock.sync();
        for (size_t i = 0; i < hit.size() && i < 3; ++i) {
            const QDateTime at = QDateTime::fromMSecsSinceEpoch(clock.msecsSinceEpoch(int64_t(hit[i]->last_ns)));
            latest += tr("\n%1: last at %2, %3 in total")
                          .arg(QString::fromStdString(hit[i]->name), QLocale().toString(at, QStringLiteral("HH:mm:ss")))
                          .arg(hit[i]->count);
        }
        return describe(tr("%1: counters increased\n%2%3").arg(src.name, wrapText(what), latest),
                        src.counter->activity);
    }
    return {};
}

SeriesStore *GpuView::newStore()
{
    m_stores.push_back(std::make_unique<SeriesStore>());
    return m_stores.back().get();
}

SensorCard *GpuView::addCard(const QString &title, const QString &source, Category color)
{
    auto *card = new SensorCard(title, source, color, this);
    int n = int(m_cards.size());
    m_grid->addWidget(card, n / 2, n % 2);
    m_cards.push_back(card);
    return card;
}

const GpuSensors *GpuView::gpuSensors() const
{
    return m_channel ? m_channel->sensors() : nullptr;
}

// What a frame cost, on a page: the reference chart of joules per frame
// and the table in its ranges' summaries (Frames, Power).
void GpuView::addEnergyPerFrame(DetailView *page)
{
    if (m_energyCard) {
        // The value: both where both are there, else the one there is.
        const bool both = gpuPowerStore() && cpuPowerStore();
        const SeriesStore *value = both ? &m_energyPerFrame.sum()
                                   : gpuPowerStore() ? &m_energyPerFrame.gpu()
                                                     : &m_energyPerFrame.cpu();
        page->addReference(
            tr("Energy per frame"), m_energyCard, {}, {tr("Energy per frame"), value, tr("J"), 2},
            tr("Joules per frame over the last 10 s: the energy over the frames, not a mean of momentary "
               "values. %1")
                .arg(both ? tr("GPU board power, CPU package (RAPL) and their sum, the figure.")
                     : gpuPowerStore() ? tr("GPU board power; the CPU package's power is not readable.")
                                       : tr("CPU package (RAPL); the GPU has no power reading.")));
    }
    // A range's summary with what a frame cost: GPU board power and
    // the CPU package from RAPL, where readable.
    {
        const CpuSensors &sensors = m_recorder->cpu().sensors();
        RangeEnergy energy;
        energy.frames = m_fpsView;
        energy.gpu = gpuPowerStore();
        energy.cpu = cpuPowerStore();
        if (!sensors.hasPowerZone())
            energy.cpuHint = tr("No CPU package power: the system has no RAPL power zone.");
        else if (!sensors.hasPower())
            energy.cpuHint = tr("No CPU package power: %1.").arg(QString::fromStdString(sensors.powerProblem()));
        page->setRangeEnergy(energy);
    }
}

const SeriesStore *GpuView::gpuPowerStore() const
{
    return hasGpu(GpuQuantity::Power) ? m_channel->store(GpuQuantity::Power) : nullptr;
}

const SeriesStore *GpuView::cpuPowerStore() const
{
    return m_recorder->cpu().sensors().hasPower() ? m_recorder->cpu().power() : nullptr;
}

bool GpuView::hasGpu(GpuQuantity quantity) const
{
    return m_channel && m_channel->has(quantity);
}

double GpuView::gpuValue(GpuQuantity quantity) const
{
    return m_channel ? m_channel->value(quantity) : NAN;
}

void GpuView::buildCards()
{
    const QString gpuSource = gpuSensors() ? QString::fromStdString(gpuSensors()->source()) : QStringLiteral("hwmon");
    // What the Intel GPU's values are: RC6 residency and RAPL, not hwmon.
    const bool intel = m_gpuDevice.driver == "i915" || m_gpuDevice.driver == "xe";

    auto bind = [&](SensorCard *card, GpuQuantity quantity, Category c, bool right = false) {
        SeriesStore *store = m_channel->store(quantity);
        card->chart()->addSeries({store, c, ChartSeries::Kind::Gauge, right});
        return store;
    };

    // Each card has the GPU as its first series and the CPU second; without
    // the GPU's sensor the CPU alone is the first.
    const bool power = hasGpu(GpuQuantity::Power);
    if (power || m_recorder->cpu().sensors().hasPowerZone()) {
        const bool gpu = power;
        const bool cpu = m_recorder->cpu().sensors().hasPowerZone();
        auto *card = addCard(tr("Power"), !gpu ? tr("CPU: RAPL") : cpu ? tr("GPU: %1 · CPU: RAPL").arg(gpuSource) : gpuSource,
                             gpu ? Category::GpuPower : Category::CpuPower);
        const bool cap = hasGpu(GpuQuantity::PowerCap);
        if (gpu) {
            setAverageSource(card, {bind(card, GpuQuantity::Power, Category::GpuPower)}, tr("W"), 0, false);
            if (cap)
                card->chart()->setRange(0, 400, tr("W"));
            else
                card->chart()->setRange(0, 0, tr("W"), true);
        } else {
            // Alone, the CPU takes the card's colour, as its value does.
            card->chart()->addSeries({m_recorder->cpu().power(), Category::CpuPower, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_recorder->cpu().power()}, tr("W"), 0, false);
            card->chart()->setRange(0, 0, tr("W"), true);
        }
        // The CPU package beside it, from RAPL; where the counter is root
        // only, the key's tooltip says why the value is missing.
        QString tip = tr("CPU package power (RAPL)");
        if (!m_recorder->cpu().sensors().hasPower())
            tip += QLatin1Char('\n') + wrapText(raplHint());
        // An AMD APU: the GPU is its GFX block, the whole chip beside it.
        const bool socket = gpu && hasGpu(GpuQuantity::SocketPower);
        const QString gpuTip = intel    ? tr("GPU power (RAPL uncore)")
                               : socket ? tr("GPU power: the APU's GFX block (gpu_metrics)")
                                        : tr("GPU board power");
        const QString socketTip = tr("APU power: CPU, GPU and the rest of the chip (gpu_metrics). The power cap "
                                     "holds for it, not for the GPU alone.");
        if (gpu && cpu) {
            card->chart()->addSeries({m_recorder->cpu().power(), Category::CpuPower, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_recorder->cpu().power();
            card->setSeriesKeys(tr("GPU"), gpuTip, tr("CPU"), Category::CpuPower, tip);
        } else if (!gpu) {
            card->setToolTip(tip);
        }
        if (socket) {
            SeriesStore *store = bind(card, GpuQuantity::SocketPower, Category::SocketPower);
            if (cpu) {
                card->setThirdKey(tr("APU"), Category::SocketPower, socketTip);
            } else {
                m_averages.back().second = store;
                card->setSeriesKeys(tr("GPU"), gpuTip, tr("APU"), Category::SocketPower, socketTip);
            }
        }
        // hwmon reports power in µW with 1 mW steps here: one decimal.
        const int cpuSlot = gpu ? 1 : 0;
        m_valueUpdaters.push_back([this, card, power, cap, cpu, cpuSlot, socket]() {
            if (power) {
                const double v = smooth("power", gpuValue(GpuQuantity::Power), m_sampleNs);
                const double c = cap ? gpuValue(GpuQuantity::PowerCap) : NAN;
                if (!std::isnan(c)) {
                    // A handheld's 15 W in steps of 5, a dGPU's in steps of 50.
                    const double step = c < 50 ? 5 : 50;
                    card->chart()->setRange(0, std::ceil(c * 1.08 / step) * step, tr("W"));
                }
                card->setValue(number(v, 1), tr("W"));
                card->setValueNote(0, std::isnan(c) ? QString()
                                      : socket      ? tr("APU cap %1 W").arg(number(c))
                                                    : tr("%1 W cap").arg(number(c)));
            }
            if (socket) {
                const QString value = number(smooth("socketpower", gpuValue(GpuQuantity::SocketPower), m_sampleNs), 1);
                if (cpu)
                    card->setThirdValue(value, tr("W"));
                else
                    card->setSecondValue(value, tr("W"));
            }
            if (cpu) {
                const QString value = number(smooth("cpupower", m_recorder->cpu().last().power, m_sampleNs), 1);
                if (cpuSlot == 0)
                    card->setValue(value, tr("W"));
                else
                    card->setSecondValue(value, tr("W"));
                const double pl1 = m_recorder->cpu().sensors().longTermLimit();
                if (!m_recorder->cpu().sensors().hasPower()) {
                    // Disabled, in the colour of the hint in the settings.
                    const QColor warn = Theme::fromPalette(palette()).color(Category::Critical);
                    card->setValueNote(cpuSlot, QStringLiteral("<span style=\"color:%1\">%2</span>")
                                                    .arg(warn.name(), tr("disabled")));
                } else {
                    card->setValueNote(cpuSlot, std::isnan(pl1) ? QString() : tr("PL1 %1 W").arg(number(pl1)));
                }
            }
        });
    }

    const bool gpuClock = hasGpu(GpuQuantity::Clock);
    if (gpuClock || m_recorder->cpu().sensors().cpuCount() > 0) {
        // GPU core and CPU mean clock in GHz on one axis; the GPU memory
        // clock and the CPU's highest in the values' tooltips.
        const bool gpu = gpuClock;
        const bool cpu = m_recorder->cpu().sensors().cpuCount() > 0;
        auto *card = addCard(tr("Clocks"), !gpu ? tr("CPU: cpufreq") : cpu ? tr("GPU: %1 · CPU: cpufreq").arg(gpuSource) : gpuSource,
                             gpu ? Category::GpuClock : Category::CpuClock);
        m_cpuClockGhz = cpu ? m_recorder->cpu().clockGhz() : nullptr;
        if (gpu) {
            m_gpuClockGhz = m_channel->store(GpuQuantity::Clock);
            card->chart()->addSeries({m_gpuClockGhz, Category::GpuClock, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_gpuClockGhz}, tr("GHz"), 2, false);
        }
        const bool mem = hasGpu(GpuQuantity::MemClock);
        const QString cpuClockTip = tr("Clock of the CPU the application's busiest thread runs on, without one the "
                                       "highest; the band spans the CPUs busy for 20 % of the time or more (cpufreq)");
        if (cpu) {
            card->chart()->addSeries({m_cpuClockGhz, Category::CpuClock,
                                      ChartSeries::Kind::Gauge, false});
            if (gpu) {
                m_averages.back().second = m_cpuClockGhz;
                card->setSeriesKeys(tr("GPU"), tr("GPU core clock"), tr("CPU"), Category::CpuClock, cpuClockTip);
            } else {
                setAverageSource(card, {m_cpuClockGhz}, tr("GHz"), 2, false);
                card->setToolTip(cpuClockTip);
            }
        }
        m_averages.back().extra = [this, mem, gpu](int value) {
            if (gpu && value == 0)
                return mem ? tr("Memory clock: %1 GHz").arg(number(gpuValue(GpuQuantity::MemClock), 2)) : QString();
            const CpuChannel &c = m_recorder->cpu();
            const QString where = c.focusCpu() >= 0
                ? tr("CPU %1 of the busiest thread").arg(c.focusCpu())
                : tr("Highest CPU, no busiest thread");
            return tr("%1 · mean by load: %2 GHz · highest: %3 GHz")
                .arg(where, number(c.loadMeanClock() / 1000, 2), number(c.last().clockMax / 1000, 2));
        };
        card->chart()->setRange(0, 0, tr("GHz"), true);
        m_valueUpdaters.push_back([this, card, gpuClock, cpu]() {
            if (gpuClock) {
                const double ghz = gpuValue(GpuQuantity::Clock);
                card->setValue(number(smooth("gpuclock", ghz, m_sampleNs), 2), tr("GHz"));
            }
            if (cpu) {
                const QString value = number(smooth("cpuclock-ghz", m_recorder->cpu().focusClock() / 1000, m_sampleNs), 2);
                if (gpuClock)
                    card->setSecondValue(value, tr("GHz"));
                else
                    card->setValue(value, tr("GHz"));
            }
        });
    }

    const bool gpuTemp = hasGpu(GpuQuantity::Temp);
    if (gpuTemp || m_recorder->cpu().sensors().hasTemperature()) {
        const bool gpu = gpuTemp;
        const bool cpu = m_recorder->cpu().sensors().hasTemperature();
        const QString cpuTemps = QString::fromStdString(m_recorder->cpu().sensors().temperatureSource());
        auto *card = addCard(tr("Temperature"),
                             !gpu ? tr("CPU: %1").arg(cpuTemps)
                             : cpu ? tr("GPU: %1 · CPU: %2").arg(gpuSource, cpuTemps)
                                   : gpuSource,
                             gpu ? Category::GpuTemp : Category::CpuTemp);
        if (gpu) {
            setAverageSource(card, {bind(card, GpuQuantity::Temp, Category::GpuTemp)}, tr("°C"), 0, false);
        } else {
            card->chart()->addSeries({m_recorder->cpu().packageTemp(), Category::CpuTemp, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_recorder->cpu().packageTemp()}, tr("°C"), 0, false);
            card->setToolTip(tr("CPU package temperature (%1)").arg(cpuTemps));
        }
        // The CPU package second, the GPU memory (if any) then third.
        if (gpu && cpu) {
            card->chart()->addSeries({m_recorder->cpu().packageTemp(), Category::CpuTemp, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_recorder->cpu().packageTemp();
            card->setSeriesKeys(tr("GPU"), tr("GPU temperature"), tr("CPU"), Category::CpuTemp,
                                tr("CPU package temperature (%1)").arg(cpuTemps));
        }
        const bool mem = gpu && hasGpu(GpuQuantity::MemTemp);
        if (mem) {
            SeriesStore *store = bind(card, GpuQuantity::MemTemp, Category::MemTemp);
            if (cpu) {
                card->setThirdKey(tr("Memory"), Category::MemTemp, tr("Memory temperature"));
            } else {
                m_averages.back().second = store;
                card->setSeriesKeys(tr("GPU"), tr("GPU temperature"), tr("Memory"),
                                    Category::MemTemp, tr("Memory temperature"));
            }
        }
        // The hottest spot of the die in the GPU value's tooltip.
        if (gpu && hasGpu(GpuQuantity::HotspotTemp)) {
            m_averages.back().extra = [this](int value) {
                return value == 0 ? tr("Hotspot: %1 °C").arg(number(gpuValue(GpuQuantity::HotspotTemp), 0)) : QString();
            };
        }
        card->chart()->setRange(20, 100, tr("°C"));
        m_valueUpdaters.push_back([this, card, gpuTemp, mem, cpu]() {
            const double cpuTemp = cpu ? smooth("cputemp", m_recorder->cpu().last().packageTemp, m_sampleNs) : NAN;
            if (!gpuTemp) {
                card->setValue(number(cpuTemp, 1), tr("°C"));
                return;
            }
            // Millidegrees with steps of 1/32 °C here: one decimal.
            card->setValue(number(smooth("gputemp", gpuValue(GpuQuantity::Temp), m_sampleNs), 1), tr("°C"));
            const double memory = mem ? smooth("memtemp", gpuValue(GpuQuantity::MemTemp), m_sampleNs) : NAN;
            if (cpu) {
                card->setSecondValue(number(cpuTemp, 1), tr("°C"));
                if (mem)
                    card->setThirdValue(number(memory, 1), tr("°C"));
            } else if (mem) {
                card->setSecondValue(number(memory, 1), tr("°C"));
            }
        });
    }

    {
        // The CPU's busy share second, the GPU's memory controller third;
        // /proc/stat is always there, so the card is too.
        const bool gpuBusy = hasGpu(GpuQuantity::Busy);
        const bool gpu = gpuBusy;
        auto *card = addCard(tr("Utilization"), gpu ? tr("GPU: %1 · CPU: /proc/stat").arg(gpuSource) : tr("CPU: /proc/stat"),
                             gpu ? Category::GpuBusy : Category::CpuBusy);
        if (gpu) {
            setAverageSource(card, {bind(card, GpuQuantity::Busy, Category::GpuBusy)}, tr("%"), 0, false);
            card->chart()->addSeries({m_recorder->cpu().busyStore(), Category::CpuBusy, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_recorder->cpu().busyStore();
            card->setSeriesKeys(tr("GPU"),
                                intel ? tr("GPU awake: the share of time out of RC6, not the engines' busy time")
                                      : tr("GPU busy"),
                                tr("CPU"), Category::CpuBusy,
                                tr("CPU busy, all cores (/proc/stat)"));
        } else {
            card->chart()->addSeries({m_recorder->cpu().busyStore(), Category::CpuBusy, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_recorder->cpu().busyStore()}, tr("%"), 0, false);
            card->setToolTip(tr("CPU busy, all cores (/proc/stat)"));
        }
        const bool mem = gpu && hasGpu(GpuQuantity::MemBusy);
        if (mem) {
            bind(card, GpuQuantity::MemBusy, Category::MemBusy);
            card->setThirdKey(tr("Mem ctrl"), Category::MemBusy, tr("Memory controller busy, not VRAM usage"));
        }
        // Intel: the render engine's busy time third, beside the time
        // the GPU was awake.
        const bool render = gpu && !mem && hasGpu(GpuQuantity::EngineRender);
        if (render) {
            bind(card, GpuQuantity::EngineRender, Category::MemBusy);
            QString tip = tr("Render engine busy for your processes (fdinfo): 3D, compute and compositing");
            if (const QString without = uncountedClients(); !without.isEmpty())
                tip += QLatin1Char('\n')
                       + wrapText(tr("Without %1: the kernel lets only root read what the GPU does for a program "
                                     "with file capabilities, so the true share is higher.").arg(without));
            card->setThirdKey(tr("Render"), Category::MemBusy, tip);
        }
        card->chart()->setRange(0, 100, tr("%"));
        m_valueUpdaters.push_back([this, card, gpuBusy, mem, render]() {
            const QString cpuValue = number(smooth("cpubusy", m_recorder->cpu().busy(), m_sampleNs), 1);
            if (!gpuBusy) {
                card->setValue(cpuValue, tr("%"));
                return;
            }
            card->setValue(number(smooth("gpubusy", gpuValue(GpuQuantity::Busy), m_sampleNs), 1), tr("%"));
            card->setSecondValue(cpuValue, tr("%"));
            if (mem)
                card->setThirdValue(number(smooth("membusy", gpuValue(GpuQuantity::MemBusy), m_sampleNs), 1), tr("%"));
            else if (render) {
                card->setThirdValue(number(smooth("render", gpuValue(GpuQuantity::EngineRender), m_sampleNs), 1), tr("%"));
                const QString without = uncountedClients();
                card->setValueNote(2, without.isEmpty() ? QString() : tr("without %1").arg(without));
            }
        });
    }

    // Video: the video engines' busy time, decoding and encoding first,
    // post-processing second. The card shows only while one of them
    // works and for half a minute after, as the Frames card.
    if (hasGpu(GpuQuantity::EngineVideo)) {
        auto *card = m_videoCard = addCard(tr("Video"), tr("%1: fdinfo").arg(gpuSource), Category::VideoDecode);
        setAverageSource(card, {bind(card, GpuQuantity::EngineVideo, Category::VideoDecode)}, tr("%"), 0, false);
        const bool enhance = hasGpu(GpuQuantity::EngineVideoEnhance);
        const QString videoTip =
            m_gpuDevice.driver == "amdgpu"
                ? tr("Video codec (VCN) busy, decoding and encoding in hardware: from vcn_busy_percent for all "
                     "processes where the kernel has it, else from the fdinfo of your processes")
                : tr("Video engine busy for your processes (fdinfo): decoding and encoding in hardware");
        if (enhance) {
            m_averages.back().second = bind(card, GpuQuantity::EngineVideoEnhance, Category::VideoEncode);
            card->setSeriesKeys(tr("Video"), videoTip, tr("Enhance"), Category::VideoEncode,
                                tr("Video enhancement engine busy: deinterlacing, denoising, colour conversion "
                                   "and scaling of video"));
        } else {
            card->setToolTip(videoTip);
        }
        card->chart()->setRange(0, 100, tr("%"));
        card->setVisible(false);
        m_valueUpdaters.push_back([this, card, enhance]() {
            const double video = gpuValue(GpuQuantity::EngineVideo);
            const double post = enhance ? gpuValue(GpuQuantity::EngineVideoEnhance) : NAN;
            card->setValue(number(smooth("video", video, m_sampleNs), 1), tr("%"));
            if (enhance)
                card->setSecondValue(number(smooth("enhance", post, m_sampleNs), 1), tr("%"));
            showWhileActive(m_videoCard, m_videoSeenNs, video > 0 || post > 0, m_sampleNs);
            updateVideoClients();
        });
    }

#ifdef GPUWATCH_PIPEWIRE
    // Audio: PipeWire's graph, system-wide as the CPU: the used reserve
    // of the busiest driver, the peak of the last 10 s as the value, the
    // xruns of the last minute under it. Shows while a driver cycles and
    // for half a minute after, as Video.
    {
        AudioChannel &pw = m_recorder->audio();
        auto *card = m_audioCard = addCard(tr("Audio"), tr("PipeWire profiler"), Category::Audio);
        card->chart()->addSeries({pw.reserve(), Category::Audio, ChartSeries::Kind::Gauge, false});
        setAverageSource(card, {pw.reserve()}, tr("%"), 1, false);
        card->setToolTip(tr("The share of the cycle the audio graph needed of the busiest PipeWire driver: from "
                            "the driver's signal until it and the nodes it drives finished, over the quantum. At "
                            "100 % the graph was late and the device's buffer ran empty (xrun). The value is the "
                            "peak of the last 10 s, the line under it the xruns of the last minute."));
        card->chart()->setRange(0, 0, tr("%"), true);
        card->setVisible(false);
        m_valueUpdaters.push_back([this, card]() {
            const AudioChannel &pw = m_recorder->audio();
            const int64_t now = pw.reserve()->newestNs();
            const SeriesStore::Stats peak = pw.reserve()->windowStats(now, kAverageWindow);
            card->setValue(number(peak.max, 1), tr("%"));
            const int64_t minute = 60 * int64_t(1000000000);
            const double xruns = pw.driverXruns()->rangeStats(now, minute, 0).sum
                                 + pw.followerXruns()->rangeStats(now, minute, 0).sum;
            card->setValueNote(0, tr("%1 xruns/min").arg(std::lround(xruns)));
            showWhileActive(m_audioCard, m_audioSeenNs, pw.running(), now);
            updateAudioNodes();
            syncXrunParts();
        });
    }
#endif

    // Memory: video memory used and RAM used (MemTotal - MemAvailable) on
    // one axis in GiB; the page cache and swap in the RAM's note. Without
    // video memory (no GPU, or one that shares the RAM) the RAM alone.
    {
        const bool used = hasGpu(GpuQuantity::VramUsed);
        const bool total = hasGpu(GpuQuantity::VramTotal);
        const bool gpu = used;
        m_ramSlot = gpu ? 1 : 0;
        auto *card = m_memoryCard = addCard(tr("Memory"), gpu ? tr("GPU: %1 · RAM: meminfo").arg(gpuSource) : tr("RAM: meminfo"),
                                            gpu ? Category::Vram : Category::Ram);
        const QString ramTip = tr("Memory used: MemTotal - MemAvailable, without the caches the kernel can drop. "
                                  "Below: the page cache (yellow while evicted pages come back fast, the cache is "
                                  "too small) and swap in use (yellow while it grows).");
        if (gpu) {
            m_vramStore = bind(card, GpuQuantity::VramUsed, Category::Vram);
            setAverageSource(card, {m_vramStore}, tr("GiB"), 1, false);
            card->chart()->addSeries({m_recorder->memory().used(), Category::Ram, ChartSeries::Kind::Gauge, false});
            m_averages.back().second = m_recorder->memory().used();
            if (total && m_gpuDevice.integrated && m_gpuDevice.driver == "amdgpu")
                card->setSeriesKeys(tr("GPU"),
                                    tr("Memory of the APU's GPU: its VRAM carveout and GTT together, GTT being RAM "
                                       "the GPU maps. Games fill the carveout and go on in GTT, so a full carveout "
                                       "is no shortage. GTT is part of the RAM used as well."),
                                    tr("RAM"), Category::Ram, ramTip);
            else if (total)
                card->setSeriesKeys(tr("VRAM"), tr("Video memory used"), tr("RAM"), Category::Ram, ramTip);
            else
                card->setSeriesKeys(tr("GPU"),
                                    tr("Memory of the GPU's clients: the resident pages of their buffers, summed "
                                       "over the clients (fdinfo of your own processes). It is part of the RAM "
                                       "used, not memory of the GPU's own. A buffer shared between clients "
                                       "counts for each, so this is an upper bound; a process the kernel lets "
                                       "only root read (KWin, with its file capability) is missing, as the note "
                                       "under the value says."),
                                    tr("RAM"), Category::Ram, ramTip);
        } else {
            card->chart()->addSeries({m_recorder->memory().used(), Category::Ram, ChartSeries::Kind::Gauge, false});
            setAverageSource(card, {m_recorder->memory().used()}, tr("GiB"), 1, false);
            card->setToolTip(ramTip);
        }
        card->chart()->setRange(0, 0, tr("GiB"), true);
        m_valueUpdaters.push_back([this, card, used, total]() {
            const double t = total ? gpuValue(GpuQuantity::VramTotal) : NAN;
            const double top = std::max(std::isnan(t) ? 0.0 : t, std::isnan(m_recorder->memory().info().total) ? 0.0 : m_recorder->memory().info().total);
            if (top > 0)
                card->chart()->setRange(0, top, tr("GiB"));
            if (!used)
                return;
            card->setValue(number(smooth("vram", gpuValue(GpuQuantity::VramUsed), m_sampleNs), 1), tr("GiB"));
            const QString without = total ? QString() : uncountedClients();
            card->setValueNote(0, !std::isnan(t)        ? tr("of %1").arg(number(t, 0))
                                  : without.isEmpty() ? QString()
                                                      : tr("without %1").arg(without));
        });
    }

    // Driver counters of the series: the sum of all counters per file.
    SensorCard *events = nullptr;
    const std::pair<const char *, Category> files[] = {{"vram_pressure", Category::VramPressure},
                                                       {"fix_hits", Category::FixHits}};
    for (const auto &counter : m_recorder->counters().counters()) {
        CounterSource src;
        src.counter = counter.get();
        src.name = QString::fromStdString(counter->name);
        Category category = Category::VramPressure;
        for (const auto &[file, color] : files) {
            if (counter->name == file)
                category = color;
        }
        if (!events)
            events = addCard(tr("Driver events"), QStringLiteral("procfs"), Category::VramPressure);
        src.card = events;
        events->chart()->addSeries({&counter->store, category, ChartSeries::Kind::Counter, false});
        m_counters.push_back(std::move(src));
    }
    if (events) {
        std::vector<const SeriesStore *> stores;
        for (const auto &src : m_counters)
            stores.push_back(&src.counter->store);
        setAverageSource(events, stores, tr("/s"), 1, true);
        if (m_counters.size() > 1)
            events->setSeriesKeys(m_counters[0].name, tr("Events of the last 10 s"), m_counters[1].name,
                                  Category::FixHits, tr("Events of the last 10 s"));
    }
}

void GpuView::setAverageSource(SensorCard *card, std::vector<const SeriesStore *> stores,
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

double GpuView::smooth(const char *key, double value, int64_t t_ns)
{
    return m_ema[key].update(t_ns, value);
}

void GpuView::updateAverages(int64_t now)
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

void GpuView::sample(int64_t now)
{
    m_sampleNs = now;
    sampleCpu(now);
    sampleSystemFans(now);
    // The GPU's fans without NVML (amdgpu): with every sample.
    if (m_channel->nvmlStatus() != GpuChannel::NvmlStatus::Ok)
        showGpuFans(m_channel->fanPercent(), now);
    sampleMemory(now);
    // Also without the GPU: the cards then show the CPU and the RAM.
    for (const auto &update : m_valueUpdaters)
        update();

    sampleFrames(now);
    sampleVramMap(now);
    if (const SeriesStore *gpu = gpuPowerStore())
        m_gpuEnergy.sample(*gpu);
    if (const SeriesStore *cpu = cpuPowerStore())
        m_cpuEnergy.sample(*cpu);
    if (m_energyCard)
        m_energyPerFrame.sample(now, kSampleMs * int64_t(1000000), m_frameRecorder->fps(), gpuPowerStore(), cpuPowerStore());
    refreshLeds(now);
    if (m_frames)
        updateAlarms(now);
    updateAverages(now);
    if (DetailView *d = detailOn(m_pages->currentIndex()))
        d->refreshLive(now);
    updateDriverEvents(now);
    if (!m_counters.empty()) {
        // Events of the last 10 s, per source: a figure per bar series.
        SensorCard *card = m_counters.front().card;
        for (size_t i = 0; i < m_counters.size() && i < 2; ++i) {
            double recent = 0;
            const auto &t0 = m_counters[i].counter->store.tier(0);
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

void GpuView::redraw()
{
    if (m_paused || !m_active)
        return;
    const int64_t now = monotonicNs();
    for (auto *card : m_cards)
        card->chart()->setNow(now);
    if (m_cpuCard)
        m_cpuCard->chart()->setNow(now);
    if (m_fpsCard)
        m_fpsCard->chart()->setNow(now);
    if (m_energyCard)
        m_energyCard->chart()->setNow(now);
    if (m_framesPageCard)
        m_framesPageCard->chart()->setNow(now);
    if (m_vramMapCard)
        m_vramMapCard->chart()->setNow(now);
    for (SensorCard *card : {m_cpuPageCard, m_cpuPowerCard, m_cpuCoreCard, m_cpuMeanCard}) {
        if (card)
            card->chart()->setNow(now);
    }
    for (SensorCard *card : m_memoryRefCards)
        card->chart()->setNow(now);
    if (m_tempsRefCard)
        m_tempsRefCard->chart()->setNow(now);
    for (SensorCard *card : m_coolingCards)
        card->chart()->setNow(now);
    for (SensorCard *card : {m_gpuShareCard, m_waitCard}) {
        if (card)
            card->chart()->setNow(now);
    }
    if (m_verdictStrip && m_pages->currentIndex() == bottleneckPage())
        m_verdictStrip->update();
}

int GpuView::redrawRate() const
{
    for (QAction *a : m_rateActions->actions()) {
        if (a->isChecked())
            return a->data().toInt();
    }
    return 4;
}

void GpuView::setActive(bool active)
{
    m_active = active;
    if (!active)
        return;
    // The choice shows this view's GPU again.
    if (m_gpuChoice) {
        const int index = m_gpuChoice->findData(QString::fromStdString(m_gpuDevice.pci));
        if (index >= 0)
            m_gpuChoice->setCurrentIndex(index);
    }
    showPage(m_pages->currentIndex());
    redraw();
    updateStatus();
    // The columns for the width it has once shown: hidden, it got no
    // resize events, and its scroll area's viewport has an old size.
    if (m_detailsBuilt)
        QTimer::singleShot(0, this, [this]() { relayoutGrid(); });
}

void GpuView::takeOver(const GpuView &from)
{
    if (const int hz = from.redrawRate(); hz != redrawRate())
        setRedrawRate(hz);
    m_smoothButton->setChecked(from.m_smoothButton->isChecked());
    if (m_showAverage != from.m_showAverage)
        setShowAverage(from.m_showAverage);
    m_pause->setChecked(from.m_pause->isChecked());
    {
        // The window is kept above already.
        const QSignalBlocker block(m_pin);
        m_pin->setChecked(from.m_pin->isChecked());
    }
    updatePinButton();
    followScheme(int(from.m_scheme));
    if (m_ornament != from.m_ornament)
        setOrnament(from.m_ornament);
    // The other GPU's ornament and line fade into this one's.
    if (m_ornament && !from.m_ornamentScaled.isNull() && from.m_vendorColor != m_vendorColor) {
        m_fadeFrom = from.m_ornamentScaled;
        m_fadeFromColor = from.m_vendorColor;
        m_fadeFromAccent = from.m_vendorAccent;
        m_fadeStart = monotonicNs();
        if (!m_fadeTimer) {
            m_fadeTimer = new QTimer(this);
            m_fadeTimer->setInterval(16);
            connect(m_fadeTimer, &QTimer::timeout, this, [this]() {
                // The corner and the line under the header, the last time
                // also where the other ornament reached past this one.
                const int line = m_header->geometry().bottom();
                update(QRect(0, line - 2, width(), 5));
                const QSizeF from = m_fadeFrom.isNull() ? QSizeF() : m_fadeFrom.deviceIndependentSize();
                const QSizeF to = m_ornamentScaled.deviceIndependentSize();
                const int w = int(std::ceil(std::max(from.width(), to.width())));
                update(QRect(width() - w, 0, w, int(std::ceil(std::max(from.height(), to.height())))));
                if (crossfade() >= 1) {
                    m_fadeTimer->stop();
                    m_fadeFrom = QPixmap();
                }
            });
        }
        m_fadeTimer->start();
    }
    if (m_sidebarMode != from.m_sidebarMode) {
        m_sidebarMode = from.m_sidebarMode;
        applySidebarMode();
    }
    const int page = pageNamed(from.pageName(from.m_pages->currentIndex()));
    if (page >= 0 && page != m_pages->currentIndex())
        showPage(page);
}

void GpuView::followScheme(int scheme)
{
    m_scheme = ColorScheme(scheme);
    if (m_themeButton)
        updateThemeButton();
}

QString GpuView::pageName(int page) const
{
    if (page == 0)
        return tr("Overview");
    if (page == m_settingsPage)
        return tr("Settings");
    if (m_detailsBuilt && page == bottleneckPage())
        return tr("Bottleneck");
    if (DetailView *d = detailOn(page))
        return d->card()->title();
    return QString();
}

int GpuView::pageNamed(const QString &name) const
{
    for (int page = 0; page < m_pages->count(); ++page) {
        if (!name.isEmpty() && pageName(page) == name)
            return page;
    }
    return -1;
}

void GpuView::setRedrawRate(int hz)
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

void GpuView::updateStatus()
{
    using State = StatusSources::State;
    std::vector<StatusSources::Source> sources;
    const GpuSensors *gpu = gpuSensors();
    sources.push_back({gpu ? QString::fromStdString(gpu->source()) : QStringLiteral("hwmon"),
                       gpu ? State::Ok : State::Missing,
                       gpu ? QString::fromStdString(gpu->dir()) : m_gpuProblem, QString()});
    // A counter file was readable at the start, or it has no LED at all.
    for (const auto &src : m_counters)
        sources.push_back({src.name, src.counter->ok ? State::Ok : State::Failing,
                           QString::fromStdString(src.counter->path), QString()});
    sources.push_back({QStringLiteral("NVML"),
                       m_channel->nvmlStatus() == GpuChannel::NvmlStatus::Ok ? State::Ok : State::Missing,
                       QString::fromStdString(m_channel->nvmlInfo()), QString()});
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
    if (m_recorder->cpu().sensors().hasPowerZone() && !m_recorder->cpu().sensors().hasPower())
        sources.push_back({tr("RAPL"), State::Disabled, wrapText(raplHint()), QStringLiteral("power")});
    m_sources->setSources(sources);
    updateLayerStatus();

    if (!m_gpuDevice.pciDir.empty()) {
        const PciLink &link = m_channel->link();
        m_badges->setValue(m_linkBadge,
                           m_channel->hasLink() ? tr("Gen%1 x%2").arg(link.gen).arg(link.width) : QString(),
                           tr("PCIe link, current; maximum Gen%1 x%2").arg(link.maxGen).arg(link.maxWidth));
    }
    // Badges appear and change with the first readings.
    updateMinimumWidth();

    if (DetailView *d = detailOn(m_pages->currentIndex()))
        d->refresh(monotonicNs());

    const int64_t cpu = cpuNs(), wall = monotonicNs();
    if (m_lastWallNs) {
        double share = 100.0 * double(cpu - m_lastCpuNs) / double(wall - m_lastWallNs);
        m_selfShare = share;
        updateSelfText();
    }
    m_lastCpuNs = cpu;
    m_lastWallNs = wall;
}

void GpuView::buildFrames()
{
    // After all other cards: it shows only while a client presents.
    m_framesCard = addCard(tr("Frames"), tr("Vulkan layer"), Category::Fps);
    m_framesCard->chart()->setShowAverage(m_showAverage);
    m_fpsView = &m_frameRecorder->fps();
    m_frameTimeView = &m_frameRecorder->frameTime();
    m_busiestView = &m_frameRecorder->busiest();
    m_gpuView = &m_frameRecorder->gpuTime();
    m_processCpuView = &m_frameRecorder->processCpu();
    m_framesCard->chart()->addSeries({m_fpsView, Category::Fps, ChartSeries::Kind::Gauge, false});
    m_framesCard->chart()->addSeries({m_frameTimeView, Category::FrameTime, ChartSeries::Kind::Gauge, true});
    // From zero: a steady 60 fps is a flat line, not jitter blown up.
    m_framesCard->chart()->setRange(0, 0, tr("fps"), true);
    m_framesCard->chart()->setRightRange(0, 0, tr("ms"), true);
    m_framesCard->reserveValueWidth(QStringLiteral("9999.9"));
    m_framesCard->setSeriesKeys(tr("FPS"), tr("Frames per second"), tr("Frame time"), Category::FrameTime,
                                tr("Time between presents: the band spans the fastest to the "
                                   "slowest frame, so single slow frames show"));
    m_framesCard->setVisible(false);

    // The reference chart of the Frames page; never on the overview.
    m_cpuCard = new SensorCard(tr("Busiest thread"), tr("procfs"), Category::BusiestThread, this);
    m_cpuCard->hide();
    m_cpuCard->chart()->addSeries({m_busiestView, Category::BusiestThread, ChartSeries::Kind::Gauge, false});
    m_cpuCard->chart()->setRange(0, 0, tr("%"), true);
    m_fpsCard = new SensorCard(tr("FPS"), tr("Vulkan layer"), Category::Fps, this);
    m_fpsCard->hide();
    m_fpsCard->chart()->addSeries({m_fpsView, Category::Fps, ChartSeries::Kind::Gauge, false});
    m_fpsCard->chart()->setRange(0, 0, tr("fps"), true);
    // Joules per frame: the GPU in the power's colour, the CPU in its
    // colour on the Power card, the sum in green.
    if (gpuPowerStore() || cpuPowerStore()) {
        m_energyCard = new SensorCard(tr("Energy per frame"), tr("power over frames"), gpuPowerStore() ? Category::GpuPower : Category::CpuPower, this);
        m_energyCard->hide();
        if (gpuPowerStore())
            m_energyCard->chart()->addSeries({&m_energyPerFrame.gpu(), Category::GpuPower, ChartSeries::Kind::Gauge, false});
        if (cpuPowerStore())
            m_energyCard->chart()->addSeries({&m_energyPerFrame.cpu(), Category::CpuPower, ChartSeries::Kind::Gauge, false});
        if (gpuPowerStore() && cpuPowerStore())
            m_energyCard->chart()->addSeries({&m_energyPerFrame.sum(), Category::EnergySum, ChartSeries::Kind::Gauge, false});
        m_energyCard->chart()->setRange(0, 0, tr("J"), true);
    }

    // The Frames page: frame time and the GPU's share of it on one axis.
    m_framesPageCard = new SensorCard(tr("Frames"), tr("Vulkan layer"), Category::FrameTime, this);
    m_framesPageCard->hide();
    m_framesPageCard->chart()->setShowAverage(m_showAverage);
    m_framesPageCard->chart()->addSeries({m_frameTimeView, Category::FrameTime, ChartSeries::Kind::Gauge, false});
    m_framesPageCard->chart()->addSeries({m_gpuView, Category::GpuBusy, ChartSeries::Kind::Gauge, false});
    m_framesPageCard->chart()->setRange(0, 0, tr("ms"), true);
    m_framesPageCard->reserveValueWidth(QStringLiteral("9999.9"));
    m_framesPageCard->setSeriesKeys(tr("Frame time"),
                                    tr("Time between presents: the band spans the fastest to the "
                                       "slowest frame, so single slow frames show"),
                                    tr("GPU time"), Category::GpuBusy,
                                    tr("GPU busy time per frame, measured by the gpuwatch layer"));
    // The time axis linear or, by default, logarithmic from 1 ms, with
    // lines at the frame times of 120, 60 and 30 fps, 100 ms and 1 s: a
    // stall of a second leaves the usual frames readable.
    QHBoxLayout *framesModes = modeBox(m_framesPageCard);
    addModeButtons(framesModes, this, QStringLiteral("frames/timeScale"),
                   {{tr("Linear"), tr("Frame time and GPU time on a linear axis from 0")},
                    {tr("Log"), tr("Frame time and GPU time on a logarithmic axis from 1 ms, with lines at "
                                   "8.3, 16.7 and 33.3 ms (120, 60 and 30 fps), 100 ms and 1 s; shorter times lie "
                                   "on the bottom")}},
                   1, [this](int id) {
                       if (id)
                           m_framesPageCard->chart()->setLogScale(1.0, 50.0, {8.3, 16.7, 33.3, 100.0, 1000.0});
                       else
                           m_framesPageCard->chart()->setLogScale(0);
                   });
    m_framesPageCard->addHeaderWidget(framesModes->parentWidget());
}

void GpuView::clientChanged()
{
    m_selection = m_frameRecorder->selection();
    // The shown figures of the other client don't glide into this one's,
    // and the Bottleneck page shows this one once, also before it presents.
    for (auto it = m_ema.begin(); it != m_ema.end();) {
        const std::string &key = it->first;
        const bool client = key == "fps" || key == "frametime" || key == "gputime" || key.rfind("kpi-", 0) == 0
                            || key.rfind("bn-", 0) == 0;
        it = client ? m_ema.erase(it) : std::next(it);
    }
    m_bottleneckRefresh.invalidate();
}

void GpuView::freezeFrames(int64_t at)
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

const FrameClient *GpuView::selectedClient() const
{
    return m_frameRecorder->selected();
}

void GpuView::selectClient(const FrameClient *client)
{
    m_frameRecorder->select(client);
    updateClients();
    sampleFrames(monotonicNs());
}

void GpuView::updateClients()
{
    const auto &clients = m_frames->clients();
    const FrameClient *selected = selectedClient();
    if (m_selection != m_frameRecorder->selection())
        clientChanged();

    if (m_framesCard) {
        // The Frames card counts for the columns while it shows.
        const bool frames = m_frames->activeCount() > 0;
        if (frames != !m_framesCard->isHidden()) {
            m_framesCard->setVisible(frames);
            if (m_detailsBuilt)
                relayoutGrid();
        }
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
        QString tip = tr("Application: the Vulkan applications that presented with the gpuwatch layer");
        if (selected && !selected->swapchainText().empty())
            tip += QLatin1Char('\n') + tr("Swapchain: %1").arg(QString::fromStdString(selected->swapchainText()));
        if (selected && !selected->ended)
            tip += QLatin1Char('\n') + outputText(*selected);
        box->setToolTip(tip);
    }
    m_framesStack->setCurrentIndex(items.isEmpty() ? 0 : 1);
    if (items.isEmpty())
        updateNotes();
    if (m_bottleneckStack)
        m_bottleneckStack->setCurrentIndex(items.isEmpty() ? 0 : 1);
    if (!m_kpis.empty())
        m_kpis.front()->parentWidget()->setVisible(!items.isEmpty());
}

void GpuView::sampleFrames(int64_t now)
{
    if (!m_fpsView)
        return;
    if (m_selection != m_frameRecorder->selection())
        clientChanged();
    const FrameClient *c = selectedClient();
    // A client that ended: its pages hold their last picture, at the time
    // of its last frame; the other pages go on.
    const int64_t frozen = m_frameRecorder->endedAt();
    freezeFrames(frozen);
    // The run ended: the thread table turns to its last state once.
    if (frozen && !m_framesFrozen)
        m_bottleneckRefresh.invalidate();
    m_framesFrozen = frozen != 0;
    if (frozen) {
        // Chosen after it ended: the Bottleneck page draws it once, or it
        // keeps the previous client's verdict and threads.
        if (m_bottleneckRefresh.pending())
            updateBottleneck(c, frozen);
        updateOptimize(c, frozen);
        for (ClickBadge *badge : m_badgeWidgets)
            badge->setValue(QString(), QString());
        m_framesCard->setValue(QStringLiteral("–"), tr("fps"));
        m_framesCard->setSecondValue(QStringLiteral("–"), tr("ms"));
        m_framesPageCard->setValue(QStringLiteral("–"), tr("ms"));
        m_framesPageCard->setSecondValue(QStringLiteral("–"), tr("ms"));
        if (m_framesDetail && detailOn(m_pages->currentIndex()) == m_framesDetail)
            updateKpis(c, frozen);
        return;
    }
    updateBottleneck(c, now);
    updateOptimize(c, now);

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

    if (m_framesDetail && detailOn(m_pages->currentIndex()) == m_framesDetail)
        updateKpis(c, now);
}

void GpuView::updateKpis(const FrameClient *c, int64_t now)
{
    const FrameClient::Stats s = c ? c->stats(now) : FrameClient::Stats();
    auto fps = [](double v) { return std::isnan(v) ? QStringLiteral("–") : number(v); };
    auto tenSeconds = [&](double v, const QString &unit) {
        return tr("10 s: %1 %2").arg(fps(v), unit);
    };
    const double mean = m_fpsView->recentMean(now, 60'000'000'000LL);
    m_kpis[Low1]->setValue(fps(s.low1_60s), tr("fps"), tenSeconds(s.low1_10s, tr("fps")));
    m_kpis[Low1]->setWarning(now, !std::isnan(mean) && s.low1_60s < 0.5 * mean);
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
    m_kpis[Busiest]->setValue(m_frameRecorder->cpu().ok ? number(smooth("kpi-busiest", m_frameRecorder->cpu().busiest, now), 1)
                                       : QStringLiteral("–"),
                              tr("%"),
                              m_frameRecorder->cpu().ok ? QString::fromStdString(m_frameRecorder->cpu().busiestName) : QString());
    m_kpis[Busiest]->setWarning(now, m_frameRecorder->cpu().ok && m_frameRecorder->cpu().busiest > 90);
    m_kpis[ProcessCpu]->setValue(m_frameRecorder->cpu().ok ? number(smooth("kpi-process", m_frameRecorder->cpu().process, now), 2)
                                          : QStringLiteral("–"),
                                 tr("cores"), tr("all threads"));
    m_kpis[Waiting]->setValue(std::isnan(s.acquire10s) ? QStringLiteral("–")
                                                       : number(s.acquire10s, 1),
                              tr("ms"), tr("per frame, 10 s"));
}

const SeriesStore *GpuView::gpuClockStore() const
{
    for (const auto &a : m_averages) {
        if (a.card->title() == tr("Clocks"))
            return a.stores.front();
    }
    return nullptr;
}

void GpuView::updateNotes()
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

QString GpuView::outputText(const FrameClient &client) const
{
    const display::Snapshot outputs = m_recorder->display().latest();
    const display::Match m = display::match(outputs, client.width, client.height, client.pid);
    if (display::undecided(outputs, m))
        WindowOutputs::of(m_recorder->display())->ask(client.pid);
    if (m.index < 0)
        return tr("Output: unknown (%1)").arg(QString::fromStdString(m.reason));
    return tr("Output: %1 (%2)")
        .arg(QString::fromStdString(display::describe(outputs, m)), QString::fromStdString(m.reason));
}

QComboBox *GpuView::newClientBox(QWidget *parent)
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
        selectClient(clients[size_t(index)].get());
    });
    m_clientBoxes.push_back(box);
    return box;
}

void GpuView::buildBottleneckPage()
{
    m_gpuShareView = &m_frameRecorder->gpuShare();
    m_waitShareView = &m_frameRecorder->waitShare();
    m_delayView = &m_frameRecorder->delay();
    m_stallView = &m_frameRecorder->stall();
    for (int v = 0; v < FrameRecorder::kVerdicts; ++v)
        m_verdictViews[v] = &m_frameRecorder->verdict(v);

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
    // Xruns of PipeWire in the last 10 s: a note beside the verdict, not
    // one of its own, in the bar so it moves nothing when it comes.
    m_xrunNote = new QLabel(m_bottleneckPage);
    m_xrunNote->hide();
    bar->addSpacing(12);
    bar->addWidget(m_xrunNote);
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
                                    Category::GpuBusy, content);
    m_gpuShareCard->chart()->addSeries({m_gpuShareView, Category::GpuBusy, ChartSeries::Kind::Gauge, false});
    m_gpuShareCard->chart()->addSeries({m_busiestView, Category::BusiestThread, ChartSeries::Kind::Gauge, false});
    m_gpuShareCard->chart()->setRange(0, 100, tr("%"));
    m_gpuShareCard->chart()->setShowAverage(m_showAverage);
    m_gpuShareCard->setSeriesKeys(tr("GPU share"), tr("GPU time in % of the frame time"),
                                  tr("Busiest thread"), Category::BusiestThread,
                                  tr("The application's busiest thread, in % of one core"));
    m_gpuShareCard->reserveValueWidth(QStringLiteral("100.0"));
    using Row = StateStrip::Row;
    std::vector<Row> verdictRows = {{tr("Bottleneck"), m_verdictViews[0], Category::Fps, Row::Kind::Stack}};
    for (Row &row : vramRows(false))
        verdictRows.push_back(std::move(row));
    for (Row &row : commonStripRows())
        verdictRows.push_back(std::move(row));
    m_verdictStrip = new StateStrip(m_gpuShareCard->chart(), std::move(verdictRows), m_gpuShareCard);
    // Stacked bottom to top in a fixed order; older buckets show the
    // shares of the verdicts in their time.
    m_verdictStrip->setStack(0, {{tr("GPU"), m_verdictViews[1], Category::GpuBusy},
                                 {tr("CPU"), m_verdictViews[2], Category::BusiestThread},
                                 {tr("CPU · all cores"), m_verdictViews[6], Category::CpuBusy},
                                 {tr("CPU · other load"), m_verdictViews[3], Category::Pressure},
                                 {tr("I/O / memory stalls"), m_verdictViews[5], Category::Stalls},
                                 {tr("VSync / cap"), m_verdictViews[0], Category::Waiting},
                                 {tr("Unclear"), m_verdictViews[4], Category::Unclear}});

    static_cast<QVBoxLayout *>(m_gpuShareCard->layout())->addWidget(m_verdictStrip);

    m_waitCard = new SensorCard(tr("Waiting"),
                                tr("present wait in % of the frame time; run delay and I/O or memory "
                                   "stalls in % of the time"),
                                Category::Waiting, content);
    m_waitCard->setToolTip(tr("Purple: the share of time the application's tasks stalled on I/O or "
                              "memory (pressure stall information of its cgroup, or of the system "
                              "where the cgroup is out of sight)."));
    m_waitCard->chart()->addSeries({m_waitShareView, Category::Waiting, ChartSeries::Kind::Gauge, false});
    m_waitCard->chart()->addSeries({m_delayView, Category::Pressure, ChartSeries::Kind::Gauge, false});
    // Third, without a key: I/O and memory stalls, explained in the source
    // line and the tooltip.
    m_waitCard->chart()->addSeries({m_stallView, Category::Stalls, ChartSeries::Kind::Gauge, false});
    m_waitCard->chart()->setRange(0, 100, tr("%"));
    m_waitCard->chart()->setShowAverage(m_showAverage);
    m_waitCard->setSeriesKeys(tr("Present wait"),
                              tr("Acquire, present and fence waits of the presenting thread"),
                              tr("Run delay"), Category::Pressure,
                              tr("Time the busiest thread was ready but waited for a core"));
    m_waitCard->setThirdKey(tr("I/O / memory stalls"), Category::Stalls,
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
    // Dragging marks a range, summarized as on the detail pages.
    crosshair->enableRanges({tr("Bottleneck"),
                             m_gpuShareCard->chart(),
                             {{tr("GPU share"), m_gpuShareView, tr("%"), 1, false, 1.0, tr("GPU and CPU")},
                              {tr("Busiest thread"), m_busiestView, tr("%"), 1, false, 1.0, tr("GPU and CPU")},
                              {tr("Present wait"), m_waitShareView, tr("%"), 1, false, 1.0, tr("Waiting")},
                              {tr("Run delay"), m_delayView, tr("%"), 1, false, 1.0, tr("Waiting")},
                              {tr("I/O / memory stalls"), m_stallView, tr("%"), 1, false, 1.0, tr("Waiting")}},
                             m_verdictStrip});

    // The busiest threads right now, in the style of the detail pages'
    // statistics, on the page under the cards.
    m_threadTable = new ProcessTable({tr("Thread"), tr("TID"), tr("Core"), tr("CPU (% of a core)"),
                                      tr("Busiest (% of 30 s)"), tr("Run delay (%)"), tr("Major faults (/s)"),
                                      tr("I/O wait (%)"), QString()},
                                     tr("The application's busiest threads, smoothed over 3 s. The thread that "
                                        "presents the frames is tinted blue; threads of the application that hold "
                                        "a core or wait for one show red.\n"
                                        "Busiest: the share of the last 30 s with frames in which the thread was "
                                        "the busiest of the application at 90 % of a core or more, so what "
                                        "limited; threads within 5 points of it share the time, overlays get "
                                        "none. The rest to 100 % is the time no thread held a core: one thread "
                                        "with most of it is where the frames wait, a share spread over several "
                                        "threads is a limit that moves between them."),
                                     content);
    m_threadTable->reserveRowTints();
    m_threadTable->setColumnAlignment(8, Qt::AlignLeft);    // the notes
    m_threadTable->setRows(std::vector<QStringList>(kTableRows));
    col->addWidget(m_threadTable);
    m_bottleneckStack->addWidget(content);
    layout->addWidget(m_bottleneckStack, 1);

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(m_bottleneckPage);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_bottleneckScroll = scroll;
    queuePage(tr("Bottleneck"), scroll, Category::Fps);

    // The badge on the overview's Frames card; both open this page.
    auto *cardBadge = new ClickBadge(tr("Bottleneck"), m_framesCard);
    m_framesCard->addTitleWidget(cardBadge);
    m_badgeWidgets.push_back(cardBadge);
    for (ClickBadge *b : m_badgeWidgets)
        b->onClick = [this]() { showPage(bottleneckPage()); };
}

void GpuView::updateBottleneck(const FrameClient *c, int64_t now)
{
    if (!m_gpuShareView)
        return;
    using namespace bottleneck;
    const FrameRecorder::Inputs &in = m_frameRecorder->inputs();
    const FrameClient::Window &w = in.window;
    const PressureSource::Share &ioC = in.ioCgroup, &memC = in.memoryCgroup, &ioS = in.ioSystem,
                                &memS = in.memorySystem, &cpuC = in.cpuCgroup, &cpuS = in.cpuSystem;
    const double systemCores = in.systemCores, faults = in.majorFaults;
    const bool cgroupSeen = in.cgroupSeen;
    const double stall = in.stall;
    // Without frames (the client paused, or ending) the page keeps its last
    // verdict, table and values rather than going blank.
    const bool presenting = c && c->presenting(now);
    const Result &verdict = m_frameRecorder->shownVerdict();
    const QString text = QString::fromStdString(label(verdict));
    // "cc1plus ×12 5.2 cores, firefox 1.1, kworker 0.3"
    QString otherLoad;
    if (verdict.verdict == Verdict::Contention) {
        QStringList names;
        for (const ::ProcessCpu::Group &g : m_frameRecorder->otherLoad()) {
            QString name = QString::fromStdString(g.name);
            if (g.processes > 1)
                name += QStringLiteral(" ×%1").arg(g.processes);
            names << (names.isEmpty() ? tr("%1 %2 cores") : tr("%1 %2")).arg(name, number(g.cores, 1));
        }
        otherLoad = names.join(QStringLiteral(", "));
    }

    // The tooltip: what the verdict rests on.
    QStringList tip;
    if (verdict.verdict != Verdict::None) {
        tip << tr("Bottleneck: %1").arg(text) << tr("Rule: %1").arg(QLatin1String(verdict.rule));
        if (!otherLoad.isEmpty())
            tip << tr("Busiest other processes: %1").arg(otherLoad);
        tip << tr("Frame time %1 ms, GPU time %2 ms (%3 %), waiting %4 ms per frame")
                   .arg(number(w.frameMs, 1), number(w.gpuMs, 2), number(100 * w.gpuShare),
                        number(w.blockedMs, 1));
        if (!std::isnan(in.gpuUtilization))
            tip << tr("GPU utilisation (driver): %1 %").arg(number(100 * in.gpuUtilization));
        if (!std::isnan(in.vramShare) || in.vramRefused >= 0)
            tip << (in.vramRefused < 0
                        ? tr("Video memory: %1 % used (full from 97 %)").arg(number(100 * in.vramShare))
                        : tr("Video memory: %1 % used; %2 allocations refused by the driver in the last 2 s")
                              .arg(number(100 * in.vramShare))
                              .arg(in.vramRefused));
        for (const auto &u : m_frameRecorder->cpu().top)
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
                   .arg(number(m_frameRecorder->cpu().ok ? m_frameRecorder->cpu().process : NAN, 1), number(systemCores, 1))
                   .arg(in.cores)
            << tr("Major page faults, all threads: %1/s; longest frame %2 × the median")
                   .arg(number(faults, 0), number(w.spike, 1));
        if (m_recorder->cpu().sensors().hasThrottle())
            tip << tr("CPU throttled for temperature: package %1 %, most throttled core %2 % of the time")
                       .arg(number(100 * m_recorder->cpu().last().packageThrottle, 0), number(100 * m_recorder->cpu().last().coreThrottle, 0));
        if (m_recorder->cpu().sensors().hasPower())
            tip << (m_recorder->cpu().last().powerLimited
                        ? tr("CPU package at its power limit: %1 W of %2 W")
                              .arg(number(m_recorder->cpu().last().power, 0), number(m_recorder->cpu().last().powerLimit, 0))
                        : tr("CPU package power: %1 W (limits %2 W long term, %3 W short term)")
                              .arg(number(m_recorder->cpu().last().power, 0), number(m_recorder->cpu().sensors().longTermLimit(), 0),
                                   number(m_recorder->cpu().sensors().shortTermLimit(), 0)));
        if (verdict.gpuUnattributed)
            tip << tr("The GPU's utilization and clock are the busiest GPU's: which GPU the "
                      "application renders on is not known, so the verdict is a guess.");
        else if (!verdict.certain)
            tip << (verdict.verdict == Verdict::Io
                        ? tr("The application's cgroup is out of sight: from the system's pressure, "
                             "a guess.")
                        : tr("No GPU time: the gpuwatch layer could not measure it, so the verdict is "
                             "a guess."));
    }
    const QString toolTip = tip.join(QLatin1Char('\n'));
    for (ClickBadge *b : m_badgeWidgets)
        b->setValue(text, toolTip.isEmpty() ? QString() : toolTip + tr("\nClick for the Bottleneck page."));

    // In a gap without frames: no verdict, and for how long; an ended run
    // is in none.
    if (in.gapNs && !(c && c->ended) && m_pages->currentIndex() == bottleneckPage()) {
        m_verdict->setText(tr("No frames"));
        m_verdictRule->setFullText(tr("for %1 s: loading, paused or hanging; no verdict")
                                       .arg(number(double(in.gapNs) / 1e9, 1)));
        m_verdictDot->hide();
        updateXrunNote();
        m_bottleneckCrosshair->refresh();
        return;
    }
    if (!m_bottleneckRefresh.due(m_pages->currentIndex() == bottleneckPage(), presenting, c))
        return;
    m_verdict->setText(text.isEmpty() ? tr("No frames") : text);
    const QString rule = verdict.verdict == Verdict::None
                             ? QString()
                             : otherLoad.isEmpty()
                                 ? tr("over the last second: %1").arg(QLatin1String(verdict.rule))
                                 : tr("%1 · over the last second: %2")
                                       .arg(otherLoad, QLatin1String(verdict.rule));
    // Elided to the room it has; the whole rule is in the tooltip.
    m_verdictRule->setFullText(rule);
    updateXrunNote();
    // The dot in the verdict's colour of the bar under the first chart.
    // By Verdict: None, Cap, Gpu, Cpu, Contention, Unclear, Io, CpuAll.
    static const Category colors[] = {Category::Unclear,       Category::Waiting,  Category::GpuBusy,
                                      Category::BusiestThread, Category::Pressure, Category::Unclear,
                                      Category::Stalls,        Category::CpuBusy};
    const Theme theme = Theme::fromPalette(palette());
    QPalette dot = m_verdictDot->palette();
    if (const QColor c = theme.color(colors[int(verdict.verdict)]); dot.color(QPalette::WindowText) != c) {
        dot.setColor(QPalette::WindowText, c);
        m_verdictDot->setPalette(dot);
    }
    m_verdictDot->setVisible(verdict.verdict != Verdict::None);
    QPalette muted = m_verdictRule->palette();
    if (const QColor c = Theme::fromPalette(palette()).muted; muted.color(QPalette::WindowText) != c) {
        muted.setColor(QPalette::WindowText, c);
        m_verdictRule->setPalette(muted);
    }
    m_verdict->setToolTip(toolTip);
    m_verdictRule->setToolTip(toolTip);
    m_bottleneckCrosshair->refresh();
    // Shown numbers smoothed over about a second, as on the other cards.
    auto shown = [&](const char *key, double v) { return number(smooth(key, v, now), 1); };
    m_gpuShareCard->setValue(shown("bn-gpu", 100 * w.gpuShare), tr("%"));
    m_gpuShareCard->setSecondValue(shown("bn-busiest", m_frameRecorder->cpu().ok ? m_frameRecorder->cpu().busiest : NAN), tr("%"));
    m_waitCard->setValue(shown("bn-wait", 100 * w.blockedMs / w.frameMs), tr("%"));
    m_waitCard->setSecondValue(shown("bn-delay", m_frameRecorder->cpu().ok ? m_frameRecorder->cpu().busiestDelay : NAN), tr("%"));
    m_waitCard->setThirdValue(shown("bn-stall", stall), tr("%"));
    const auto &rows = m_frameRecorder->ranking().rows();
    // Always kTableRows rows, empty ones under the threads, so the page
    // keeps its height.
    std::vector<QStringList> cells(kTableRows);
    // Blue, the colour of present waits: far in hue from the red of busy
    // threads, and light enough that red and normal text keep a contrast
    // of at least 4.5:1 on it (WCAG AA) in both schemes.
    QColor tint = theme.color(Category::Accent);
    tint.setAlphaF(theme.dark ? 0.2f : 0.12f);
    // An ended run: the threads it had at its end, muted.
    const bool ended = c && c->ended;
    for (size_t r = 0; r < kTableRows; ++r) {
        const bool have = r < rows.size();
        if (!have) {
            m_threadTable->setRowTint(r, QColor());
            m_threadTable->setRowColor(r, QColor());
            continue;
        }
        const auto *u = &rows[r];
        // The CPU it last ran on, P- or E-core on a hybrid CPU, and whether
        // that core was throttled for temperature in the last sample.
        QString core;
        bool coreThrottled = false;
        if (u->processor >= 0) {
            const auto type = m_recorder->cpu().sensors().coreType(u->processor);
            core = (type == CpuSensors::CoreType::Performance ? tr("P %1")
                    : type == CpuSensors::CoreType::Efficient ? tr("E %1")
                                                              : QStringLiteral("%1"))
                       .arg(u->processor);
            coreThrottled = !ended && size_t(u->processor) < m_recorder->cpu().last().cpuThrottled.size()
                            && m_recorder->cpu().last().cpuThrottled[size_t(u->processor)];
        }
        // The thread that presents the frames, tinted.
        const bool presents = c && c->presentTid() && u->tid == c->presentTid();
        QStringList notes;
        if (u->foreign)
            notes << tr("overlay, ignored");
        else if (presents)
            notes << tr("presents the frames");
        if (coreThrottled)
            notes << tr("core throttled");
        if (ended && r == 0)
            notes << tr("as the run ended");
        cells[r] = {QString::fromStdString(u->name), QString::number(u->tid), core, number(u->cpu, 1),
                    number(u->busiestShare, 0), number(u->delay, 1), number(u->majorFaults, 0), number(u->ioWait, 1),
                    notes.join(QStringLiteral(" · "))};
        m_threadTable->setRowTint(r, presents ? tint : QColor());
        if (ended) {
            m_threadGlow.erase(u->tid);
            m_threadTable->setRowColor(r, theme.muted);
            continue;
        }
        // A thread of the application that holds a core or waits for one
        // shows red, and fades back after.
        const bool hot = !u->foreign && (u->cpu >= bottleneck::kThreadBusy
                                         || u->delay >= bottleneck::kContentionDelay || coreThrottled);
        const double glow = m_threadGlow[u->tid].update(now, hot);
        if (glow <= 0) {
            m_threadTable->setRowColor(r, QColor());
            continue;
        }
        const QColor a = theme.text, red = theme.color(Category::Critical);
        const float t = float(glow);
        m_threadTable->setRowColor(r, QColor::fromRgbF(a.redF() + t * (red.redF() - a.redF()),
                                                       a.greenF() + t * (red.greenF() - a.greenF()),
                                                       a.blueF() + t * (red.blueF() - a.blueF())));
    }
    m_threadTable->setRows(cells);
    // Glows of threads that are gone.
    for (auto it = m_threadGlow.begin(); it != m_threadGlow.end();) {
        const bool listed = std::any_of(rows.begin(), rows.end(), [&](const auto &row) { return row.tid == it->first; });
        it = listed ? std::next(it) : m_threadGlow.erase(it);
    }
    // The I/O wait column only with delay accounting.
    m_threadTable->setColumnVisible(7, m_frameRecorder->hasIoWait());
}

void GpuView::buildOptimizePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 16, 20, 20);
    auto *bar = new QHBoxLayout;
    bar->addWidget(newClientBox(page));
    bar->addSpacing(16);
    m_optimizeLive = new QToolButton(page);
    m_optimizeLive->setText(tr("Live"));
    m_optimizeLive->setToolTip(tr("The last minute: a finding shows once it held for half of 10 s and goes once it "
                                  "held for less than 20 % of 30 s, then stays dimmed for a minute."));
    m_optimizeSummary = new QToolButton(page);
    m_optimizeSummary->setText(tr("Summary"));
    m_optimizeSummary->setToolTip(tr("The recorded time of the application, up to 15 min, only the time with frames."));
    for (QToolButton *b : {m_optimizeLive, m_optimizeSummary}) {
        b->setCheckable(true);
        b->setAutoRaise(true);
        bar->addWidget(b);
    }
    connect(m_optimizeLive, &QToolButton::clicked, this, [this] {
        m_optimizeMode = 0;
        m_optimizeDrawnNs = 0;
        updateOptimize(selectedClient(), monotonicNs());
    });
    connect(m_optimizeSummary, &QToolButton::clicked, this, [this] {
        m_optimizeMode = 1;
        m_optimizeDrawnNs = 0;
        updateOptimize(selectedClient(), monotonicNs());
    });
    bar->addSpacing(16);
    m_optimizeHead = new QLabel(page);
    bar->addWidget(m_optimizeHead, 1);
    auto *experimental = new QLabel(tr("Experimental*"), page);
    experimental->setToolTip(tr("The rules and the catalog of options are experience, to be sharpened with "
                                "measurements."));
    experimental->setForegroundRole(QPalette::PlaceholderText);
    bar->addWidget(experimental);
    layout->addLayout(bar);
    m_optimizeText = new QLabel(page);
    m_optimizeText->setTextFormat(Qt::RichText);
    m_optimizeText->setWordWrap(true);
    m_optimizeText->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_optimizeText->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    // "N more" under a finding shows all of its options until the page
    // is left for another application.
    connect(m_optimizeText, &QLabel::linkActivated, this, [this](const QString &link) {
        if (!link.startsWith(QLatin1String("more:")))
            return;
        m_optimizeExpanded.insert(link.mid(5).toStdString());
        m_optimizeDrawnNs = 0;
        updateOptimize(selectedClient(), monotonicNs());
    });
    layout->addWidget(m_optimizeText, 1);

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_optimizeScroll = scroll;
    queuePage(tr("Optimize"), scroll, Category::Good);
}

void GpuView::updateOptimize(const FrameClient *c, int64_t now)
{
    if (!m_optimizeText)
        return;
    const bool shown = m_pages->currentIndex() == m_optimizePageIndex;
    const bool changed = m_optimizeSelection != m_frameRecorder->selection();
    // Once a second while in sight: the summary looks at up to 15 min.
    if (!shown || (!changed && m_optimizeDrawnNs && now - m_optimizeDrawnNs < 1'000'000'000LL))
        return;
    if (changed)
        m_optimizeExpanded.clear();
    m_optimizeSelection = m_frameRecorder->selection();
    m_optimizeDrawnNs = now;
    const bool presenting = c && !c->ended && c->presenting(now);
    const bool live = m_optimizeMode < 0 ? presenting : m_optimizeMode == 0;
    m_optimizeLive->setChecked(live);
    m_optimizeSummary->setChecked(!live);

    optimizetext::Input in;
    in.live = live;
    in.now_ns = now;
    in.catalog = &catalog::builtIn();
    const auto &history = m_frameRecorder->history();
    if (live) {
        in.summary = m_frameRecorder->live().summary();
        in.entries = m_frameRecorder->live().entries();
    } else {
        in.summary = optimize::analyze(std::vector<optimize::Sample>(history.begin(), history.end()),
                                       m_frameRecorder->display());
    }
    in.muted = Theme::fromPalette(palette()).muted.name();
    if (c) {
        const display::Snapshot outputs = m_recorder->display().latest();
        const display::Match m = display::match(outputs, c->width, c->height, c->pid);
        if (display::undecided(outputs, m))
            WindowOutputs::of(m_recorder->display())->ask(c->pid);
        in.outputKnown = m.index >= 0;
        in.output = in.outputKnown ? display::describe(outputs, m) + " (" + m.reason + ")" : m.reason;
        in.presentMode = int(c->presentMode);
        catalog::Context &ctx = in.context;
        ctx.width = c->width;
        ctx.height = c->height;
        ctx.lowFps = in.summary.lowFps;
        ctx.medianFps = in.summary.medianFps;
        ctx.capActive = !std::isnan(in.summary.capFps);
        for (const optimize::Finding &f : in.summary.findings)
            ctx.findings.insert(f.id);
        if (const GpuChannel *gpu = m_recorder->renderGpu(c->device)) {
            const unsigned vendor = gpu->device().vendor;
            ctx.vendor = vendor == 0x10de ? "nvidia" : vendor == 0x1002 ? "amd" : vendor == 0x8086 ? "intel" : "";
            ctx.gpuName = gpu->device().name;
            if (const DrmClients::Totals *clients = gpu->clients()) {
                in.holdersKnown = true;
                for (const DrmClients::Totals::Holder &h : clients->vramHolders) {
                    if (h.pid != c->pid && in.vramHolders.size() < 4)
                        in.vramHolders.push_back({h.name, h.bytes});
                }
            }
        }
        for (const ::ProcessCpu::Group &g : m_frameRecorder->otherLoad()) {
            std::string name = g.name;
            if (g.processes > 1)
                name += " ×" + std::to_string(g.processes);
            in.otherLoad.push_back(name + " " + number(g.cores, 1).toStdString() + " cores");
        }
    } else {
        in.output = "no application";
    }
    m_optimizeHead->setText(c ? QString::fromStdString(c->name()) + (live ? tr(" · live, last minute")
                                                                           : tr(" · summary of the recorded time"))
                              : tr("No application"));
    in.expanded = m_optimizeExpanded;
    // Once: it changes with a reboot, or the kernel giving up on the TSC.
    static const clocksource::Info clock = clocksource::read();
    in.clock = clock;
    m_optimizeText->setText(optimizetext::html(in));
}
