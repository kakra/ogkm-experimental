// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <string>

#include "nvml.h"

class QThread;
class QTimer;

Q_DECLARE_METATYPE(NvmlSample)

// Reads NVML in a thread of its own, so a slow or blocking call never
// stalls the window. Opens the library when the thread starts, then reads
// every 250 ms (the PCIe byte counters wrap after 4 GiB, so they need a
// short interval); fans and the replay counter once a second.
class NvmlWorker : public QObject
{
    Q_OBJECT

public:
    explicit NvmlWorker(const std::string &pciAddress);
    ~NvmlWorker() override;

    // Moves the worker into a new thread and starts it.
    static NvmlWorker *start(const std::string &pciAddress, QObject *owner);
    void stop();

signals:
    // ok false: NVML is unavailable, error says why.
    void opened(bool ok, const QString &error, int fans, const QStringList &report,
                const QString &name);
    void sampled(const NvmlSample &sample);

private:
    void open();
    void tick();

    std::string m_pciAddress;
    Nvml m_nvml;
    QTimer *m_timer = nullptr;
    QThread *m_thread = nullptr;
    int m_ticks = 0;
};
