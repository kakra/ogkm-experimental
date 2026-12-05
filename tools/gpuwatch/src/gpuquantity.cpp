// SPDX-License-Identifier: MIT
#include "gpuquantity.h"

namespace {

// In the order of GpuQuantity. The clocks come in MHz from every source
// and are shown in GHz, on one axis with the CPU's.
const GpuQuantityInfo kInfo[kGpuQuantities] = {
    {"power", "input", nullptr, "W", 1.0},
    {"power", "cap", nullptr, "W", 1.0},
    {"temp", "input", "gpu", "°C", 1.0},
    {"temp", "input", "mem", "°C", 1.0},
    {"freq", "input", "gpu", "GHz", 0.001},
    {"freq", "input", "mem", "GHz", 0.001},
    {"busy", "input", "gpu", "%", 1.0},
    {"busy", "input", "mem", "%", 1.0},
    {"vram", "input", "used", "GiB", 1.0},
    {"vram", "input", "total", "GiB", 1.0},
    {"busy", "input", "render", "%", 1.0},
    {"busy", "input", "video", "%", 1.0},
    {"busy", "input", "video-enhance", "%", 1.0},
    {"busy", "input", "copy", "%", 1.0},
    {"temp", "input", "junction", "°C", 1.0},
    {"power", "input", "socket", "W", 1.0},
    {"freq", "max", "gpu", "GHz", 0.001},
};

} // namespace

const GpuQuantityInfo &gpuQuantityInfo(GpuQuantity quantity)
{
    return kInfo[int(quantity)];
}

int findGpuSensor(const std::vector<HwmonSensor> &sensors, GpuQuantity quantity)
{
    const GpuQuantityInfo &q = gpuQuantityInfo(quantity);
    for (size_t i = 0; i < sensors.size(); ++i) {
        const HwmonSensor &s = sensors[i];
        if (s.type == q.type && s.attr == q.attr && (!q.label || s.label == q.label))
            return int(i);
    }
    return -1;
}
