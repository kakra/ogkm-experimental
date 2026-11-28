// SPDX-License-Identifier: MIT
#include "pcilink.h"

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace {

bool readLine(const std::string &path, std::string &line)
{
    std::ifstream f(path);
    return bool(std::getline(f, line));
}

} // namespace

int pcieGeneration(const std::string &speed)
{
    // from_chars, unlike strtod, ignores the locale ("2.5" in de_DE).
    double gts = 0;
    std::from_chars(speed.data(), speed.data() + speed.size(), gts);
    static constexpr double kSpeeds[] = {2.5, 5.0, 8.0, 16.0, 32.0, 64.0};
    for (int i = 0; i < int(std::size(kSpeeds)); ++i) {
        if (std::abs(gts - kSpeeds[i]) < 0.01)
            return i + 1;
    }
    return 0;
}

bool readPciLink(const std::string &deviceDir, PciLink &link)
{
    std::string speed, width, maxSpeed, maxWidth;
    if (!readLine(deviceDir + "/current_link_speed", speed)
        || !readLine(deviceDir + "/current_link_width", width))
        return false;
    link.gen = pcieGeneration(speed);
    link.width = std::atoi(width.c_str());
    if (readLine(deviceDir + "/max_link_speed", maxSpeed))
        link.maxGen = pcieGeneration(maxSpeed);
    if (readLine(deviceDir + "/max_link_width", maxWidth))
        link.maxWidth = std::atoi(maxWidth.c_str());
    return link.gen > 0 && link.width > 0;
}
