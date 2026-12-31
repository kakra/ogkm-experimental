// SPDX-License-Identifier: MIT
#include "mainwindow.h"

#include <QCloseEvent>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <ctime>

#include "gpuchannel.h"
#include "gpuview.h"
#include "keepabove.h"
#include "nvmlworker.h"
#ifdef GPUWATCH_PIPEWIRE
#include "pipewiresource.h"
#endif
#include "recorder.h"
#include "windowframe.h"
#include "windowgeometry.h"

namespace {

constexpr int kSampleMs = 250;

int64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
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
    // The kept size and place, at the first start this size.
    m_geometry = new WindowGeometry(this);
    m_geometry->restore(QSize(1280, 860));
    m_keepAbove = new KeepAbove(this);

    {
        // Names and visibility of the system's fans, if configured.
        QFile file(GpuView::sensorsConfigFile());
        m_sensorsConfig = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        m_recorder = std::make_unique<Recorder>(m_sensorsConfig.toStdString(), m_options.sysDir);
        // Drive temperatures are slow to read, see FanChannel::start().
        m_recorder->fans().start();
        m_recorder->display().start();
    }
    GpuChannel *shown = openGpus();
    m_recorder->counters().open(m_options.procDir);
    m_recorder->openVidmem(m_options.procDir);
#ifdef GPUWATCH_PIPEWIRE
    m_pipewire = std::make_unique<PipeWireSource>(m_recorder->audio());
    m_pipewire->start();
#endif
    // NVML only for NVIDIA GPUs; the others know now that it isn't there,
    // so their views can build all pages at once.
    for (const auto &c : m_recorder->gpus()) {
        const GpuDevice &d = c->device();
        if (d.driver != "nvidia" || d.pci.empty())
            c->setNvml(GpuChannel::NvmlStatus::Unavailable,
                       (d.pci.empty() ? tr("No PCI address of the GPU") : tr("Not an NVIDIA GPU")).toStdString());
    }

    // The links and the applications there are before the views show them.
    m_recorder->sampleSlow(monotonicNs(), 1'000'000'000);

    // The shown GPU's view first, then one for each other GPU.
    m_stack = new QStackedWidget(this);
    m_view = new GpuView(*this, *shown, m_stack);
    m_views.push_back(m_view);
    m_stack->addWidget(m_view);
    for (const auto &c : m_recorder->gpus()) {
        if (c.get() == shown)
            continue;
        auto *view = new GpuView(*this, *c, m_stack);
        view->setActive(false);
        m_views.push_back(view);
        m_stack->addWidget(view);
    }
    m_stack->setCurrentWidget(m_view);
    setCentralWidget(m_stack);
    if (m_clientDecorations) {
        m_frame = new WindowFrame(this, {});
        for (GpuView *view : m_views) {
            m_frame->addDragAreas(view->dragAreas());
            view->windowStateChanged();
        }
    }
    startNvml();
    // Every view's ornament scaled now, so a switch shows it at once.
    for (GpuView *view : m_views)
        view->prepareOrnament();

    m_sampleTimer = new QTimer(this);
    m_sampleTimer->setTimerType(Qt::PreciseTimer);
    connect(m_sampleTimer, &QTimer::timeout, this, &MainWindow::sample);
    m_sampleTimer->start(kSampleMs);
    // The PCIe links and the applications change rarely.
    m_linkTimer = new QTimer(this);
    connect(m_linkTimer, &QTimer::timeout, this,
            [this]() { m_recorder->sampleSlow(monotonicNs(), 1'000'000'000); });
    m_linkTimer->start(1000);
    sample();
}

MainWindow::~MainWindow()
{
    if (m_nvml)
        m_nvml->stop();
}

GpuChannel *MainWindow::openGpus()
{
    m_gpus = findGpus(m_options.sysDir);
    GpuDevice shown;
    // --hwmon names the device; its GPU is the one of the PCI device.
    if (!m_options.hwmonDir.empty()) {
        const std::string pciDir = QFileInfo(QString::fromStdString(m_options.hwmonDir + "/device"))
                                       .canonicalFilePath().toStdString();
        auto it = std::find_if(m_gpus.begin(), m_gpus.end(), [&](const GpuDevice &g) { return g.pciDir == pciDir; });
        if (it != m_gpus.end()) {
            shown = *it;
        } else {
            shown.pciDir = pciDir;
            shown.pci = QFileInfo(QString::fromStdString(pciDir)).fileName().toStdString();
            shown.driver = "nvidia";
        }
        shown.hwmon = m_options.hwmonDir;
        return &m_recorder->addGpu(shown);
    }
    // The one chosen last time, else the first gpuwatch can read.
    const std::string wanted = QSettings().value(QStringLiteral("gpu")).toString().toStdString();
    auto it = std::find_if(m_gpus.begin(), m_gpus.end(),
                           [&](const GpuDevice &g) { return g.supported() && g.pci == wanted; });
    if (it == m_gpus.end())
        it = std::find_if(m_gpus.begin(), m_gpus.end(), [](const GpuDevice &g) { return g.supported(); });
    if (it == m_gpus.end()) {
        // An empty channel, so the view has its stores.
        m_noGpu = m_gpus.empty() ? tr("no GPU found") : tr("no GPU with a driver gpuwatch can read");
        return &m_recorder->addGpu(GpuDevice());
    }
    GpuChannel *channel = nullptr;
    for (const GpuDevice &g : m_gpus) {
        if (!g.supported())
            continue;
        GpuChannel &c = m_recorder->addGpu(g);
        if (g.pci == it->pci)
            channel = &c;
    }
    return channel;
}

void MainWindow::startNvml()
{
    // One worker for every NVIDIA GPU.
    std::vector<std::string> nvidia;
    for (const auto &c : m_recorder->gpus()) {
        if (c->nvmlStatus() == GpuChannel::NvmlStatus::Starting)
            nvidia.push_back(c->device().pci);
    }
    if (nvidia.empty())
        return;
    m_nvml = NvmlWorker::start(nvidia, this);
    connect(m_nvml, &NvmlWorker::opened, this, &MainWindow::nvmlOpened);
    connect(m_nvml, &NvmlWorker::sampled, this, &MainWindow::nvmlSampled);
}

void MainWindow::nvmlOpened(const QString &pci, bool ok, const QString &error, int fans, const QStringList &report,
                            const QString &name, unsigned engines)
{
    GpuChannel *channel = m_recorder->gpu(pci.toStdString());
    if (!channel)
        return;
    channel->setNvml(ok ? GpuChannel::NvmlStatus::Ok : GpuChannel::NvmlStatus::Unavailable,
                     (ok ? report.join(QLatin1Char('\n')) : error).toStdString(), fans, engines);
    for (GpuView *view : m_views)
        view->nvmlOpened(*channel, name);
}

void MainWindow::nvmlSampled(const NvmlSample &sample)
{
    if (GpuChannel *channel = m_recorder->addNvml(sample, kSampleMs * int64_t(1000000)))
        for (GpuView *view : m_views)
            view->nvmlSampled(*channel, sample);
}

void MainWindow::sample()
{
    const int64_t now = monotonicNs();
    m_recorder->sample(now, kSampleMs * int64_t(1000000));
    for (GpuView *view : m_views)
        view->sample(now);
}

void MainWindow::switchGpu(const QString &pci)
{
    auto it = std::find_if(m_views.begin(), m_views.end(),
                           [&](GpuView *v) { return v->channel().device().pci == pci.toStdString(); });
    if (it == m_views.end() || *it == m_view)
        return;
    GpuView *previous = m_view;
    m_view = *it;
    m_view->takeOver(*previous);
    m_view->setActive(true);
    m_stack->setCurrentWidget(m_view);
    previous->setActive(false);
    // The one shown at the next start.
    QSettings().setValue(QStringLiteral("gpu"), pci);
}

void MainWindow::followScheme(int scheme)
{
    for (GpuView *view : m_views)
        view->followScheme(scheme);
}

bool MainWindow::isFramed() const
{
    return m_frame && m_frame->isFramed();
}

void MainWindow::addDragAreas(const std::vector<QWidget *> &areas)
{
    if (m_frame)
        m_frame->addDragAreas(areas);
}

void MainWindow::toggleMaximized()
{
    if (isFullScreen())
        setWindowState(windowState() & ~Qt::WindowFullScreen);
    else if (isMaximized())
        showNormal();
    else
        showMaximized();
}

void MainWindow::setFullScreen(bool on)
{
    setWindowState(on ? windowState() | Qt::WindowFullScreen : windowState() & ~Qt::WindowFullScreen);
}

void MainWindow::changeEvent(QEvent *event)
{
    // Also when the window manager changes the state.
    if (event->type() == QEvent::WindowStateChange) {
        for (GpuView *view : m_views)
            view->windowStateChanged();
        update();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    m_geometry->save();
    QMainWindow::closeEvent(event);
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
    if (!isFramed()) {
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
