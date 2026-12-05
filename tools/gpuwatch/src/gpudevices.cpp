// SPDX-License-Identifier: MIT
#include "gpudevices.h"

#include "amdgpumetrics.h"
#include "hwmon.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include <dirent.h>
#include <unistd.h>

namespace {

std::string readLine(const std::string &path)
{
    std::ifstream f(path);
    std::string line;
    std::getline(f, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == ' '))
        line.pop_back();
    return line;
}

std::vector<std::string> listDir(const std::string &dir)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(dir.c_str())) {
        while (dirent *e = readdir(d)) {
            if (e->d_name[0] != '.')
                names.emplace_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(names.begin(), names.end());
    return names;
}

std::string realPath(const std::string &path)
{
    char *p = ::realpath(path.c_str(), nullptr);
    if (!p)
        return std::string();
    std::string s(p);
    std::free(p);
    return s;
}

std::string baseName(const std::string &path)
{
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

unsigned readHex(const std::string &path)
{
    return unsigned(std::strtoul(readLine(path).c_str(), nullptr, 16));
}

// "card0" but not "card0-DP-1" or "renderD128".
bool isCard(const std::string &name)
{
    return name.size() > 4 && name.compare(0, 4, "card") == 0
           && name.find_first_not_of("0123456789", 4) == std::string::npos;
}

// "0000:00:02.0": bus 0 of the domain.
bool onRootBus(const std::string &pci)
{
    return pci.size() >= 7 && pci.compare(5, 2, "00") == 0;
}

std::string vendorShortName(unsigned vendor, const std::string &full)
{
    switch (vendor) {
    case 0x8086: return "Intel";
    case 0x10de: return "NVIDIA";
    case 0x1002: return "AMD";
    default: break;
    }
    return full.substr(0, full.find(' '));
}

} // namespace

std::string pciDeviceName(const std::string &pciIds, unsigned vendor, unsigned device)
{
    std::ifstream f(pciIds);
    if (!f)
        return std::string();
    char want[8];
    std::snprintf(want, sizeof want, "%04x", vendor);
    char wantDevice[8];
    std::snprintf(wantDevice, sizeof wantDevice, "%04x", device);
    std::string line, vendorName;
    bool inVendor = false;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#')
            continue;
        if (line[0] != '\t') {
            if (inVendor)
                break;      // the next vendor: the device is not listed
            if (line.compare(0, 4, want) == 0 && line.size() > 6) {
                inVendor = true;
                vendorName = line.substr(6);
            }
            continue;
        }
        // "\t3e92  CoffeeLake-S GT2 [UHD Graphics 630]"; subsystems have two tabs.
        if (!inVendor || line.size() < 8 || line[1] == '\t' || line.compare(1, 4, wantDevice) != 0)
            continue;
        std::string name = line.substr(7);
        const size_t open = name.find('['), close = name.rfind(']');
        if (open != std::string::npos && close != std::string::npos && close > open)
            name = name.substr(open + 1, close - open - 1);
        // "AMD Custom GPU 0405" already names its vendor.
        const std::string short_ = vendorShortName(vendor, vendorName);
        if (name.compare(0, short_.size() + 1, short_ + ' ') == 0)
            return name;
        return short_ + ' ' + name;
    }
    return std::string();
}

std::vector<GpuDevice> findGpus(const std::string &sys, const std::string &pciIds)
{
    std::string ids = pciIds;
    if (ids.empty()) {
        for (const char *path : {"/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids", "/usr/share/pci.ids"}) {
            if (::access(path, R_OK) == 0) {
                ids = path;
                break;
            }
        }
    }

    std::vector<GpuDevice> gpus;
    auto fill = [&](GpuDevice &g) {
        g.pci = baseName(g.pciDir);
        g.driver = baseName(realPath(g.pciDir + "/driver"));
        g.vendor = readHex(g.pciDir + "/vendor");
        g.device = readHex(g.pciDir + "/device");
        g.integrated = onRootBus(g.pci);
        // An AMD APU sits behind a bridge of the root bus (the Steam
        // Deck's at 04:00.0); its firmware's table says what it is.
        AmdGpuMetrics metrics;
        if (g.driver == "amdgpu" && readAmdGpuMetrics(g.pciDir + "/gpu_metrics", metrics))
            g.integrated = metrics.integrated();
        if (!ids.empty())
            g.name = pciDeviceName(ids, g.vendor, g.device);
    };

    const std::string drm = sys + "/class/drm";
    for (const auto &entry : listDir(drm)) {
        if (!isCard(entry))
            continue;
        GpuDevice g;
        g.card = drm + '/' + entry;
        g.pciDir = realPath(g.card + "/device");
        if (g.pciDir.empty())
            continue;
        fill(g);
        // The driver's own hwmon device, if it has one (dGPUs).
        const auto hwmons = listDir(g.pciDir + "/hwmon");
        if (!hwmons.empty())
            g.hwmon = g.pciDir + "/hwmon/" + hwmons.front();
        gpus.push_back(std::move(g));
    }

    // The ogkm hwmon device: the nvidia GPU's sensors, also without a card.
    for (const auto &dir : HwmonDevice::find(sys + "/class/hwmon", "nvidia")) {
        const std::string pciDir = realPath(dir + "/device");
        if (pciDir.empty())
            continue;
        auto it = std::find_if(gpus.begin(), gpus.end(), [&](const GpuDevice &g) { return g.pciDir == pciDir; });
        if (it == gpus.end()) {
            GpuDevice g;
            g.pciDir = pciDir;
            fill(g);
            if (g.driver.empty())
                g.driver = "nvidia";
            gpus.push_back(std::move(g));
            it = gpus.end() - 1;
        }
        it->hwmon = dir;
    }

    std::stable_sort(gpus.begin(), gpus.end(), [](const GpuDevice &a, const GpuDevice &b) {
        if (a.supported() != b.supported())
            return a.supported();
        if (a.integrated != b.integrated)
            return !a.integrated;
        return a.pci < b.pci;
    });
    return gpus;
}
