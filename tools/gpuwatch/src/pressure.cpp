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

CpuTimes parseCpuTimes(const std::string &procStat)
{
    CpuTimes t;
    if (procStat.compare(0, 4, "cpu ") != 0)
        return t;
    std::istringstream in(procStat.substr(4, procStat.find('\n') - 4));
    uint64_t v[10] = {};
    int n = 0;
    while (n < 10 && in >> v[n])
        ++n;
    if (n < 4)
        return t;
    // user nice system idle iowait irq softirq steal (guest is in user)
    const uint64_t idle = v[3] + v[4];
    t.total = v[0] + v[1] + v[2] + v[3] + v[4] + v[5] + v[6] + v[7];
    t.busy = t.total - idle;
    t.ok = true;
    return t;
}

std::vector<CpuTimes> parsePerCpuTimes(const std::string &procStat)
{
    std::vector<CpuTimes> out;
    std::istringstream lines(procStat);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.compare(0, 3, "cpu") != 0)
            break;  // the cpu lines come first
        if (line.size() < 4 || line[3] < '0' || line[3] > '9')
            continue;
        const size_t space = line.find(' ');
        if (space == std::string::npos)
            continue;
        const int id = std::atoi(line.c_str() + 3);
        // parseCpuTimes reads an aggregate line, "cpu " and the values.
        const CpuTimes t = parseCpuTimes("cpu " + line.substr(space));
        if (!t.ok || id < 0 || id > 65535)
            continue;
        if (size_t(id) >= out.size())
            out.resize(size_t(id) + 1);
        out[size_t(id)] = t;
    }
    return out;
}

SystemCpu::SystemCpu(std::string path)
    : m_path(std::move(path))
    , m_cores(int(sysconf(_SC_NPROCESSORS_ONLN)))
{
}

double SystemCpu::sample()
{
    const std::string text = readFile(m_path);
    const CpuTimes t = parseCpuTimes(text);
    double cores = NAN;
    if (t.ok && m_last.ok && t.total > m_last.total && t.busy >= m_last.busy)
        cores = double(t.busy - m_last.busy) / double(t.total - m_last.total) * m_cores;
    m_last = t;

    std::vector<CpuTimes> per = parsePerCpuTimes(text);
    m_perCpu.clear();
    if (!m_lastPerCpu.empty()) {
        m_perCpu.assign(per.size(), NAN);
        for (size_t i = 0; i < per.size() && i < m_lastPerCpu.size(); ++i) {
            const CpuTimes &now = per[i], &was = m_lastPerCpu[i];
            if (now.ok && was.ok && now.total > was.total && now.busy >= was.busy)
                m_perCpu[i] = std::min(1.0, double(now.busy - was.busy) / double(now.total - was.total));
        }
    }
    m_lastPerCpu = std::move(per);
    return cores;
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
