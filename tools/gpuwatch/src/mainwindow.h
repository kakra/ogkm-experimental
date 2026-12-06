// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QMainWindow>
#include <QString>

#include <memory>
#include <string>
#include <vector>

#include "gpudevices.h"
#include "nvml.h"

class GpuChannel;
class GpuView;
class KeepAbove;
class NvmlWorker;
class PipeWireSource;
class QStackedWidget;
class QTimer;
class Recorder;
class WindowFrame;
class WindowGeometry;

// gpuwatch's window: the frame around a view for each GPU, of which it
// shows one. It owns what all views share: the Recorder with a channel
// for every GPU it can read, NVML, the sampling, and the window itself
// (its own title bar, fullscreen, keeping it above). Every view takes
// every sample, so switching the GPU shows the other's view at once with
// its history.
class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    struct Options
    {
        std::string hwmonDir;   // empty: first hwmon device named "nvidia"
        std::string procDir = "/proc/driver/nvidia";
        std::string sysDir = "/sys";    // sysfs for the GPUs, CPU and fans; a dump's copy for tests
        QString page;           // sidebar name of the start page
        bool serverDecorations = false;     // force the window manager's frame
    };

    explicit MainWindow(const Options &options, QWidget *parent = nullptr);
    ~MainWindow() override;

    // For the views.
    const Options &options() const { return m_options; }
    Recorder &recorder() { return *m_recorder; }
    // The GPUs of the system, and why none is shown where there is none.
    const std::vector<GpuDevice> &gpus() const { return m_gpus; }
    const QString &noGpuReason() const { return m_noGpu; }
    // gpuwatch-sensors.conf as read at the start.
    const QByteArray &sensorsConfig() const { return m_sensorsConfig; }
    // Whether the window draws its own title bar and frame.
    bool clientDecorations() const { return m_clientDecorations; }
    bool isFramed() const;
    KeepAbove *keepAbove() const { return m_keepAbove; }
    // The header's widgets that move the window.
    void addDragAreas(const std::vector<QWidget *> &areas);
    void toggleMaximized();
    void setFullScreen(bool on);
    // Shows the view of the GPU at the PCI address.
    void switchGpu(const QString &pci);
    // A view chose the colour scheme; all follow (see GpuView).
    void followScheme(int scheme);
    const std::vector<GpuView *> &views() const { return m_views; }

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    // The GPUs, a channel for each gpuwatch can read (with --hwmon only
    // that one), and which one to show.
    GpuChannel *openGpus();
    void startNvml();
    void nvmlOpened(const QString &pci, bool ok, const QString &error, int fans, const QStringList &report,
                    const QString &name, unsigned engines);
    void nvmlSampled(const NvmlSample &sample);
    void sample();

    Options m_options;
    bool m_clientDecorations = false;
    QByteArray m_sensorsConfig;
    std::unique_ptr<Recorder> m_recorder;
#ifdef GPUWATCH_PIPEWIRE
    // Feeds the recorder's audio channel from its own thread, so it ends
    // before the recorder.
    std::unique_ptr<PipeWireSource> m_pipewire;
#endif
    std::vector<GpuDevice> m_gpus;
    QString m_noGpu;
    NvmlWorker *m_nvml = nullptr;
    QStackedWidget *m_stack = nullptr;
    std::vector<GpuView *> m_views;
    GpuView *m_view = nullptr;      // the shown one
    WindowFrame *m_frame = nullptr;
    WindowGeometry *m_geometry = nullptr;
    KeepAbove *m_keepAbove = nullptr;
    QTimer *m_sampleTimer = nullptr;
    QTimer *m_linkTimer = nullptr;
};
