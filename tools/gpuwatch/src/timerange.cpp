// SPDX-License-Identifier: MIT
#include "timerange.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

const std::string kMinus = "−";

std::string trim(const std::string &s)
{
    const auto a = s.find_first_not_of(" \t");
    if (a == std::string::npos)
        return {};
    const auto b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

// "1:02:03" → {1, 2, 3}; digits and colons only, every field present.
std::optional<std::vector<long>> fields(const std::string &s)
{
    std::vector<long> out;
    std::string cur;
    for (char c : s + ':') {
        if (c == ':') {
            if (cur.empty() || cur.size() > 6)
                return std::nullopt;
            out.push_back(std::stol(cur));
            cur.clear();
        } else if (c >= '0' && c <= '9') {
            cur += c;
        } else {
            return std::nullopt;
        }
    }
    return out;
}

std::string hms(long total, bool alwaysHours)
{
    char buf[32];
    const long h = total / 3600, m = total / 60 % 60, s = total % 60;
    if (h > 0 || alwaysHours)
        std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", h, m, s);
    else
        std::snprintf(buf, sizeof buf, "%ld:%02ld", m, s);
    return buf;
}

} // namespace

std::string formatDuration(double seconds)
{
    const long total = std::lround(std::max(seconds, 0.0));
    if (total < 60)
        return std::to_string(total) + " s";
    return hms(total, false) + (total < 3600 ? " min" : " h");
}

std::string formatOffset(double age)
{
    const long total = std::lround(std::max(age, 0.0));
    return total == 0 ? std::string("0 s") : kMinus + formatDuration(double(total));
}

std::optional<double> parseOffset(const std::string &text)
{
    std::string s = trim(text);
    if (s.compare(0, kMinus.size(), kMinus) == 0)
        s = s.substr(kMinus.size());
    else if (!s.empty() && s[0] == '-')
        s = s.substr(1);
    s = trim(s);
    // The unit, if any: s, min or h.
    enum { None, Seconds, Minutes, Hours } unit = None;
    auto strip = [&](const std::string &suffix) {
        if (s.size() > suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0) {
            s = trim(s.substr(0, s.size() - suffix.size()));
            return true;
        }
        return false;
    };
    if (strip("min"))
        unit = Minutes;
    else if (strip("s"))
        unit = Seconds;
    else if (strip("h"))
        unit = Hours;
    const auto f = fields(s);
    if (!f || f->empty() || f->size() > 3)
        return std::nullopt;
    const std::vector<long> &v = *f;
    for (size_t i = 1; i < v.size(); ++i) {
        if (v[i] > 59)
            return std::nullopt;
    }
    switch (v.size()) {
    case 1:
        return double(v[0]) * (unit == Minutes ? 60 : unit == Hours ? 3600 : 1);
    case 2:
        // Minutes and seconds; with "h" hours and minutes.
        if (unit == Seconds)
            return std::nullopt;
        return unit == Hours ? double(v[0] * 3600 + v[1] * 60) : double(v[0] * 60 + v[1]);
    default:
        if (unit == Seconds || unit == Minutes)
            return std::nullopt;
        return double(v[0] * 3600 + v[1] * 60 + v[2]);
    }
}

std::string formatClock(int seconds)
{
    return hms(((seconds % 86400) + 86400) % 86400, true);
}

std::optional<int> parseClock(const std::string &text)
{
    const auto f = fields(trim(text));
    if (!f || f->size() < 2 || f->size() > 3)
        return std::nullopt;
    const std::vector<long> &v = *f;
    if (v[0] > 23 || v[1] > 59 || (v.size() == 3 && v[2] > 59))
        return std::nullopt;
    return int(v[0] * 3600 + v[1] * 60 + (v.size() == 3 ? v[2] : 0));
}

std::string checkRange(double oldest, double newest, double history)
{
    if (newest < 0)
        return "The end lies in the future.";
    if (oldest <= newest)
        return "The start must lie before the end.";
    if (oldest > history + 0.5)
        return "The start lies before the kept history (" + formatOffset(history) + ").";
    return {};
}
