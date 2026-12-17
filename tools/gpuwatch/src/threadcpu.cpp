// SPDX-License-Identifier: MIT
#include "threadcpu.h"

#include "bottleneck.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <dirent.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

namespace {

int64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1'000'000'000 + ts.tv_nsec;
}

bool readSmall(const std::string &path, std::string &out)
{
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    char buf[1024];
    const ssize_t n = read(fd, buf, sizeof(buf));
    close(fd);
    if (n <= 0)
        return false;
    out.assign(buf, size_t(n));
    return true;
}

} // namespace

bool parseTaskStat(const std::string &text, TaskStat &out)
{
    const size_t open = text.find('(');
    const size_t close = text.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open)
        return false;
    out.comm = text.substr(open + 1, close - open - 1);
    // Fields from 3 (state) on, separated by single spaces.
    const char *p = text.c_str() + close + 1;
    uint64_t fields[43] = {};
    int field = 3;
    while (*p && field <= 42) {
        while (*p == ' ')
            ++p;
        if (!*p)
            break;
        if (field == 3)
            out.state = *p;
        else
            fields[field] = std::strtoull(p, nullptr, 10);
        while (*p && *p != ' ' && *p != '\n')
            ++p;
        ++field;
    }
    if (field <= 22)
        return false;
    out.ppid = int(fields[4]);
    out.flags = unsigned(fields[9]);
    out.utime = fields[14];
    out.stime = fields[15];
    out.startTime = fields[22];
    out.majorFaults = fields[12];
    out.blkioTicks = fields[42];    // 0 where the kernel has fewer fields
    out.processor = field > 39 ? int(fields[39]) : -1;
    return true;
}

bool isForeignThread(const std::string &name)
{
    static const char *const prefixes[] = {
        "mangohud",         // MangoHud's own threads
        "obs-vkcapture", "obs_vkcapture", "obs-glcapture",
        "gpuwatch",
        "GameOverlay",      // Steam overlay
        "steamwebhelper",
    };
    for (const char *prefix : prefixes) {
        const size_t n = std::strlen(prefix);
        if (name.size() >= n
            && std::equal(prefix, prefix + n, name.begin(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a))
                          == std::tolower(static_cast<unsigned char>(b));
               }))
            return true;
    }
    return false;
}

ThreadCpu::ThreadCpu(std::string proc)
    : m_proc(std::move(proc))
{
}

void ThreadCpu::reset(int pid, uint64_t startTime)
{
    // Block I/O waits per task are only counted with delay accounting on.
    std::string text;
    m_delayacct = readSmall("/proc/sys/kernel/task_delayacct", text) && !text.empty() && text[0] == '1';
    m_pid = pid;
    m_startTime = startTime;
    m_threads.clear();
}

bool ThreadCpu::readThread(int tid, Thread &t) const
{
    const std::string dir = m_proc + "/" + std::to_string(m_pid) + "/task/" + std::to_string(tid);
    std::string text;
    // schedstat: time on a CPU, time waiting on a run queue (both ns),
    // timeslices.
    if (readSmall(dir + "/schedstat", text)) {
        char *end = nullptr;
        t.cpu_ns = std::strtoull(text.c_str(), &end, 10);
        t.delay_ns = std::strtoull(end, nullptr, 10);
        t.haveDelay = true;
        t.readNs = monotonicNs();
    }
    // stat for the name and the major faults and block I/O waits.
    if (!readSmall(dir + "/stat", text))
        return t.haveDelay;
    TaskStat stat;
    if (!parseTaskStat(text, stat))
        return false;
    // Every time: threads name themselves after they start
    // (pthread_setname_np), often after the first sample.
    t.comm = stat.comm;
    t.majorFaults = stat.majorFaults;
    t.blkioTicks = stat.blkioTicks;
    t.processor = stat.processor;
    if (!t.haveDelay) {
        static const long hz = sysconf(_SC_CLK_TCK);
        t.cpu_ns = (stat.utime + stat.stime) * uint64_t(1'000'000'000 / (hz > 0 ? hz : 100));
        t.readNs = monotonicNs();
    }
    return true;
}

ThreadCpu::Result ThreadCpu::sample()
{
    Result r;
    if (m_pid <= 0)
        return r;
    // Still the same process?
    std::string text;
    TaskStat process;
    if (!readSmall(m_proc + "/" + std::to_string(m_pid) + "/stat", text) || !parseTaskStat(text, process)
        || process.startTime != m_startTime) {
        m_threads.clear();
        return r;
    }

    const uint64_t generation = ++m_generation;
    // Each thread over the time between its own two reads: gpuwatch can be
    // held up between reading one thread and the next (a stall of the
    // whole system), and a share over another interval could exceed a
    // core.
    //
    // schedstat's run time is the kernel's sum_exec_runtime as it stands:
    // for a thread on a CPU it lags until the scheduler next accounts it,
    // at the latest on the CPU's next tick, and after a stall in which the
    // tick was held off it comes in one piece. Over two reads only a few
    // ms apart (a late sample followed by one on time) that lag alone
    // exceeds the interval. So a thread's share is taken over at least
    // kMinWindow; a sample sooner after its last read shows the previous
    // share again. And no thread is shown above one core: run time
    // accounted late belongs to an earlier interval, which we can't tell.
    double total = 0;
    std::vector<Use> uses;
    if (DIR *dir = opendir((m_proc + "/" + std::to_string(m_pid) + "/task").c_str())) {
        while (dirent *e = readdir(dir)) {
            if (e->d_name[0] < '0' || e->d_name[0] > '9')
                continue;
            const int tid = std::atoi(e->d_name);
            auto it = m_threads.find(tid);
            const bool known = it != m_threads.end();
            Thread t;
            if (!readThread(tid, t) || (!known && t.comm.empty()))
                continue;
            if (known) {
                Thread &last = it->second;
                if (t.comm.empty())     // stat unreadable this time
                    t.comm = last.comm;
                const double elapsed = double(t.readNs - last.readNs);
                if (elapsed < double(kMinWindow) && t.cpu_ns >= last.cpu_ns) {
                    // Too soon: the last share again, the last read stays.
                    if (last.haveUse) {
                        Use u = last.use;
                        u.name = t.comm;
                        u.foreign = isForeignThread(t.comm);
                        u.processor = t.processor;
                        total += u.cpu / 100.0;
                        uses.push_back(std::move(u));
                    }
                    last.comm = t.comm;
                    last.processor = t.processor;
                    last.generation = generation;
                    continue;
                }
                if (elapsed > 0 && t.cpu_ns >= last.cpu_ns) {
                    const double delta = double(t.cpu_ns - last.cpu_ns);
                    Use u;
                    u.tid = tid;
                    u.name = t.comm;
                    u.cpu = std::min(100.0, 100.0 * delta / elapsed);
                    total += u.cpu / 100.0;
                    if (t.haveDelay && last.haveDelay && t.delay_ns >= last.delay_ns)
                        u.delay = std::min(100.0, 100.0 * double(t.delay_ns - last.delay_ns) / elapsed);
                    if (t.majorFaults >= last.majorFaults)
                        u.majorFaults = double(t.majorFaults - last.majorFaults) * 1e9 / elapsed;
                    if (m_delayacct && t.blkioTicks >= last.blkioTicks) {
                        static const long hz = sysconf(_SC_CLK_TCK);
                        u.ioWait = 100.0 * double(t.blkioTicks - last.blkioTicks) * 1e9
                                   / double(hz > 0 ? hz : 100) / elapsed;
                    }
                    u.foreign = isForeignThread(t.comm);
                    u.processor = t.processor;
                    t.use = u;
                    t.haveUse = true;
                    uses.push_back(std::move(u));
                }
            }
            t.generation = generation;
            m_threads[tid] = std::move(t);
        }
        closedir(dir);
    }
    // Threads that ended.
    for (auto it = m_threads.begin(); it != m_threads.end();) {
        if (it->second.generation != generation)
            it = m_threads.erase(it);
        else
            ++it;
    }
    if (!uses.empty()) {
        std::sort(uses.begin(), uses.end(), [](const Use &a, const Use &b) { return a.cpu > b.cpu; });
        r.ok = true;
        r.process = total;
        for (const Use &u : uses) {
            if (!u.foreign && u.cpu >= 75.0)
                ++r.busyThreads;
            r.majorFaults += u.majorFaults;
        }
        r.busiest = 0;
        for (const Use &u : uses) {
            if (!u.foreign) {
                r.busiest = u.cpu;
                r.busiestName = u.name;
                r.busiestTid = u.tid;
                r.busiestDelay = u.delay;
                r.busiestProcessor = u.processor;
                break;
            }
        }
        uses.resize(std::min(uses.size(), kTop));
        r.top = std::move(uses);
    }
    return r;
}

void ThreadRanking::update(int64_t now_ns, const std::vector<ThreadCpu::Use> &uses, bool judged)
{
    const double dt = m_last ? double(now_ns - m_last) / 1e9 : 0;
    m_last = now_ns;
    const double alpha = dt > 0 ? 1.0 - std::exp(-dt / kTau) : 1.0;
    auto smooth = [alpha](double &value, double x) {
        if (std::isnan(x))
            return;
        value = std::isnan(value) ? x : value + alpha * (x - value);
    };
    for (const ThreadCpu::Use &u : uses) {
        auto it = std::find_if(m_rows.begin(), m_rows.end(), [&](const Row &r) { return r.tid == u.tid; });
        if (it == m_rows.end()) {
            Row r;
            r.tid = u.tid;
            r.name = u.name;
            r.foreign = u.foreign;
            m_rows.push_back(r);
            it = m_rows.end() - 1;
        }
        // A thread that renamed itself: its row follows.
        it->name = u.name;
        it->foreign = u.foreign;
        smooth(it->cpu, u.cpu);
        smooth(it->delay, u.delay);
        smooth(it->majorFaults, u.majorFaults);
        smooth(it->ioWait, u.ioWait);
        it->processor = u.processor;
        it->seen = now_ns;
    }
    if (judged)
        updateShare(dt, uses);
    m_rows.erase(std::remove_if(m_rows.begin(), m_rows.end(),
                                [&](const Row &r) { return now_ns - r.seen > kGone; }),
                 m_rows.end());
    // One step up at a time for a row that stayed ahead long enough.
    for (size_t i = 1; i < m_rows.size(); ++i) {
        Row &below = m_rows[i];
        const Row &above = m_rows[i - 1];
        const bool ahead = below.cpu > (std::isnan(above.cpu) ? -1 : above.cpu) + kMargin;
        if (!ahead) {
            below.aheadSince = 0;
            continue;
        }
        if (!below.aheadSince)
            below.aheadSince = now_ns;
        if (now_ns - below.aheadSince >= kHold) {
            below.aheadSince = 0;
            std::swap(m_rows[i - 1], m_rows[i]);
        }
    }
}

void ThreadRanking::updateShare(double dt, const std::vector<ThreadCpu::Use> &uses)
{
    // Which threads limit in this sample: the busiest own one if it holds
    // a core, and those within the margin of it, each a part.
    double top = -1;
    for (const ThreadCpu::Use &u : uses) {
        if (!u.foreign && u.cpu > top)
            top = u.cpu;
    }
    std::vector<int> limiting;
    if (top >= bottleneck::kThreadBusy) {
        for (const ThreadCpu::Use &u : uses) {
            if (!u.foreign && u.cpu >= top - kMargin)
                limiting.push_back(u.tid);
        }
    }
    // Every sample of equal weight, the older ones fading with kShareTau;
    // the weight of all samples divides, so the first ones are not drawn
    // towards 0 and a row that joined later counts the samples before it
    // as ones it did not limit (it was not among the busiest then).
    const double keep = std::exp(-dt / kShareTau);
    m_shareWeight = m_shareWeight * keep + 1;
    for (Row &r : m_rows) {
        const bool limits = std::find(limiting.begin(), limiting.end(), r.tid) != limiting.end();
        r.shareSum = r.shareSum * keep + (limits ? 1.0 / double(limiting.size()) : 0.0);
        r.busiestShare = 100 * r.shareSum / m_shareWeight;
    }
}

ProcessCpu::ProcessCpu(std::string proc)
    : m_proc(std::move(proc))
{
}

void ProcessCpu::reset()
{
    m_processes.clear();
    m_lastNs = 0;
}

std::string ProcessCpu::groupName(const std::string &comm, bool kernel)
{
    if (!kernel)
        return comm;
    // "kworker/u64:3+events_unbound", "ksoftirqd/7", "irq/125-nvidia"
    const size_t end = comm.find_first_of("/+:");
    return end == std::string::npos || end == 0 ? comm : comm.substr(0, end);
}

std::vector<ProcessCpu::Group> ProcessCpu::sample(int64_t now_ns, int excludePid, size_t top, double minCores)
{
    struct Seen
    {
        int pid, ppid;
        std::string comm;
        bool kernel;
        uint64_t delta;
    };
    std::vector<Seen> seen;
    const bool haveLast = m_lastNs > 0 && now_ns > m_lastNs;
    const double seconds = haveLast ? double(now_ns - m_lastNs) / 1e9 : 0;
    ++m_generation;
    if (DIR *dir = opendir(m_proc.c_str())) {
        std::string text;
        TaskStat stat;
        while (const dirent *e = readdir(dir)) {
            if (!std::isdigit(static_cast<unsigned char>(e->d_name[0])))
                continue;
            const int pid = std::atoi(e->d_name);
            if (!readSmall(m_proc + "/" + e->d_name + "/stat", text) || !parseTaskStat(text, stat))
                continue;
            const uint64_t ticks = stat.utime + stat.stime;
            Process &p = m_processes[pid];
            uint64_t delta = 0;
            if (p.generation && p.startTime == stat.startTime && ticks >= p.ticks)
                delta = ticks - p.ticks;
            p = {stat.startTime, ticks, m_generation};
            seen.push_back({pid, stat.ppid, stat.comm, (stat.flags & 0x00200000u) != 0, delta});
        }
        closedir(dir);
    }
    for (auto it = m_processes.begin(); it != m_processes.end();)
        it = it->second.generation == m_generation ? std::next(it) : m_processes.erase(it);
    m_lastNs = now_ns;
    if (!haveLast)
        return {};

    // The excluded process and its descendants.
    std::vector<int> excluded;
    if (excludePid > 0)
        excluded.push_back(excludePid);
    for (size_t i = 0; i < excluded.size(); ++i) {
        for (const Seen &s : seen) {
            if (s.ppid == excluded[i] && std::find(excluded.begin(), excluded.end(), s.pid) == excluded.end())
                excluded.push_back(s.pid);
        }
    }
    static const long hz = sysconf(_SC_CLK_TCK);
    const double perTick = 1.0 / double(hz > 0 ? hz : 100);
    std::vector<Group> groups;
    for (const Seen &s : seen) {
        if (!s.delta || std::find(excluded.begin(), excluded.end(), s.pid) != excluded.end())
            continue;
        const std::string name = groupName(s.comm, s.kernel);
        auto it = std::find_if(groups.begin(), groups.end(),
                               [&](const Group &g) { return g.name == name && g.kernel == s.kernel; });
        if (it == groups.end())
            it = groups.insert(groups.end(), Group{name, 0, 0, s.kernel});
        ++it->processes;
        it->cores += double(s.delta) * perTick / seconds;
    }
    std::sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) {
        return a.cores != b.cores ? a.cores > b.cores : a.name < b.name;
    });
    groups.erase(std::remove_if(groups.begin(), groups.end(), [&](const Group &g) { return g.cores < minCores; }),
                 groups.end());
    if (groups.size() > top)
        groups.resize(top);
    return groups;
}
