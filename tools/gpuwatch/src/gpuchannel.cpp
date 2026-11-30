// SPDX-License-Identifier: MIT
#include "gpuchannel.h"

#include "intelgpu.h"
#include "seriesstore.h"

#include <cmath>

GpuChannel::GpuChannel(const GpuDevice &device, const std::string &sys)
    : m_device(device)
{
    std::string error;
    if (m_device.driver == "i915" || m_device.driver == "xe") {
        auto intel = std::make_unique<IntelGpu>();
        if (intel->open(m_device.card, m_device.driver, sys, m_device.integrated, error)) {
            m_powerProblem = intel->powerProblem();
            m_sensors = std::move(intel);
        }
    } else if (!m_device.hwmon.empty()) {
        auto hwmon = std::make_unique<HwmonGpu>();
        if (hwmon->open(m_device.hwmon, error))
            m_sensors = std::move(hwmon);
    } else {
        error = "no hwmon device of the ogkm series";
    }
    if (!m_sensors)
        m_problem = error;
    bind();
}

GpuChannel::~GpuChannel() = default;

void GpuChannel::bind()
{
    static const std::vector<HwmonSensor> none;
    const auto &sensors = m_sensors ? m_sensors->sensors() : none;
    for (int q = 0; q < kGpuQuantities; ++q) {
        m_sensor[q] = findGpuSensor(sensors, GpuQuantity(q));
        m_value[q] = NAN;
        if (m_sensor[q] >= 0)
            m_stores[q] = std::make_unique<SeriesStore>();
    }
}

void GpuChannel::sample(int64_t now_ns, int64_t interval_ns)
{
    if (!m_sensors)
        return;
    m_sensors->read(m_raw);
    for (int q = 0; q < kGpuQuantities; ++q) {
        const int s = m_sensor[q];
        if (s < 0)
            continue;
        const double raw = size_t(s) < m_raw.size() ? m_raw[size_t(s)] : NAN;
        m_value[q] = raw * gpuQuantityInfo(GpuQuantity(q)).scale;
        m_stores[q]->add(now_ns, m_value[q], interval_ns);
    }
}
