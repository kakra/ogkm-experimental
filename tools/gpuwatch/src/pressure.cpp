// SPDX-License-Identifier: MIT
#include "pressure.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include <unistd.h>

namespace {

std::string readFile(const std::string &path)
{
    std::ifstream in(path);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

} // namespace

PressureTotals parsePressure(const std::string &text)
{
    PressureTotals t;
    std::istringstream lines(text);
    std::string line;
    bool some = false;
    while (std::getline(lines, line)) {
        const size_t at = line.find("total=");
        if (at == std::string::npos)
            continue;
        const uint64_t total = std::strtoull(line.c_str() + at + 6, nullptr, 10);
        if (line.compare(0, 5, "some ") == 0) {
            t.some = total;
            some = true;
        } else if (line.compare(0, 5, "full ") == 0) {
            t.full = total;
            t.haveFull = true;
        }
    }
    t.ok = some;
    return t;
}

void PressureSource::setPath(std::string path)
{
    if (path == m_path)
        return;
    m_path = std::move(path);
    m_last = PressureTotals();
    m_lastNs = 0;
}

PressureSource::Share PressureSource::sample(int64_t now_ns)
{
    Share s;
    if (m_path.empty())
        return s;
    const PressureTotals t = parsePressure(readFile(m_path));
    if (!t.ok) {
        m_last = t;
        m_lastNs = 0;
        return s;
    }
    if (m_last.ok && m_lastNs && now_ns > m_lastNs && t.some >= m_last.some) {
        const double elapsed_us = double(now_ns - m_lastNs) / 1e3;
        s.some = std::min(1.0, double(t.some - m_last.some) / elapsed_us);
        if (t.haveFull && m_last.haveFull && t.full >= m_last.full)
            s.full = std::min(1.0, double(t.full - m_last.full) / elapsed_us);
    }
    m_last = t;
    m_lastNs = now_ns;
    return s;
}

std::string cgroupDir(int pid, const std::string &proc, const std::string &sys)
{
    const std::string text = readFile(proc + "/" + std::to_string(pid) + "/cgroup");
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.compare(0, 3, "0::") != 0)
            continue;
        const std::string path = line.substr(3);
        // Relative to another cgroup namespace: not visible here.
        if (path.empty() || path[0] != '/' || path.compare(0, 3, "/..") == 0)
            return {};
        const std::string dir = sys + path;
        if (access((dir + "/io.pressure").c_str(), R_OK) != 0)
            return {};
        return dir;
    }
    return {};
}
