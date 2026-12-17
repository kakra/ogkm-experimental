// SPDX-License-Identifier: MIT
#include "drmclients.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <set>
#include <string_view>

#include <cerrno>

#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

namespace {

bool isNumber(const char *name)
{
    if (!*name)
        return false;
    for (; *name; ++name)
        if (*name < '0' || *name > '9')
            return false;
    return true;
}

// The whole of a small file; false if it cannot be read.
bool readFile(const std::string &path, std::string &out)
{
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    out.clear();
    char buf[4096];
    ssize_t n;
    while ((n = ::read(fd, buf, sizeof buf)) > 0)
        out.append(buf, size_t(n));
    ::close(fd);
    return n == 0;
}

std::string_view trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

// "268 KiB", "0", "1234 ns": the number, in bytes for a size.
uint64_t parseValue(std::string_view text)
{
    const std::string s(text);
    char *end = nullptr;
    uint64_t v = std::strtoull(s.c_str(), &end, 10);
    const std::string_view unit = trim(end);
    if (unit == "KiB")
        v <<= 10;
    else if (unit == "MiB")
        v <<= 20;
    else if (unit == "GiB")
        v <<= 30;
    return v;
}

// The first line of a file without its newline; empty if unreadable.
std::string firstLine(const std::string &path)
{
    std::string text;
    readFile(path, text);
    const size_t end = text.find('\n');
    if (end != std::string::npos)
        text.resize(end);
    return text;
}

// Whether a process runs as this user and nothing else, by the Uid line
// of its status file ("Uid:\t<real>\t<effective>\t..."): sudo is the
// user's by its real id only.
bool ownProcess(const std::string &statusFile)
{
    std::string text;
    if (!readFile(statusFile, text))
        return false;
    const size_t at = text.find("\nUid:");
    if (at == std::string::npos)
        return false;
    char *end = nullptr;
    const unsigned long real = std::strtoul(text.c_str() + at + 5, &end, 10);
    const unsigned long effective = std::strtoul(end, nullptr, 10);
    return real == getuid() && effective == getuid();
}

struct Client
{
    std::string pdev, id;
    std::map<std::string, uint64_t> resident, memory, engineNs, capacity;
    bool drm = false;
};

Client parseFdinfo(const std::string &text)
{
    Client c;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string::npos)
            eol = text.size();
        const std::string_view line(text.data() + pos, eol - pos);
        pos = eol + 1;
        if (line.compare(0, 4, "drm-") != 0)
            continue;
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos)
            continue;
        const std::string_view key = line.substr(4, colon - 4);
        const std::string_view value = trim(line.substr(colon + 1));
        if (key == "driver")
            c.drm = true;
        else if (key == "pdev")
            c.pdev = value;
        else if (key == "client-id")
            c.id = value;
        else if (key.compare(0, 9, "resident-") == 0)
            c.resident[std::string(key.substr(9))] = parseValue(value);
        else if (key.compare(0, 7, "memory-") == 0)
            c.memory[std::string(key.substr(7))] = parseValue(value);
        else if (key.compare(0, 16, "engine-capacity-") == 0)
            c.capacity[std::string(key.substr(16))] = parseValue(value);
        else if (key.compare(0, 7, "engine-") == 0)
            c.engineNs[std::string(key.substr(7))] = parseValue(value);
    }
    return c;
}

} // namespace

double DrmClients::Totals::busyOf(const std::string &engine) const
{
    const auto it = busy.find(engine);
    return it == busy.end() ? std::nan("") : it->second;
}

uint64_t DrmClients::Totals::residentBytes() const
{
    uint64_t sum = 0;
    for (const auto &r : resident)
        sum += r.second;
    return sum;
}

DrmClients::DrmClients(std::string pdev, std::string proc)
    : m_pdev(std::move(pdev)), m_proc(std::move(proc))
{
}

DrmClients::~DrmClients()
{
    if (!m_thread.joinable())
        return;
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void DrmClients::start(int64_t refresh_ns)
{
    if (m_thread.joinable())
        return;
    m_published = m_totals;
    m_thread = std::thread([this, refresh_ns] { run(refresh_ns); });
    pthread_setname_np(m_thread.native_handle(), "drm-clients");
}

void DrmClients::run(int64_t refresh_ns)
{
    // New file descriptors every second round, as sample() does.
    for (unsigned round = 1;; ++round) {
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            if (m_wake.wait_for(lock, std::chrono::nanoseconds(refresh_ns), [this] { return m_stop; }))
                return;
        }
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        const int64_t now = int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
        if (round % (kDiscoverNs / kRefreshNs) == 0)
            discover(now);
        else
            refresh(now);
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_published = m_totals;
    }
}

bool DrmClients::isCompositor(const std::string &name)
{
    // As comm has them, 15 characters at most.
    static const char *const known[] = {"kwin_wayland", "kwin_x11", "gnome-shell", "mutter", "sway", "Hyprland",
                                        "weston", "labwc", "wayfire", "river", "niri", "cosmic-comp", "gamescope",
                                        "gamescope-wl", "Xorg", "Xwayland", "X"};
    for (const char *k : known)
        if (name == k)
            return true;
    return false;
}

void DrmClients::discover(int64_t now_ns)
{
    m_files.clear();
    m_names.clear();
    std::map<int, std::string> unreadable;
    if (DIR *procDir = opendir(m_proc.c_str())) {
        while (dirent *p = readdir(procDir)) {
            if (!isNumber(p->d_name))
                continue;
            const std::string pid = m_proc + '/' + p->d_name;
            // Not readable for the processes of other users, nor for the
            // user's own that the kernel keeps to root.
            DIR *fds = opendir((pid + "/fd").c_str());
            if (!fds) {
                if (errno == EACCES) {
                    const int id = std::atoi(p->d_name);
                    const auto known = m_unreadable.find(id);
                    unreadable[id] = known != m_unreadable.end()         ? known->second
                                     : ownProcess(pid + "/status") ? firstLine(pid + "/comm")
                                                                   : std::string();
                }
                continue;
            }
            while (dirent *f = readdir(fds)) {
                if (!isNumber(f->d_name))
                    continue;
                // Only DRM devices: reading the fdinfo of every file
                // descriptor costs ten times as much.
                char target[32];
                const ssize_t n = readlinkat(dirfd(fds), f->d_name, target, sizeof target);
                if (n < 9 || std::memcmp(target, "/dev/dri/", 9) != 0)
                    continue;
                m_files.push_back({pid + "/fdinfo/" + f->d_name, std::atoi(p->d_name)});
            }
            closedir(fds);
        }
        closedir(procDir);
    }
    m_unreadable = std::move(unreadable);
    readAll(now_ns);
}

void DrmClients::refresh(int64_t now_ns)
{
    readAll(now_ns);
}

std::string DrmClients::nameOf(int pid)
{
    auto name = m_names.find(pid);
    if (name == m_names.end()) {
        std::string comm;
        readFile(m_proc + '/' + std::to_string(pid) + "/comm", comm);
        while (!comm.empty() && (comm.back() == '\n' || comm.back() == ' '))
            comm.pop_back();
        name = m_names.emplace(pid, comm).first;
    }
    return name->second;
}

void DrmClients::readAll(int64_t now_ns)
{
    Totals totals;
    std::set<std::string> seen;
    std::string text;
    std::map<std::string, std::map<std::string, uint64_t>> times;
    std::map<std::string, uint64_t> capacity;
    std::map<int, uint64_t> vram;
    const double dt = now_ns > 0 && m_beforeNs > 0 ? double(now_ns - m_beforeNs) : 0;
    for (const File &entry : m_files) {
        const std::string &file = entry.path;
        // Gone with its process, or by now another file: not DRM then.
        if (!readFile(file, text))
            continue;
        const Client c = parseFdinfo(text);
        if (!c.drm)
            continue;
        if (!m_pdev.empty() && !c.pdev.empty() && c.pdev != m_pdev)
            continue;
        // Without an id (kernels before 6.0 have no fdinfo at all) there
        // is nothing to tell clients apart by.
        const std::string key = c.pdev + '/' + c.id;
        if (c.id.empty() || !seen.insert(key).second)
            continue;
        ++totals.clients;
        const auto &memory = c.resident.empty() ? c.memory : c.resident;
        if (!memory.empty())
            totals.memory = true;
        uint64_t local = 0;
        for (const auto &m : memory) {
            totals.resident[m.first] += m.second;
            if (m.first.compare(0, 4, "vram") == 0 || m.first.compare(0, 5, "local") == 0)
                local += m.second;
        }
        if (local)
            vram[entry.pid] += local;
        for (const auto &e : c.engineNs)
            totals.engineNs[e.first] += e.second;
        for (const auto &e : c.capacity)
            capacity[e.first] = std::max(capacity[e.first], e.second);

        // What the engines did for this client since the read before; a
        // client new since then has its whole past in the counters.
        const auto before = m_before.find(key);
        if (dt > 0 && before != m_before.end()) {
            Totals::Client active;
            for (const auto &e : c.engineNs) {
                // An engine the client names for the first time started
                // from 0 since: amdgpu lists dec, enc and jpeg only once a
                // client used them. Not if it has more time than there was.
                const auto was = before->second.find(e.first);
                const uint64_t from = was == before->second.end() ? 0 : was->second;
                if (e.second <= from || (was == before->second.end() && double(e.second) > dt))
                    continue;
                active.busy[e.first] = 100.0 * double(e.second - from) / dt;
            }
            if (!active.busy.empty()) {
                active.pid = entry.pid;
                active.name = nameOf(entry.pid);
                totals.active.push_back(std::move(active));
            }
        }
        times[key] = c.engineNs;
    }
    if (dt > 0) {
        // Every engine a client names has a share, 0 while it idles.
        for (const auto &e : totals.engineNs)
            totals.busy[e.first] = 0;
        for (Totals::Client &client : totals.active) {
            for (auto &b : client.busy) {
                const auto cap = capacity.find(b.first);
                if (cap != capacity.end() && cap->second > 1)
                    b.second /= double(cap->second);
                totals.busy[b.first] += b.second;
                client.total += b.second;
            }
        }
        for (auto &b : totals.busy)
            b.second = std::min(b.second, 100.0);
        std::sort(totals.active.begin(), totals.active.end(),
                  [](const Totals::Client &a, const Totals::Client &b) { return a.total > b.total; });
    }
    for (const auto &v : vram)
        totals.vramHolders.push_back({v.first, nameOf(v.first), v.second});
    std::sort(totals.vramHolders.begin(), totals.vramHolders.end(),
              [](const Totals::Holder &a, const Totals::Holder &b) { return a.bytes > b.bytes; });
    if (now_ns > 0) {
        m_before = std::move(times);
        m_beforeNs = now_ns;
    }
    for (const auto &u : m_unreadable) {
        if (!u.second.empty())
            totals.unreadable.push_back(u.second);
    }
    std::sort(totals.unreadable.begin(), totals.unreadable.end());
    totals.unreadable.erase(std::unique(totals.unreadable.begin(), totals.unreadable.end()), totals.unreadable.end());
    m_totals = std::move(totals);
}

const DrmClients::Totals &DrmClients::sample(int64_t now_ns)
{
    if (m_thread.joinable()) {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_handedOut = m_published;
        return m_handedOut;
    }
    if (!m_sampled || now_ns - m_discoverNs >= kDiscoverNs) {
        discover(now_ns);
        m_discoverNs = m_refreshNs = now_ns;
        m_sampled = true;
    } else if (now_ns - m_refreshNs >= kRefreshNs) {
        refresh(now_ns);
        m_refreshNs = now_ns;
    }
    return m_totals;
}
