// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

// A GPU of the system, found through its DRM card or the nvidia hwmon
// device of the ogkm series.
struct GpuDevice
{
    std::string pci;        // PCI address, "0000:00:02.0"
    std::string driver;     // "nvidia", "i915", "xe", "amdgpu", ...
    std::string card;       // DRM card directory, "/sys/class/drm/card0"; empty if none
    std::string pciDir;     // the PCI device's directory in sysfs
    std::string hwmon;      // the GPU's hwmon directory; for nvidia the ogkm device
    unsigned vendor = 0;    // PCI vendor ID, 0x8086
    unsigned device = 0;    // PCI device ID, 0x3e92
    // Integrated in the CPU: on the root bus, as Intel's iGPUs are, or for
    // amdgpu what its gpu_metrics table says (format 2: an APU).
    bool integrated = false;
    std::string name;       // from pci.ids, "Intel UHD Graphics 630"; empty if unknown

    // gpuwatch reads this GPU's sensors.
    bool supported() const
    {
        return driver == "nvidia" || driver == "i915" || driver == "xe" || driver == "amdgpu";
    }
};

// The GPUs below sys (normally /sys): every DRM card (cardN, not the
// connectors) with its PCI device, and nvidia hwmon devices without a
// card (nvidia-drm not loaded). Sorted with the supported ones first,
// discrete before integrated, then by PCI address. pciIds is the
// pci.ids file for the names; empty means the usual places.
std::vector<GpuDevice> findGpus(const std::string &sys = "/sys", const std::string &pciIds = std::string());

// "Intel UHD Graphics 630" for 8086:3e92 from a pci.ids file: the vendor's
// short name and the device's marketing name (in brackets, else the whole
// name). Empty if the file or the IDs are not there.
std::string pciDeviceName(const std::string &pciIds, unsigned vendor, unsigned device);
