// SPDX-License-Identifier: MIT
#include "amdgpu.h"

#include <algorithm>
#include <fstream>
#include <initializer_list>
#include <ctime>

namespace {

int64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

} // namespace

void AmdGpu::addMetric(Metric metric, const char *type, const char *label, const char *unit)
{
    HwmonSensor s;
    s.file = m_metricsPath;
    s.type = type;
    s.attr = "input";
    s.label = label;
    s.unit = unit;
    m_sensors.push_back(std::move(s));
    m_metricSensors.push_back(metric);
}

namespace {

// A number in a sysfs file, -1 if it cannot be read.
double readFileNumber(const std::string &path)
{
    std::ifstream f(path);
    double v = -1;
    if (!(f >> v))
        return -1;
    return v;
}

// The busiest of the engines, 0 for those the clients did not name; NaN
// before there is a share.
double busiest(const DrmClients::Totals &t, std::initializer_list<const char *> engines)
{
    if (t.busy.empty())
        return NAN;
    double most = 0;
    for (const char *e : engines) {
        const auto it = t.busy.find(e);
        if (it != t.busy.end())
            most = std::max(most, it->second);
    }
    return most;
}

} // namespace

bool AmdGpu::open(const std::string &hwmon, const std::string &pciDir, std::string &error, const std::string &pdev,
                  const std::string &proc)
{
    if (!m_hwmon.open(hwmon, error))
        return false;
    // The extras of the PCI device; without them the hwmon values still show.
    std::string ignored;
    m_device.open(pciDir, ignored);
    m_metricsPath = pciDir + "/gpu_metrics";
    m_metricSensors.clear();
    const bool metrics = readAmdGpuMetrics(m_metricsPath, m_metrics);
    m_readMetrics = metrics;
    m_reasonMask = metrics && m_metrics.haveThrottle ? amdThrottleReasonMask() : 0;
    // An APU's PPT is the whole chip's: the GPU's own power is in gpu_metrics.
    const bool apuPower = metrics && m_metrics.integrated() && !std::isnan(m_metrics.gfxPower);

    const auto &hw = m_hwmon.sensors();
    const bool powerInput = std::any_of(hw.begin(), hw.end(), [](const HwmonSensor &s) {
        return s.type == "power" && s.attr == "input";
    });
    bool memClock = false;
    m_sensors.clear();
    for (HwmonSensor s : hw) {
        if (s.type == "temp" && s.label == "edge")
            s.label = "gpu";
        else if (s.type == "freq" && s.label == "sclk")
            s.label = "gpu";
        else if (s.type == "freq" && s.label == "mclk")
            s.label = "mem", memClock = true;
        else if (s.type == "power" && apuPower && (s.attr == "input" || s.attr == "average"))
            s.attr = "ppt-" + s.attr;   // kept, under a name no card looks for
        else if (s.type == "power" && s.attr == "average" && !powerInput)
            s.attr = "input";
        m_sensors.push_back(std::move(s));
    }
    m_busy = -1;
    m_busyReads.clear();
    // An APU's memory: the carveout and GTT together.
    m_carveoutUsed = m_carveoutTotal = -1;
    m_gttUsed = pciDir + "/mem_info_gtt_used";
    m_gttTotal = pciDir + "/mem_info_gtt_total";
    const bool apuMemory = metrics && m_metrics.integrated() && readFileNumber(m_gttUsed) >= 0
                           && readFileNumber(m_gttTotal) >= 0;
    const auto &device = m_device.sensors();
    for (size_t i = 0; i < device.size(); ++i) {
        HwmonSensor s = device[i];
        if (s.type == "busy" && s.label == "gpu")
            m_busy = int(m_sensors.size());
        if (apuMemory && s.type == "vram") {
            // Kept under a name no card looks for.
            (s.label == "used" ? m_carveoutUsed : m_carveoutTotal) = int(i);
            s.label = "carveout-" + s.label;
        }
        if (s.type == "busy" || s.type == "vram")
            m_sensors.push_back(s);
    }
    if (apuPower) {
        addMetric(Metric::GfxPower, "power", "gpu", "W");
        if (!std::isnan(m_metrics.socketPower))
            addMetric(Metric::SocketPower, "power", "socket", "W");
    }
    if (metrics && !memClock && !std::isnan(m_metrics.memClock))
        addMetric(Metric::MemClock, "freq", "mem", "MHz");
    if (m_carveoutUsed >= 0) {
        addMetric(Metric::ApuMemUsed, "vram", "used", "GiB");
    }
    if (m_carveoutTotal >= 0) {
        addMetric(Metric::ApuMemTotal, "vram", "total", "GiB");
    }

    // The engines of the user's processes. Those amdgpu names come and go
    // with their use (dec, enc, jpeg only while a video plays), so all
    // three are there from the start.
    m_clients.reset();
    m_totals = nullptr;
    if (!pdev.empty()) {
        m_clients = std::make_unique<DrmClients>(pdev, proc);
        m_clients->discover();
        m_totals = &m_clients->totals();
        addMetric(Metric::EngineRender, "busy", "render", "%");
        addMetric(Metric::EngineVideo, "busy", "video", "%");
        addMetric(Metric::EngineCopy, "busy", "copy", "%");
    }
    return true;
}

double AmdGpu::apuMemory(int carveout, const std::string &gtt) const
{
    // The carveout as read, in GiB; GTT's file in bytes.
    const double c = size_t(carveout) < m_values.size() ? m_values[size_t(carveout)] : NAN;
    const double g = readFileNumber(gtt);
    return g < 0 || std::isnan(c) ? NAN : c + g / double(1u << 30);
}

void AmdGpu::read(std::vector<double> &values)
{
    if (m_clients && !m_clients->started())
        m_clients->start();
    readAt(values, monotonicNs());
}

void AmdGpu::readAt(std::vector<double> &values, int64_t now_ns)
{
    m_hwmon.read(values);
    m_device.read(m_values);
    const auto &extra = m_device.sensors();
    for (size_t i = 0; i < extra.size(); ++i) {
        if (extra[i].type == "busy" || extra[i].type == "vram")
            values.push_back(m_values[i]);
    }
    if (m_busy >= 0 && size_t(m_busy) < values.size()) {
        // The mean of the reads of the last second; a failed read leaves
        // a gap as before.
        double &busy = values[size_t(m_busy)];
        while (!m_busyReads.empty() && m_busyReads.front().first <= now_ns - kBusyWindowNs)
            m_busyReads.pop_front();
        if (!std::isnan(busy)) {
            m_busyReads.emplace_back(now_ns, busy);
            double sum = 0;
            for (const auto &r : m_busyReads)
                sum += r.second;
            busy = sum / double(m_busyReads.size());
        }
    }
    if (m_readMetrics && !readAmdGpuMetrics(m_metricsPath, m_metrics))
        m_metrics = AmdGpuMetrics();
    if (m_clients)
        m_totals = &m_clients->sample(now_ns);
    for (Metric m : m_metricSensors) {
        switch (m) {
        case Metric::GfxPower: values.push_back(m_metrics.gfxPower); break;
        case Metric::SocketPower: values.push_back(m_metrics.socketPower); break;
        case Metric::MemClock: values.push_back(m_metrics.memClock); break;
        case Metric::EngineRender: values.push_back(busiest(*m_totals, {"gfx", "compute"})); break;
        case Metric::EngineVideo: values.push_back(busiest(*m_totals, {"dec", "enc", "jpeg"})); break;
        case Metric::EngineCopy: values.push_back(busiest(*m_totals, {"dma"})); break;
        case Metric::ApuMemUsed: values.push_back(apuMemory(m_carveoutUsed, m_gttUsed)); break;
        case Metric::ApuMemTotal: values.push_back(apuMemory(m_carveoutTotal, m_gttTotal)); break;
        }
    }
}

bool AmdGpu::reasons(uint64_t &bits) const
{
    bits = m_metrics.haveThrottle ? amdThrottleReasons(m_metrics.throttle) : 0;
    return m_metrics.haveThrottle;
}
