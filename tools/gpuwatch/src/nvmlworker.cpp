// SPDX-License-Identifier: MIT
#include "nvmlworker.h"

#include <QThread>
#include <QTimer>

NvmlWorker::NvmlWorker(const std::vector<std::string> &pciAddresses)
    : m_pciAddresses(pciAddresses)
{
}

NvmlWorker::~NvmlWorker() = default;

NvmlWorker *NvmlWorker::start(const std::vector<std::string> &pciAddresses, QObject *owner)
{
    qRegisterMetaType<NvmlSample>();
    auto *worker = new NvmlWorker(pciAddresses);
    auto *thread = new QThread(owner);
    thread->setObjectName(QStringLiteral("nvml"));
    worker->m_thread = thread;
    worker->moveToThread(thread);
    connect(thread, &QThread::started, worker, &NvmlWorker::open);
    connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    thread->start();
    return worker;
}

void NvmlWorker::stop()
{
    // Called from the owner's thread; the worker deletes itself when the
    // thread has finished.
    QThread *thread = m_thread;
    thread->quit();
    thread->wait();
    delete thread;
}

void NvmlWorker::open()
{
    std::string loadError;
    const bool loaded = m_nvml.load(loadError);
    for (const auto &pci : m_pciAddresses) {
        std::string error = loadError;
        const int device = loaded ? m_nvml.addDevice(pci, error) : -1;
        QStringList report;
        if (device >= 0) {
            for (const auto &line : m_nvml.report(device))
                report << QString::fromStdString(line);
        }
        emit opened(QString::fromStdString(pci), device >= 0, QString::fromStdString(error),
                    device >= 0 ? m_nvml.fanCount(device) : 0, report,
                    device >= 0 ? QString::fromStdString(m_nvml.name(device)) : QString(),
                    device >= 0 ? m_nvml.engines(device) : 0u);
    }
    if (m_nvml.deviceCount() == 0)
        return;
    m_timer = new QTimer(this);
    m_timer->setTimerType(Qt::PreciseTimer);
    connect(m_timer, &QTimer::timeout, this, &NvmlWorker::tick);
    m_timer->start(250);
    tick();
}

void NvmlWorker::tick()
{
    const bool slow = m_ticks++ % 4 == 0;
    for (int device = 0; device < m_nvml.deviceCount(); ++device)
        emit sampled(m_nvml.read(device, slow));
}
