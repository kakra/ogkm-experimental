// SPDX-License-Identifier: MIT
#pragma once

#include <string>

// The PCIe link of a device as sysfs shows it.
struct PciLink
{
    int gen = 0, width = 0;         // current; 0 unknown
    int maxGen = 0, maxWidth = 0;
};

// PCIe generation of a link speed as in current_link_speed
// ("16.0 GT/s PCIe" -> 4); 0 if unknown.
int pcieGeneration(const std::string &speed);

// Reads current_/max_link_speed and _width from a PCI device directory,
// e.g. the device link of a hwmon directory.
bool readPciLink(const std::string &deviceDir, PciLink &link);
