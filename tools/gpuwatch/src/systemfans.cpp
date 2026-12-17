// SPDX-License-Identifier: MIT
#include "systemfans.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <dirent.h>
#include <climits>
#include <map>

namespace {

std::string trim(const std::string &s)
{
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return {};
    const size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string readLine(const std::string &path)
{
    std::ifstream f(path);
    std::string line;
    std::getline(f, line);
    return trim(line);
}

std::vector<std::string> listDir(const std::string &dir)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(dir.c_str())) {
        while (const dirent *e = readdir(d)) {
            if (e->d_name[0] != '.')
                names.emplace_back(e->d_name);
        }
        closedir(d);
    }
    return names;
}

// <prefix>N_input files of a directory, in channel order.
std::vector<int> channelsOf(const std::string &dir, const std::string &prefix)
{
    std::vector<int> channels;
    for (const std::string &file : listDir(dir)) {
        if (file.compare(0, prefix.size(), prefix) != 0 || file.size() < prefix.size() + 7
            || file.compare(file.size() - 6, 6, "_input") != 0)
            continue;
        char *end = nullptr;
        const long n = std::strtol(file.c_str() + prefix.size(), &end, 10);
        if (n > 0 && std::string(end) == "_input")
            channels.push_back(int(n));
    }
    std::sort(channels.begin(), channels.end());
    return channels;
}

// The hwmon devices below root in their order (hwmon10 after hwmon9),
// each with its chip id: its name, and where several devices have that
// name (two NVMe drives), "@" and the device's own name: its block device
// (drivetemp: "sda"), else the name of its device (nvme: "nvme0").
std::vector<std::pair<std::string, std::string>> chipsOf(const std::string &root)
{
    std::vector<std::string> devices = listDir(root);
    std::sort(devices.begin(), devices.end(), [](const std::string &a, const std::string &b) {
        return a.size() != b.size() ? a.size() < b.size() : a < b;
    });
    std::vector<std::pair<std::string, std::string>> chips;
    std::map<std::string, int> count;
    for (const std::string &dev : devices) {
        const std::string name = readLine(root + "/" + dev + "/name");
        chips.emplace_back(dev, name);
        ++count[name];
    }
    for (auto &[dev, chip] : chips) {
        if (chip.empty() || count[chip] < 2)
            continue;
        const std::string dir = root + "/" + dev;
        std::vector<std::string> block = listDir(dir + "/device/block");
        std::sort(block.begin(), block.end());
        std::string own = block.empty() ? std::string() : block.front();
        if (own.empty()) {
            if (char *real = realpath((dir + "/device").c_str(), nullptr)) {
                own = real;
                own.erase(0, own.rfind('/') + 1);
                std::free(real);
            }
        }
        chip += "@" + (own.empty() ? dev : own);
    }
    return chips;
}

} // namespace

std::map<std::string, std::string> SystemFans::parseConfig(const std::string &text)
{
    std::map<std::string, std::string> config;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#')
            continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if ((key.compare(0, 4, "fan.") == 0 || key.compare(0, 5, "temp.") == 0) && !value.empty())
            config[key] = value;
    }
    return config;
}

SystemFans::SystemFans(const std::string &root, const std::string &config, const std::vector<std::string> &skip)
{
    for (const auto &[dev, chip] : chipsOf(root)) {
        const std::string dir = root + "/" + dev;
        const std::string name = readLine(dir + "/name");
        if (name.empty() || std::find(skip.begin(), skip.end(), name) != skip.end())
            continue;
        for (int n : channelsOf(dir, "fan")) {
            Fan fan;
            fan.chip = chip;
            fan.channel = "fan" + std::to_string(n);
            fan.input = dir + "/" + fan.channel + "_input";
            const std::string label = readLine(dir + "/" + fan.channel + "_label");
            fan.label = label;
            m_fans.push_back(std::move(fan));
        }
    }
    applyConfig(config);
}

void SystemFans::applyConfig(const std::string &config)
{
    const auto names = parseConfig(config);
    for (Fan &fan : m_fans) {
        fan.name = fan.label.empty() ? fan.chip + " " + fan.channel : fan.label;
        fan.hidden = fan.configured = false;
        const std::string key = "fan." + fan.chip + "." + fan.channel;
        if (auto it = names.find(key); it != names.end()) {
            if (it->second == "-")
                fan.hidden = true;
            else
                fan.name = it->second;
        }
        if (auto it = names.find(key + ".show"); it != names.end()) {
            fan.configured = it->second == "always";
            fan.hidden = fan.hidden || it->second == "hide";
        }
    }
}

double readSensorValue(const std::string &path)
{
    const std::string text = readLine(path);
    return text.empty() ? NAN : std::strtod(text.c_str(), nullptr);
}

bool SystemFans::read(std::vector<double> &rpm)
{
    rpm.clear();
    for (const Fan &fan : m_fans)
        rpm.push_back(readSensorValue(fan.input));
    return update(rpm);
}

std::vector<std::string> SystemFans::inputs() const
{
    std::vector<std::string> paths;
    for (const Fan &fan : m_fans)
        paths.push_back(fan.input);
    return paths;
}

bool SystemFans::update(const std::vector<double> &rpm)
{
    bool appeared = false;
    for (size_t i = 0; i < m_fans.size() && i < rpm.size(); ++i) {
        if (rpm[i] > 0 && !m_fans[i].seen) {
            m_fans[i].seen = true;
            appeared = appeared || !m_fans[i].hidden;
        }
    }
    return appeared;
}

SystemTemps::SystemTemps(const std::string &root, const std::string &config, const std::vector<std::string> &skip)
{
    const auto names = SystemFans::parseConfig(config);
    for (const auto &[dev, chip] : chipsOf(root)) {
        const std::string dir = root + "/" + dev;
        const std::string name = readLine(dir + "/name");
        if (name.empty() || std::find(skip.begin(), skip.end(), name) != skip.end())
            continue;
        // A drive by its model where it has one ("Samsung SSD 860").
        const bool drive = name == "nvme" || name == "drivetemp";
        const std::string model = drive ? readLine(dir + "/device/model") : std::string();
        for (int n : channelsOf(dir, "temp")) {
            Sensor s;
            s.chip = chip;
            s.channel = "temp" + std::to_string(n);
            s.input = dir + "/" + s.channel + "_input";
            const std::string label = readLine(dir + "/" + s.channel + "_label");
            const std::string what = model.empty() ? chip : model;
            s.name = label.empty() ? what + (drive && !model.empty() ? "" : " " + s.channel)
                     : drive       ? what + " " + label
                                   : label;
            s.group = drive ? Group::Drives : label.compare(0, 4, "PECI") == 0 ? Group::Chips : Group::Board;
            if (auto it = names.find("temp." + chip + "." + s.channel + ".group"); it != names.end())
                s.group = it->second == "chips" ? Group::Chips : it->second == "drives" ? Group::Drives : Group::Board;
            const std::string key = "temp." + chip + "." + s.channel;
            if (auto it = names.find(key); it != names.end()) {
                if (it->second == "-")
                    s.hidden = true;
                else
                    s.name = it->second;
            }
            if (auto it = names.find(key + ".show"); it != names.end()) {
                s.configured = it->second == "always";
                s.hidden = s.hidden || it->second == "hide";
            }
            m_sensors.push_back(std::move(s));
        }
    }
}

void SystemTemps::read(std::vector<double> &celsius)
{
    celsius.clear();
    for (const Sensor &s : m_sensors)
        celsius.push_back(readSensorValue(s.input) / 1000.0);
    update(celsius);
}

std::vector<std::string> SystemTemps::inputs() const
{
    std::vector<std::string> paths;
    for (const Sensor &s : m_sensors)
        paths.push_back(s.input);
    return paths;
}

void SystemTemps::update(const std::vector<double> &celsius)
{
    for (size_t i = 0; i < m_sensors.size() && i < celsius.size(); ++i) {
        if (!m_decided) {
            Sensor &s = m_sensors[i];
            s.visible = !s.hidden
                        && (s.configured || (celsius[i] >= kMinPlausible && celsius[i] <= kMaxPlausible));
        }
    }
    m_decided = true;
}
