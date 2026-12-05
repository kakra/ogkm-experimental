// SPDX-License-Identifier: MIT
#include "amdgpu.h"

#include <algorithm>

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

bool AmdGpu::open(const std::string &hwmon, const std::string &pciDir, std::string &error)
{
    if (!m_hwmon.open(hwmon, error))
        return false;
    // The extras of the PCI device; without them the hwmon values still show.
    std::string ignored;
    m_device.open(pciDir, ignored);
    m_metricsPath = pciDir + "/gpu_metrics";
    m_metricSensors.clear();
    const bool metrics = readAmdGpuMetrics(m_metricsPath, m_metrics);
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
    for (const HwmonSensor &s : m_device.sensors()) {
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
    return true;
}

void AmdGpu::read(std::vector<double> &values)
{
    m_hwmon.read(values);
    m_device.read(m_values);
    const auto &extra = m_device.sensors();
    for (size_t i = 0; i < extra.size(); ++i) {
        if (extra[i].type == "busy" || extra[i].type == "vram")
            values.push_back(m_values[i]);
    }
    if (!m_metricSensors.empty() && !readAmdGpuMetrics(m_metricsPath, m_metrics))
        m_metrics = AmdGpuMetrics();
    for (Metric m : m_metricSensors) {
        switch (m) {
        case Metric::GfxPower: values.push_back(m_metrics.gfxPower); break;
        case Metric::SocketPower: values.push_back(m_metrics.socketPower); break;
        case Metric::MemClock: values.push_back(m_metrics.memClock); break;
        }
    }
}
