// SPDX-License-Identifier: MIT
#pragma once

#include "gpudevices.h"
#include "gpuquantity.h"
#include "gpusensors.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class SeriesStore;

// One GPU as gpuwatch records it: its sensors, whatever driver they come
// from, and a store per quantity it has. It records whether a window
// shows it or not, so a GPU can be shown with its history.
class GpuChannel
{
public:
    // Opens the device's sensors: hwmon for nvidia (the device of the ogkm
    // series), sysfs and RAPL for Intel. sys is the root of sysfs. Without
    // a source gpuwatch can read the channel has no sensors and problem()
    // says why.
    explicit GpuChannel(const GpuDevice &device, const std::string &sys = "/sys");
    ~GpuChannel();
    GpuChannel(const GpuChannel &) = delete;
    GpuChannel &operator=(const GpuChannel &) = delete;

    const GpuDevice &device() const { return m_device; }
    // Null without sensors.
    const GpuSensors *sensors() const { return m_sensors.get(); }
    // Why there are no sensors, or why the power is missing (Intel without
    // a readable RAPL zone); empty otherwise.
    const std::string &problem() const { return m_problem; }
    const std::string &powerProblem() const { return m_powerProblem; }

    bool has(GpuQuantity quantity) const { return m_sensor[int(quantity)] >= 0; }
    // The latest value in the unit of gpuQuantityInfo(), NaN if there is
    // none.
    double value(GpuQuantity quantity) const { return m_value[int(quantity)]; }
    // The quantity's series, null if the GPU does not have it.
    SeriesStore *store(GpuQuantity quantity) const { return m_stores[int(quantity)].get(); }

    // Reads all sensors and adds the values taken at now_ns to the stores;
    // interval_ns as for SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);

private:
    void bind();

    GpuDevice m_device;
    std::unique_ptr<GpuSensors> m_sensors;
    std::string m_problem, m_powerProblem;
    std::vector<double> m_raw;
    int m_sensor[kGpuQuantities];
    double m_value[kGpuQuantities];
    std::unique_ptr<SeriesStore> m_stores[kGpuQuantities];
};
