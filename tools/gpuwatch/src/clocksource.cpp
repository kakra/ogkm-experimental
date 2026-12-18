// SPDX-License-Identifier: MIT
#include "clocksource.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace clocksource {

namespace {

bool line(const std::string &path, std::string &out)
{
    std::ifstream in(path);
    return bool(std::getline(in, out));
}

} // namespace

Info read(const std::string &dir)
{
    Info info;
    std::string available;
    if (!line(dir + "/current_clocksource", info.current) || info.current.empty())
        return Info();
    info.read = true;
    while (!info.current.empty() && std::isspace(static_cast<unsigned char>(info.current.back())))
        info.current.pop_back();
    if (line(dir + "/available_clocksource", available)) {
        std::istringstream words(available);
        std::string w;
        while (words >> w)
            info.available.push_back(w);
    }
    return info;
}

Problem problemOf(const Info &info, bool x86)
{
    if (!x86 || !info.read || info.current == "tsc")
        return Problem::None;
    const bool tsc = std::find(info.available.begin(), info.available.end(), "tsc") != info.available.end();
    return tsc ? Problem::NotTsc : Problem::TscUnstable;
}

} // namespace clocksource
