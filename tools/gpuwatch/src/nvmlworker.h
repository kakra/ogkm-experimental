// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <string>
#include <vector>

#include "nvml.h"

class QThread;
class QTimer;

Q_DECLARE_METATYPE(NvmlSample)

// Reads NVML in a thread of its own, so a slow or blocking call never
// stalls the window. Loads the library once when the thread starts and
// adds each GPU, then reads them all every 250 ms (the PCIe byte counters
// wrap after 4 GiB, so they need a short interval); fans and the replay
// counter once a second.
class NvmlWorker : public QObject
{
    Q_OBJECT

public:
    // The GPUs by PCI address, as in sysfs ("0000:01:00.0").
    explicit NvmlWorker(const std::vector<std::string> &pciAddresses);
    ~NvmlWorker() override;

    // Moves the worker into a new thread and starts it.
    static NvmlWorker *start(const std::vector<std::string> &pciAddresses, QObject *owner);
    void stop();

signals:
    // Once for each GPU. ok false: NVML is unavailable for it, error says
    // why. engines: the video engines it reads, NvmlEngine bits.
    void opened(const QString &pci, bool ok, const QString &error, int fans,
                const QStringList &report, const QString &name, unsigned engines);
    // Each GPU's reading, sample.pci says whose.
    void sampled(const NvmlSample &sample);

private:
    void open();
    void tick();

    std::vector<std::string> m_pciAddresses;
    Nvml m_nvml;
    QTimer *m_timer = nullptr;
    QThread *m_thread = nullptr;
    int m_ticks = 0;
};
