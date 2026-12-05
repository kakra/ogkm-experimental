// SPDX-License-Identifier: MIT
#pragma once

#include "drmclients.h"
#include "hwmon.h"

#include <cstdint>
#include <string>
#include <vector>

// The sensors of the GPU gpuwatch shows, whatever they come from. They
// are described as hwmon sensors (type, label, unit), so the cards find
// "freq"/"gpu", "busy"/"gpu", "power"/"input" alike for every driver.
class GpuSensors
{
public:
    virtual ~GpuSensors() = default;

    virtual const std::vector<HwmonSensor> &sensors() const = 0;
    // One value per sensor, in the order of sensors(), NaN if unreadable.
    virtual void read(std::vector<double> &values) = 0;
    // Short name of the source for the cards, "hwmon" or "i915".
    virtual std::string source() const = 0;
    // Where the values come from, for the status bar's tooltip.
    virtual std::string dir() const = 0;
    // The GPU's clients as of the last read(), null where the source
    // does not read them.
    virtual const DrmClients::Totals *clients() const { return nullptr; }
    // Where the driver says why the clocks are held back: the reasons it
    // can report, as NvmlReason bits, 0 where it says none.
    virtual uint64_t reasonMask() const { return 0; }
    // The reasons as of the last read(), as NvmlReason bits; false if the
    // read had none.
    virtual bool reasons(uint64_t &bits) const
    {
        bits = 0;
        return false;
    }
};

// A hwmon device: the nvidia device of the ogkm series.
class HwmonGpu : public GpuSensors
{
public:
    bool open(const std::string &dir, std::string &error) { return m_device.open(dir, error); }

    const std::vector<HwmonSensor> &sensors() const override { return m_device.sensors(); }
    void read(std::vector<double> &values) override { m_device.read(values); }
    std::string source() const override { return "hwmon"; }
    std::string dir() const override { return m_device.dir(); }

private:
    HwmonDevice m_device;
};
