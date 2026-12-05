// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// The fields gpuwatch needs from /proc/<pid>/task/<tid>/stat.
struct TaskStat
{
    std::string comm;
    char state = '?';
    int ppid = 0;
    unsigned flags = 0;             // field 9, PF_* (PF_KTHREAD: a kernel thread)
    uint64_t utime = 0, stime = 0;  // clock ticks
    uint64_t startTime = 0;         // clock ticks since boot
    uint64_t majorFaults = 0;       // field 12: faults that read from disk
    uint64_t blkioTicks = 0;        // field 42: waits for block I/O, with task_delayacct
    int processor = -1;             // field 39: the CPU it last ran on
};

// Parses a stat line. The comm is everything between the first "(" and
// the last ")", as it may hold spaces and parentheses itself.
bool parseTaskStat(const std::string &text, TaskStat &out);

// Threads that are no part of the application's own work: overlays,
// capture layers, gpuwatch's layer. They show in lists, marked, but are
// never the busiest thread. Matched case-insensitively by name prefix.
bool isForeignThread(const std::string &name);

// The CPU time of the threads of one process between two samples: which
// thread was busiest, and how many cores the whole process used. A
// thread near 100 % of a core limits the frame rate if it is on the
// frame's path; a sleeping frame limiter shows as low use. Where the
// kernel has schedstat, also the run delay: time a thread was ready but
// waited for a core.
class ThreadCpu
{
public:
    explicit ThreadCpu(std::string proc = "/proc");

    // Follows another process; the start time guards against pid reuse.
    void reset(int pid, uint64_t startTime);

    struct Use
    {
        int tid = 0;
        std::string name;
        double cpu = 0;             // % of one core
        double delay = NAN;         // % of the time waiting for a core
        double majorFaults = 0;     // per second
        double ioWait = NAN;        // % of the time in block I/O, with task_delayacct
        bool foreign = false;       // see isForeignThread()
        int processor = -1;         // the CPU it last ran on
    };
    struct Result
    {
        bool ok = false;            // two samples of the same process
        double busiest = NAN;       // % of one core, of the busiest own thread
        std::string busiestName;
        int busiestTid = 0;
        double busiestDelay = NAN;  // its run delay, %
        int busiestProcessor = -1;  // the CPU it last ran on, -1 unknown
        double process = NAN;       // cores
        int busyThreads = 0;        // own threads at 75 % of a core or more
        std::vector<Use> top;       // the busiest threads, own and foreign
    };
    static constexpr size_t kTop = 16;
    // The shortest time a thread's share is taken over (see sample()).
    static constexpr int64_t kMinWindow = 150'000'000LL;
    // The use since the last sample, each thread over the time between
    // its own two reads (not between the callers' sample times, which may
    // lie a while before the read, nor between two reads of the whole
    // process: either would make a share of a core above 100 %), at
    // least kMinWindow long and at most one core.
    Result sample();
    // Whether block I/O waits per thread are counted (kernel.task_delayacct).
    bool hasIoWait() const { return m_delayacct; }

private:
    struct Thread
    {
        uint64_t cpu_ns = 0;
        uint64_t delay_ns = 0;
        bool haveDelay = false;
        uint64_t majorFaults = 0, blkioTicks = 0;
        int processor = -1;
        std::string comm;
        uint64_t generation = 0;
        int64_t readNs = 0;         // when cpu_ns was read, CLOCK_MONOTONIC
        Use use;                    // its share over the last window
        bool haveUse = false;
    };
    // CPU time of a thread in ns: schedstat when the kernel has it (ns
    // resolution), else utime + stime of stat (clock ticks).
    // Its name too, as it is now; empty where stat could not be read.
    bool readThread(int tid, Thread &t) const;

    std::string m_proc;
    int m_pid = 0;
    uint64_t m_startTime = 0;
    uint64_t m_generation = 0;
    std::map<int, Thread> m_threads;
    bool m_delayacct = false;   // kernel.task_delayacct
};

// A calm list of the busiest threads for a table: values smoothed over a
// few seconds, and rows that keep their places. A thread moves up past the
// one above it only once it is ahead by kMargin points for kHold; new
// threads join at the bottom, threads not seen for kGone leave.
class ThreadRanking
{
public:
    static constexpr double kTau = 3.0;         // s, smoothing
    static constexpr double kMargin = 5.0;      // percentage points
    static constexpr int64_t kHold = 2'000'000'000LL;
    static constexpr int64_t kGone = 2'000'000'000LL;

    struct Row
    {
        int tid = 0;
        std::string name;
        double cpu = NAN;       // smoothed, % of a core
        double delay = NAN;     // smoothed run delay, %
        double majorFaults = NAN;   // smoothed, per second
        double ioWait = NAN;    // smoothed, %
        bool foreign = false;
        int processor = -1;     // the CPU it last ran on
        int64_t aheadSince = 0; // since when it is ahead of the row above
        int64_t seen = 0;
    };

    void update(int64_t now_ns, const std::vector<ThreadCpu::Use> &uses);
    void clear() { m_rows.clear(); m_last = 0; }
    // Top to bottom.
    const std::vector<Row> &rows() const { return m_rows; }

private:
    std::vector<Row> m_rows;
    int64_t m_last = 0;
};

// The CPU time of the other processes of the system between two samples,
// grouped by name: what takes the cores when an application waits for
// one. Kernel threads are grouped without their instance ("kworker").
class ProcessCpu
{
public:
    explicit ProcessCpu(std::string proc = "/proc");

    struct Group
    {
        std::string name;
        int processes = 0;          // that used CPU time in the interval
        double cores = 0;
        bool kernel = false;
    };
    // The busiest groups since the last sample, at most top of them and
    // only those of at least minCores, without the process excludePid and
    // its descendants. Empty on the first sample.
    std::vector<Group> sample(int64_t now_ns, int excludePid, size_t top = 5, double minCores = 0.05);
    // Forgets the last sample, so the next one starts anew.
    void reset();
    // How often a sample is worth it: a scan reads every process's stat.
    static constexpr int64_t kInterval = 1'000'000'000LL;
    int64_t lastNs() const { return m_lastNs; }

    // The name a process is grouped by.
    static std::string groupName(const std::string &comm, bool kernel);

private:
    struct Process
    {
        uint64_t startTime = 0;
        uint64_t ticks = 0;
        uint64_t generation = 0;
    };
    std::string m_proc;
    int64_t m_lastNs = 0;
    uint64_t m_generation = 0;
    std::map<int, Process> m_processes;
};
