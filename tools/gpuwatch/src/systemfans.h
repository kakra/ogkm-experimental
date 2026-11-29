// SPDX-License-Identifier: MIT
#pragma once

#include <map>
#include <string>
#include <vector>

// The fans of the system that hwmon devices other than the GPU's report
// (Super I/O chips such as nct6798 or it87, laptops' embedded
// controllers). Their channels have no fixed meaning: which header fan2
// is depends on the board, so a fan is named "<chip> fan<N>" or by its
// label, unless the configuration names it.
//
// A fan shows once it turned (more than 0 rpm) during the session and
// stays then, also when it stops; unconnected channels read 0 and never
// show. The configuration can show a fan from the start or hide it:
//
//     # ~/.config/ogkm/gpuwatch-sensors.conf
//     fan.nct6798.fan2 = CPU
//     fan.nct6798.fan3 = Front
//     fan.nct6798.fan7 = -
class SystemFans
{
public:
    struct Fan
    {
        std::string chip;       // hwmon name, e.g. "nct6798"
        std::string channel;    // "fan2"
        std::string name;       // shown: configured name, label or "chip channel"
        std::string input;      // path of fanN_input
        bool configured = false;    // named in the configuration: always shown
        bool hidden = false;        // configured as "-"
        bool seen = false;          // turned during the session
        bool visible() const { return !hidden && (configured || seen); }
    };

    // Lines "fan.<chip>.<channel> = <name>", "#" comments; name "-"
    // hides the fan.
    static std::map<std::string, std::string> parseConfig(const std::string &text);

    // Fans of the hwmon devices below root, except those named in skip.
    explicit SystemFans(const std::string &root = "/sys/class/hwmon", const std::string &config = std::string(),
                        const std::vector<std::string> &skip = {"nvidia"});

    const std::vector<Fan> &fans() const { return m_fans; }
    // Reads all fans, in rpm (NaN if unreadable); a fan seen turning
    // for the first time makes the result true.
    bool read(std::vector<double> &rpm);

private:
    std::vector<Fan> m_fans;
};
