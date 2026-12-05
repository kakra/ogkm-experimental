// SPDX-License-Identifier: MIT
#pragma once

#include "hwmon.h"

#include <string>
#include <vector>

// What gpuwatch shows of a GPU, whatever the driver calls it. Each
// quantity is one sensor of GpuSensors, found by its hwmon type,
// attribute and label; a GPU may lack any of them.
enum class GpuQuantity
{
    Power,      // board power (nvidia, AMD dGPU), the RAPL uncore zone (Intel) or
                // the GFX block (AMD APU), W
    PowerCap,   // the power limit, W
    Temp,       // GPU temperature, °C
    MemTemp,    // memory temperature, °C
    Clock,      // core clock, GHz
    MemClock,   // memory clock, GHz
    Busy,       // GPU busy (nvidia) or out of RC6 (Intel), %
    MemBusy,    // memory controller busy, %
    VramUsed,   // video memory used, GiB
    VramTotal,  // video memory in all, GiB
    // The engines' busy time, %, where the driver accounts it per client
    // (Intel: the fdinfo of the user's processes).
    EngineRender,       // 3D and compute
    EngineVideo,        // decoding and encoding
    EngineVideoEnhance, // video post-processing
    EngineCopy,         // the blitter
    HotspotTemp,        // the hottest spot of the die (amdgpu: junction), °C
    SocketPower,        // an APU's whole chip, CPU and GPU (amdgpu), W
    ClockMax,           // the highest core clock, GHz
    Count
};

constexpr int kGpuQuantities = int(GpuQuantity::Count);

struct GpuQuantityInfo
{
    const char *type;
    const char *attr;
    const char *label;      // null: any label
    const char *unit;       // as gpuwatch shows it
    double scale;           // sensor value (in its unit) * scale = shown value
};

const GpuQuantityInfo &gpuQuantityInfo(GpuQuantity quantity);

// The index of the sensor that measures the quantity, -1 if there is none.
int findGpuSensor(const std::vector<HwmonSensor> &sensors, GpuQuantity quantity);
