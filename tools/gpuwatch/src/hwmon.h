// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

// One value file of a hwmon device, e.g. temp1_input.
struct HwmonSensor
{
    std::string file;       // "temp1_input"
    std::string type;       // "temp", "power", "fan", "freq", "in", "curr",
                            // "busy" and "vram" for the extra files
    int channel = 0;        // 1 for temp1_input
    std::string attr;       // "input", "average", "cap", ...
    std::string label;      // contents of temp1_label, else "temp1"
    std::string unit;       // display unit: "°C", "W", "RPM", "MHz", "V", "A",
                            // "%", "GiB"
    double scale = 1.0;     // raw value * scale = value in unit
};

// A hwmon device in sysfs. Besides the standard value files it reads
// gpu_busy_percent, mem_busy_percent and mem_info_vram_used/total, which
// the nvidia device of the series (and amdgpu) provide next to them.
// The value files stay open; a read is one pread()
// per sensor at offset 0, which makes sysfs produce a fresh value.
//
// The nvidia hwmon device of the ogkm series reads the RUSD page without a
// lock and returns -ENODATA while the GPU is runtime suspended; such reads
// and any unreadable value give NaN, so the store records a gap.
class HwmonDevice
{
public:
    HwmonDevice() = default;
    ~HwmonDevice();
    HwmonDevice(const HwmonDevice &) = delete;
    HwmonDevice &operator=(const HwmonDevice &) = delete;
    HwmonDevice(HwmonDevice &&other) noexcept;
    HwmonDevice &operator=(HwmonDevice &&other) noexcept;

    // hwmon directories below root (normally /sys/class/hwmon) whose name
    // file reads `name`, sorted.
    static std::vector<std::string> find(const std::string &root, const std::string &name);

    bool open(const std::string &dir, std::string &error);
    void close();
    bool isOpen() const { return !m_dir.empty(); }

    const std::string &dir() const { return m_dir; }
    // Basename of the device link, the PCI address for a GPU; empty if none.
    const std::string &device() const { return m_device; }
    const std::vector<HwmonSensor> &sensors() const { return m_sensors; }

    // One value per sensor, in the order of sensors(), NaN if unreadable.
    void read(std::vector<double> &values) const;

private:
    std::string m_dir;
    std::string m_device;
    std::vector<HwmonSensor> m_sensors;
    std::vector<int> m_fds;
};
