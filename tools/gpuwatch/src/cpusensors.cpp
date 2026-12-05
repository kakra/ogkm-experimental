// SPDX-License-Identifier: MIT
#include "cpusensors.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace {

// The first line of a small sysfs file; false if it can't be read, with
// errno set.
bool readLine(const std::string &path, std::string &out)
{
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    char buf[256];
    const ssize_t n = read(fd, buf, sizeof(buf) - 1);
    const int err = errno;
    close(fd);
    if (n < 0) {
        errno = err;
        return false;
    }
    out.assign(buf, size_t(n));
    while (!out.empty() && (out.back() == '\n' || out.back() == ' '))
        out.pop_back();
    return true;
}

bool readNumber(const std::string &path, uint64_t &out)
{
    std::string text;
    if (!readLine(path, text) || text.empty())
        return false;
    char *end = nullptr;
    out = std::strtoull(text.c_str(), &end, 10);
    return end != text.c_str();
}

double readMilli(const std::string &path)
{
    std::string text;
    if (path.empty() || !readLine(path, text) || text.empty())
        return NAN;
    return std::strtod(text.c_str(), nullptr) / 1000.0;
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
    std::sort(names.begin(), names.end());
    return names;
}

} // namespace

std::vector<int> parseCpuList(const std::string &text)
{
    std::vector<int> cpus;
    const char *p = text.c_str();
    while (*p) {
        char *end = nullptr;
        const long first = std::strtol(p, &end, 10);
        if (end == p)
            break;
        long last = first;
        p = end;
        if (*p == '-') {
            last = std::strtol(p + 1, &end, 10);
            if (end == p + 1)
                break;
            p = end;
        }
        for (long c = first; c <= last && c - first < 4096; ++c)
            cpus.push_back(int(c));
        while (*p == ',' || *p == ' ' || *p == '\n')
            ++p;
    }
    return cpus;
}

CpuSensors::CpuSensors(std::string sys)
    : m_sys(std::move(sys))
{
    // coretemp: "Package id 0" and "Core N" labels. k10temp and
    // zenpower: "Tctl" (the control temperature, with an offset on some
    // older Ryzens), "Tdie" (without it, where there is one) and "TccdN"
    // per core complex die.
    const std::string hwmon = m_sys + "/class/hwmon";
    for (const std::string &dev : listDir(hwmon)) {
        std::string name;
        if (!readLine(hwmon + "/" + dev + "/name", name)
            || (name != "coretemp" && name != "k10temp" && name != "zenpower"))
            continue;
        const std::string dir = hwmon + "/" + dev;
        std::string tctl;
        for (const std::string &file : listDir(dir)) {
            if (file.compare(0, 4, "temp") != 0 || file.size() < 7 || file.compare(file.size() - 6, 6, "_label") != 0)
                continue;
            std::string label;
            if (!readLine(dir + "/" + file, label))
                continue;
            const std::string input = dir + "/" + file.substr(0, file.size() - 6) + "_input";
            if (label.compare(0, 8, "Package ") == 0 || label == "Tdie") {
                if (m_package.empty())
                    m_package = input;
            } else if (label == "Tctl") {
                tctl = input;
            } else if (label.compare(0, 5, "Core ") == 0 || label.compare(0, 4, "Tccd") == 0) {
                m_cores.push_back(input);
            }
        }
        if (m_package.empty())
            m_package = tctl;
        m_tempSource = name;
        break;      // the first package
    }

    // Logical CPUs and their throttle counters.
    const std::string cpus = m_sys + "/devices/system/cpu";
    std::string online;
    std::vector<int> ids;
    if (readLine(cpus + "/online", online))
        ids = parseCpuList(online);
    for (int id : ids) {
        Cpu cpu;
        cpu.id = id;
        cpu.dir = cpus + "/cpu" + std::to_string(id);
        m_cpus.push_back(cpu);
    }
    uint64_t v = 0;
    m_haveThrottle = !m_cpus.empty()
                     && readNumber(m_cpus.front().dir + "/thermal_throttle/package_throttle_count", v);

    // Hybrid CPUs: P-cores and E-cores as their own PMUs.
    std::string list;
    if (readLine(m_sys + "/devices/cpu_core/cpus", list))
        m_core = parseCpuList(list);
    if (readLine(m_sys + "/devices/cpu_atom/cpus", list))
        m_atom = parseCpuList(list);
    // Physical cores: a core's threads share its core_id.
    auto cores = [&](const std::vector<int> &ids) {
        std::vector<std::string> seen;
        for (int id : ids) {
            std::string core, package;
            const std::string topo = cpus + "/cpu" + std::to_string(id) + "/topology/";
            if (!readLine(topo + "core_id", core))
                continue;
            readLine(topo + "physical_package_id", package);
            const std::string key = package + ":" + core;
            if (std::find(seen.begin(), seen.end(), key) == seen.end())
                seen.push_back(key);
        }
        return int(seen.size());
    };
    if (!m_atom.empty()) {
        m_pCores = cores(m_core);
        m_eCores = cores(m_atom);
    }

    // RAPL: the package zone of intel-rapl (also used for AMD's RAPL).
    const std::string powercap = m_sys + "/class/powercap";
    for (const std::string &zone : listDir(powercap)) {
        if (zone.compare(0, 11, "intel-rapl:") != 0 || zone.find(':', 11) != std::string::npos)
            continue;
        std::string name;
        if (!readLine(powercap + "/" + zone + "/name", name) || name.compare(0, 7, "package") != 0)
            continue;
        m_energy = powercap + "/" + zone + "/energy_uj";
        readNumber(powercap + "/" + zone + "/max_energy_range_uj", m_energyRange);
        // The limits by name: long_term (PL1), short_term (PL2).
        for (int c = 0; c < 4; ++c) {
            const std::string prefix = powercap + "/" + zone + "/constraint_" + std::to_string(c) + "_";
            std::string cname;
            uint64_t uw = 0;
            if (!readLine(prefix + "name", cname) || !readNumber(prefix + "power_limit_uw", uw) || uw == 0)
                continue;
            if (cname == "long_term")
                m_pl1 = double(uw) / 1e6;
            else if (cname == "short_term")
                m_pl2 = double(uw) / 1e6;
        }
        break;
    }
    if (m_energy.empty()) {
        m_powerProblem = "no RAPL package zone in /sys/class/powercap";
    } else {
        std::string text;
        if (readLine(m_energy, text)) {
            m_powerReadable = true;
        } else if (errno == EACCES || errno == EPERM) {
            m_powerProblem = "energy_uj is readable by root only (the kernel's default since "
                             "CVE-2020-8694)";
        } else {
            m_powerProblem = std::string("energy_uj: ") + std::strerror(errno);
        }
    }
}

CpuSensors::CoreType CpuSensors::coreType(int cpu) const
{
    if (std::find(m_core.begin(), m_core.end(), cpu) != m_core.end() && !m_atom.empty())
        return CoreType::Performance;
    if (std::find(m_atom.begin(), m_atom.end(), cpu) != m_atom.end())
        return CoreType::Efficient;
    return CoreType::Unknown;
}

CpuSensors::Sample CpuSensors::sample(int64_t now_ns)
{
    Sample s;
    s.packageTemp = readMilli(m_package);
    for (const std::string &core : m_cores) {
        const double t = readMilli(core);
        if (!std::isnan(t) && !(t <= s.maxCoreTemp))
            s.maxCoreTemp = t;
    }

    const double seconds = m_lastNs && now_ns > m_lastNs ? double(now_ns - m_lastNs) / 1e9 : 0;
    m_lastNs = now_ns;

    // Clocks.
    double sum = 0;
    int n = 0;
    int lastId = -1;
    for (const Cpu &cpu : m_cpus)
        lastId = std::max(lastId, cpu.id);
    s.cpuClock.assign(size_t(lastId + 1), NAN);
    for (const Cpu &cpu : m_cpus) {
        uint64_t khz = 0;
        if (!readNumber(cpu.dir + "/cpufreq/scaling_cur_freq", khz))
            continue;
        const double mhz = double(khz) / 1000.0;
        s.cpuClock[size_t(cpu.id)] = mhz;
        sum += mhz;
        ++n;
        if (!(mhz <= s.clockMax))
            s.clockMax = mhz;
    }
    if (n)
        s.clockMean = sum / n;

    // Throttling: the package counters are the same on every CPU of the
    // package, the core counters shared by the siblings of a core.
    if (m_haveThrottle) {
        const std::string pkg = m_cpus.front().dir + "/thermal_throttle/package_throttle_";
        uint64_t count = 0, ms = 0;
        if (readNumber(pkg + "count", count) && readNumber(pkg + "total_time_ms", ms)) {
            if (m_havePackage && seconds > 0) {
                s.packageThrottled = count > m_packageCount;
                s.packageThrottle = std::clamp(double(ms - m_packageMs) / 1000.0 / seconds, 0.0, 1.0);
            }
            m_packageCount = count;
            m_packageMs = ms;
            m_havePackage = true;
        }
        s.cpuThrottled.assign(m_cpus.size(), false);
        double worst = seconds > 0 ? 0.0 : NAN;
        for (size_t i = 0; i < m_cpus.size(); ++i) {
            Cpu &cpu = m_cpus[i];
            const std::string core = cpu.dir + "/thermal_throttle/core_throttle_";
            if (!readNumber(core + "count", count) || !readNumber(core + "total_time_ms", ms))
                continue;
            if (cpu.have && seconds > 0) {
                s.cpuThrottled[i] = count > cpu.coreCount;
                s.coreThrottled = s.coreThrottled || s.cpuThrottled[i];
                worst = std::max(worst, double(ms - cpu.coreMs) / 1000.0 / seconds);
            }
            cpu.coreCount = count;
            cpu.coreMs = ms;
            cpu.have = true;
        }
        s.coreThrottle = std::isnan(worst) ? NAN : std::clamp(worst, 0.0, 1.0);
    }

    // Package power from the energy counter, which wraps at
    // max_energy_range_uj.
    if (m_powerReadable) {
        uint64_t uj = 0;
        if (readNumber(m_energy, uj)) {
            if (m_haveEnergy && seconds > 0) {
                const uint64_t delta = uj >= m_lastEnergy ? uj - m_lastEnergy
                                       : m_energyRange    ? m_energyRange - m_lastEnergy + uj
                                                          : 0;
                s.power = double(delta) / 1e6 / seconds;
                // At a limit within 3 %; between PL1 and PL2 it boosts.
                if (s.power >= 0.97 * m_pl2) {
                    s.powerLimited = true;
                    s.powerLimit = m_pl2;
                } else if (std::abs(s.power - m_pl1) <= 0.03 * m_pl1) {
                    s.powerLimited = true;
                    s.powerLimit = m_pl1;
                }
            }
            m_lastEnergy = uj;
            m_haveEnergy = true;
        }
    }
    return s;
}

std::string CpuSensors::modelName(const std::string &cpuinfo)
{
    const size_t key = cpuinfo.find("model name");
    if (key == std::string::npos)
        return {};
    const size_t colon = cpuinfo.find(':', key);
    const size_t end = cpuinfo.find('\n', key);
    if (colon == std::string::npos || colon > end)
        return {};
    std::string name = cpuinfo.substr(colon + 1, end == std::string::npos ? std::string::npos : end - colon - 1);
    auto erase = [&](const std::string &what) {
        for (size_t at; (at = name.find(what)) != std::string::npos;)
            name.erase(at, what.size());
    };
    for (const char *mark : {"(R)", "(TM)", "(tm)", " CPU", " Processor"})
        erase(mark);
    // "@ 3.60GHz" and a leading "12th Gen ".
    if (const size_t at = name.find(" @"); at != std::string::npos)
        name.erase(at);
    if (const size_t gen = name.find(" Gen "); gen != std::string::npos && gen < 8)
        name.erase(0, gen + 5);
    // Single spaces, none at the ends.
    std::string out;
    for (char c : name) {
        if (c == ' ' && (out.empty() || out.back() == ' '))
            continue;
        out += c;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}
