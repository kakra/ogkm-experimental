// SPDX-License-Identifier: MIT
#include "amdgpu.h"

#include <algorithm>

bool AmdGpu::open(const std::string &hwmon, const std::string &pciDir, std::string &error)
{
    if (!m_hwmon.open(hwmon, error))
        return false;
    // The extras of the PCI device; without them the hwmon values still show.
    std::string ignored;
    m_device.open(pciDir, ignored);

    const auto &hw = m_hwmon.sensors();
    const bool powerInput = std::any_of(hw.begin(), hw.end(), [](const HwmonSensor &s) {
        return s.type == "power" && s.attr == "input";
    });
    m_sensors.clear();
    for (HwmonSensor s : hw) {
        if (s.type == "temp" && s.label == "edge")
            s.label = "gpu";
        else if (s.type == "freq" && s.label == "sclk")
            s.label = "gpu";
        else if (s.type == "freq" && s.label == "mclk")
            s.label = "mem";
        else if (s.type == "power" && s.attr == "average" && !powerInput)
            s.attr = "input";
        m_sensors.push_back(std::move(s));
    }
    for (const HwmonSensor &s : m_device.sensors()) {
        if (s.type == "busy" || s.type == "vram")
            m_sensors.push_back(s);
    }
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
}
