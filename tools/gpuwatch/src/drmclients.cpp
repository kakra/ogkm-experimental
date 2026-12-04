// SPDX-License-Identifier: MIT
#include "drmclients.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string_view>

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

struct Client
{
    std::string pdev, id;
    std::map<std::string, uint64_t> resident, memory, engineNs;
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
        else if (key.compare(0, 7, "engine-") == 0 && key.compare(0, 16, "engine-capacity-") != 0)
            c.engineNs[std::string(key.substr(7))] = parseValue(value);
    }
    return c;
}

} // namespace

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
        if (round % (kDiscoverNs / kRefreshNs) == 0)
            discover();
        else
            refresh();
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_published = m_totals;
    }
}

void DrmClients::discover()
{
    m_files.clear();
    if (DIR *procDir = opendir(m_proc.c_str())) {
        while (dirent *p = readdir(procDir)) {
            if (!isNumber(p->d_name))
                continue;
            const std::string pid = m_proc + '/' + p->d_name;
            // Not readable for the processes of other users.
            DIR *fds = opendir((pid + "/fd").c_str());
            if (!fds)
                continue;
            while (dirent *f = readdir(fds)) {
                if (!isNumber(f->d_name))
                    continue;
                // Only DRM devices: reading the fdinfo of every file
                // descriptor costs ten times as much.
                char target[32];
                const ssize_t n = readlinkat(dirfd(fds), f->d_name, target, sizeof target);
                if (n < 9 || std::memcmp(target, "/dev/dri/", 9) != 0)
                    continue;
                m_files.push_back(pid + "/fdinfo/" + f->d_name);
            }
            closedir(fds);
        }
        closedir(procDir);
    }
    readAll();
}

void DrmClients::refresh()
{
    readAll();
}

void DrmClients::readAll()
{
    Totals totals;
    std::set<std::string> seen;
    std::string text;
    for (const std::string &file : m_files) {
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
        if (c.id.empty() || !seen.insert(c.pdev + '/' + c.id).second)
            continue;
        ++totals.clients;
        const auto &memory = c.resident.empty() ? c.memory : c.resident;
        if (!memory.empty())
            totals.memory = true;
        for (const auto &m : memory)
            totals.resident[m.first] += m.second;
        for (const auto &e : c.engineNs)
            totals.engineNs[e.first] += e.second;
    }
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
        discover();
        m_discoverNs = m_refreshNs = now_ns;
        m_sampled = true;
    } else if (now_ns - m_refreshNs >= kRefreshNs) {
        refresh();
        m_refreshNs = now_ns;
    }
    return m_totals;
}
