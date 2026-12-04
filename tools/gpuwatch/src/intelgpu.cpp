// SPDX-License-Identifier: MIT
#include "intelgpu.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace {

// The first line of a file; false (errno set) if it cannot be read.
bool readLine(const std::string &path, std::string &out)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    char buf[128];
    const ssize_t n = ::read(fd, buf, sizeof buf - 1);
    const int err = errno;
    ::close(fd);
    if (n < 0) {
        errno = err;
        return false;
    }
    out.assign(buf, size_t(n));
    const size_t end = out.find('\n');
    if (end != std::string::npos)
        out.resize(end);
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

bool exists(const std::string &path)
{
    return ::access(path.c_str(), F_OK) == 0;
}

std::vector<std::string> listDir(const std::string &dir)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(dir.c_str())) {
        while (dirent *e = readdir(d)) {
            if (e->d_name[0] != '.')
                names.emplace_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(names.begin(), names.end());
    return names;
}

int64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

} // namespace

void IntelGpu::add(const std::string &path, Kind kind, const char *type, const char *attr, const char *label,
                   const char *unit, double scale)
{
    HwmonSensor s;
    s.file = path;
    s.type = type;
    s.attr = attr;
    s.label = label;
    s.unit = unit;
    s.scale = scale;
    m_sensors.push_back(std::move(s));
    Source src;
    src.path = path;
    src.kind = kind;
    src.scale = scale;
    m_sources.push_back(std::move(src));
}

bool IntelGpu::open(const std::string &card, const std::string &driver, const std::string &sys, bool integrated,
                    std::string &error, const std::string &pdev, const std::string &proc)
{
    m_card = card;
    m_driver = driver;
    m_sensors.clear();
    m_sources.clear();
    m_powerProblem.clear();

    // Clocks and RC6 of the first GT (the render GT; media GTs come later).
    std::string act, max, idle;
    if (driver == "xe") {
        const std::string gt = card + "/device/tile0/gt0";
        act = gt + "/freq0/act_freq";
        max = gt + "/freq0/rp0_freq";
        idle = gt + "/gtidle/idle_residency_ms";
    } else {
        act = card + "/gt_act_freq_mhz";
        max = card + "/gt_RP0_freq_mhz";
        idle = card + "/power/rc6_residency_ms";
        if (!exists(idle))
            idle = card + "/gt/gt0/rc6_residency_ms";
    }
    if (exists(act))
        add(act, Kind::Value, "freq", "input", "gpu", "MHz");
    if (exists(max))
        add(max, Kind::Value, "freq", "max", "gpu", "MHz");
    if (exists(idle))
        add(idle, Kind::IdleMs, "busy", "input", "gpu", "%");

    // RAPL's uncore zone of the package: the integrated GPU.
    if (integrated) {
        const std::string powercap = sys + "/class/powercap";
        std::string energy;
        for (const std::string &zone : listDir(powercap)) {
            // Sub-zones of the first package, "intel-rapl:0:1".
            if (zone.compare(0, 13, "intel-rapl:0:") != 0)
                continue;
            std::string name;
            if (readLine(powercap + '/' + zone + "/name", name) && name == "uncore") {
                energy = powercap + '/' + zone + "/energy_uj";
                readNumber(powercap + '/' + zone + "/max_energy_range_uj", m_energyRange);
                break;
            }
        }
        if (energy.empty()) {
            m_powerProblem = exists(powercap) ? "no RAPL uncore zone in /sys/class/powercap"
                                              : "no /sys/class/powercap (kernel without CONFIG_POWERCAP or "
                                                "CONFIG_INTEL_RAPL)";
        } else {
            std::string text;
            if (readLine(energy, text))
                add(energy, Kind::EnergyUj, "power", "input", "gpu", "W");
            else if (errno == EACCES || errno == EPERM)
                m_powerProblem = "energy_uj of the uncore zone is readable by root only";
            else
                m_powerProblem = std::string("energy_uj: ") + std::strerror(errno);
        }
    }

    // The clients' memory, where the kernel's fdinfo has it (older
    // kernels have the engines' times only), and the engines' shares;
    // both where a client is there to tell.
    m_clients.reset();
    m_totals = nullptr;
    if (!pdev.empty() && !m_sensors.empty()) {
        m_clients = std::make_unique<DrmClients>(pdev, proc);
        m_clients->discover();
        const DrmClients::Totals &found = m_clients->totals();
        m_totals = &found;
        if (found.memory)
            add(proc + "/*/fdinfo", Kind::ClientMemory, "vram", "input", "used", "GiB", 1.0 / (1u << 30));
        for (const char *engine : {"render", "video", "video-enhance", "copy"}) {
            if (!found.engineNs.count(engine))
                continue;
            add(proc + "/*/fdinfo", Kind::ClientEngine, "busy", "input", engine, "%");
            m_sources.back().path = engine;
        }
        if (!found.memory && m_sources.back().kind != Kind::ClientEngine) {
            m_clients.reset();
            m_totals = nullptr;
        }
    }

    if (m_sensors.empty()) {
        error = card + ": no clock or RC6 files of " + driver;
        return false;
    }
    return true;
}

void IntelGpu::read(std::vector<double> &values)
{
    if (m_clients && !m_clients->started())
        m_clients->start();
    readAt(values, monotonicNs());
}

void IntelGpu::readAt(std::vector<double> &values, int64_t now_ns)
{
    values.assign(m_sources.size(), NAN);
    if (m_clients)
        m_totals = &m_clients->sample(now_ns);
    for (size_t i = 0; i < m_sources.size(); ++i) {
        Source &s = m_sources[i];
        if (s.kind == Kind::ClientMemory) {
            if (m_totals->memory)
                values[i] = double(m_totals->residentBytes()) * s.scale;
            continue;
        }
        if (s.kind == Kind::ClientEngine) {
            values[i] = m_totals->busyOf(s.path);
            continue;
        }
        uint64_t raw = 0;
        if (!readNumber(s.path, raw)) {
            s.haveLast = false;
            continue;
        }
        if (s.kind == Kind::Value) {
            values[i] = double(raw) * s.scale;
            continue;
        }
        const double dt = double(now_ns - s.lastNs);
        if (s.haveLast && dt > 0) {
            if (s.kind == Kind::IdleMs) {
                // Out of RC6: the part of the interval not spent idle.
                const double idle = raw >= s.last ? double(raw - s.last) * 1e6 : NAN;
                if (!std::isnan(idle))
                    values[i] = std::clamp(100.0 * (1.0 - idle / dt), 0.0, 100.0);
            } else {
                // µJ over ns; the counter wraps at max_energy_range_uj.
                if (raw >= s.last)
                    values[i] = double(raw - s.last) * 1e3 / dt;
                else if (m_energyRange > s.last)
                    values[i] = double(m_energyRange - s.last + raw) * 1e3 / dt;
            }
        }
        s.last = raw;
        s.lastNs = now_ns;
        s.haveLast = true;
    }
}
