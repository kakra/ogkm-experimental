// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

// Pressure stall information (PSI) of the kernel, from /proc/pressure/*
// or a cgroup's *.pressure file:
//   some avg10=0.00 avg60=0.00 avg300=0.00 total=12345
//   full avg10=0.00 avg60=0.00 avg300=0.00 total=6789
// total is the time in µs that some (or all) tasks stalled on the
// resource; its increase between two samples gives a share of time that
// follows gpuwatch's samples rather than the kernel's 10 s average.
struct PressureTotals
{
    bool ok = false;
    uint64_t some = 0, full = 0;    // µs
    bool haveFull = false;          // cpu has no full line on older kernels
};

PressureTotals parsePressure(const std::string &text);

// One pressure file, sampled.
class PressureSource
{
public:
    void setPath(std::string path);
    const std::string &path() const { return m_path; }

    struct Share
    {
        double some = NAN, full = NAN;  // share of the time, 0..1
    };
    Share sample(int64_t now_ns);

private:
    std::string m_path;
    PressureTotals m_last;
    int64_t m_lastNs = 0;
};

// The busy cores of the whole system from the first line of /proc/stat
// ("cpu user nice system idle iowait irq softirq steal …"), between two
// samples.
struct CpuTimes
{
    bool ok = false;
    uint64_t busy = 0, total = 0;   // clock ticks
};
CpuTimes parseCpuTimes(const std::string &procStat);

class SystemCpu
{
public:
    explicit SystemCpu(std::string path = "/proc/stat");
    // Cores busy since the last sample; NaN on the first.
    double sample();
    int cores() const { return m_cores; }

private:
    std::string m_path;
    CpuTimes m_last;
    int m_cores;
};

// The cgroup v2 directory of a process under /sys/fs/cgroup, from
// /proc/<pid>/cgroup ("0::/user.slice/…"). Empty when the process is in
// no cgroup this gpuwatch can see, e.g. outside its cgroup namespace.
std::string cgroupDir(int pid, const std::string &proc = "/proc",
                      const std::string &sys = "/sys/fs/cgroup");
