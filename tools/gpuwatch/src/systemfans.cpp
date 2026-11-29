// SPDX-License-Identifier: MIT
#include "systemfans.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <dirent.h>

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

// fanN_input files of a directory, in channel order.
std::vector<int> fanChannels(const std::string &dir)
{
    std::vector<int> channels;
    for (const std::string &file : listDir(dir)) {
        if (file.compare(0, 3, "fan") != 0 || file.size() < 10 || file.compare(file.size() - 6, 6, "_input") != 0)
            continue;
        char *end = nullptr;
        const long n = std::strtol(file.c_str() + 3, &end, 10);
        if (n > 0 && std::string(end) == "_input")
            channels.push_back(int(n));
    }
    std::sort(channels.begin(), channels.end());
    return channels;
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
        if (key.compare(0, 4, "fan.") == 0 && !value.empty())
            config[key] = value;
    }
    return config;
}

SystemFans::SystemFans(const std::string &root, const std::string &config, const std::vector<std::string> &skip)
{
    const auto names = parseConfig(config);
    std::vector<std::string> devices = listDir(root);
    // hwmon10 after hwmon9.
    std::sort(devices.begin(), devices.end(), [](const std::string &a, const std::string &b) {
        return a.size() != b.size() ? a.size() < b.size() : a < b;
    });
    for (const std::string &dev : devices) {
        const std::string dir = root + "/" + dev;
        const std::string chip = readLine(dir + "/name");
        if (chip.empty() || std::find(skip.begin(), skip.end(), chip) != skip.end())
            continue;
        for (int n : fanChannels(dir)) {
            Fan fan;
            fan.chip = chip;
            fan.channel = "fan" + std::to_string(n);
            fan.input = dir + "/" + fan.channel + "_input";
            const std::string label = readLine(dir + "/" + fan.channel + "_label");
            fan.name = label.empty() ? chip + " " + fan.channel : label;
            if (auto it = names.find("fan." + chip + "." + fan.channel); it != names.end()) {
                if (it->second == "-") {
                    fan.hidden = true;
                } else {
                    fan.name = it->second;
                    fan.configured = true;
                }
            }
            m_fans.push_back(std::move(fan));
        }
    }
}

bool SystemFans::read(std::vector<double> &rpm)
{
    rpm.assign(m_fans.size(), NAN);
    bool appeared = false;
    for (size_t i = 0; i < m_fans.size(); ++i) {
        const std::string text = readLine(m_fans[i].input);
        if (text.empty())
            continue;
        rpm[i] = std::strtod(text.c_str(), nullptr);
        if (rpm[i] > 0 && !m_fans[i].seen) {
            m_fans[i].seen = true;
            appeared = appeared || !m_fans[i].hidden;
        }
    }
    return appeared;
}
