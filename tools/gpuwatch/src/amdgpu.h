// SPDX-License-Identifier: MIT
#pragma once

#include "gpusensors.h"

#include <string>
#include <vector>

// The sensors of an AMD GPU on the amdgpu driver: its hwmon device and
// the busy and VRAM files of its PCI device, under the names the cards
// look for (see GpuQuantity):
//
// - temp "edge" as the GPU's temperature ("gpu"); "junction" (hotspot)
//   and "mem" keep their labels.
// - freq "sclk" and "mclk" as the GPU's and the memory's clock ("gpu",
//   "mem").
// - power: power1_input where the kernel has it, else power1_average
//   (the PPT, averaged by the firmware), as "input"; power1_cap.
// - gpu_busy_percent, mem_busy_percent and mem_info_vram_used/total from
//   the PCI device directory.
class AmdGpu : public GpuSensors
{
public:
    // hwmon: the GPU's hwmon directory; pciDir: its PCI device directory.
    bool open(const std::string &hwmon, const std::string &pciDir, std::string &error);

    const std::vector<HwmonSensor> &sensors() const override { return m_sensors; }
    void read(std::vector<double> &values) override;
    std::string source() const override { return "amdgpu"; }
    std::string dir() const override { return m_hwmon.dir(); }

private:
    HwmonDevice m_hwmon, m_device;
    std::vector<HwmonSensor> m_sensors;
    std::vector<double> m_values;
};
