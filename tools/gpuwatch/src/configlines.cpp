// SPDX-License-Identifier: MIT
#include "configlines.h"

#include <sstream>

namespace {

std::string trim(const std::string &s)
{
    const size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos)
        return {};
    return s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

std::string line(const std::string &key, const std::string &value, bool spaced)
{
    return spaced ? key + " = " + value : key + "=" + value;
}

} // namespace

ConfigLines::ConfigLines(const std::string &text)
{
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l))
        m_lines.push_back(l);
}

bool ConfigLines::parse(const std::string &l, std::string &key, std::string &value)
{
    const std::string t = trim(l);
    if (t.empty() || t[0] == '#')
        return false;
    const size_t eq = t.find('=');
    if (eq == std::string::npos)
        return false;
    key = trim(t.substr(0, eq));
    value = trim(t.substr(eq + 1));
    return !key.empty();
}

bool ConfigLines::has(const std::string &key) const
{
    std::string k, v;
    for (const auto &l : m_lines) {
        if (parse(l, k, v) && k == key)
            return true;
    }
    return false;
}

std::string ConfigLines::value(const std::string &key) const
{
    std::string k, v, found;
    for (const auto &l : m_lines) {
        if (parse(l, k, v) && k == key)
            found = v;
    }
    return found;
}

void ConfigLines::set(const std::string &key, const std::string &value, bool spaced)
{
    setValues(key, {value}, spaced);
}

void ConfigLines::remove(const std::string &key)
{
    setValues(key, {});
}

std::vector<std::pair<std::string, std::string>> ConfigLines::entries() const
{
    std::vector<std::pair<std::string, std::string>> out;
    std::string k, v;
    for (const auto &l : m_lines) {
        if (parse(l, k, v))
            out.emplace_back(k, v);
    }
    return out;
}

std::vector<std::string> ConfigLines::values(const std::string &key) const
{
    std::vector<std::string> out;
    std::string k, v;
    for (const auto &l : m_lines) {
        if (parse(l, k, v) && k == key && !v.empty())
            out.push_back(v);
    }
    return out;
}

void ConfigLines::setValues(const std::string &key, const std::vector<std::string> &values, bool spaced)
{
    std::vector<std::string> lines;
    bool placed = false;
    std::string k, v;
    for (const auto &l : m_lines) {
        if (!parse(l, k, v) || k != key) {
            lines.push_back(l);
            continue;
        }
        if (placed)
            continue;
        for (const auto &value : values)
            lines.push_back(line(key, value, spaced));
        placed = true;
    }
    if (!placed) {
        for (const auto &value : values)
            lines.push_back(line(key, value, spaced));
    }
    m_lines = std::move(lines);
}

std::string ConfigLines::text() const
{
    std::string out;
    for (const auto &l : m_lines)
        out += l + "\n";
    return out;
}
