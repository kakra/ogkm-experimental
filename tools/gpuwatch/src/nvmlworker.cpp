// SPDX-License-Identifier: MIT
#include "nvmlworker.h"

#include <QThread>
#include <QTimer>

NvmlWorker::NvmlWorker(const std::string &pciAddress)
    : m_pciAddress(pciAddress)
{
}

NvmlWorker::~NvmlWorker() = default;

NvmlWorker *NvmlWorker::start(const std::string &pciAddress, QObject *owner)
{
    qRegisterMetaType<NvmlSample>();
    auto *worker = new NvmlWorker(pciAddress);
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
    std::string error;
    const bool ok = m_nvml.open(m_pciAddress, error);
    QStringList report;
    for (const auto &line : m_nvml.report())
        report << QString::fromStdString(line);
    emit opened(ok, QString::fromStdString(error), m_nvml.fanCount(), report,
                QString::fromStdString(m_nvml.name()));
    if (!ok)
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
    emit sampled(m_nvml.read(slow));
}
