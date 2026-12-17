// SPDX-License-Identifier: MIT
#pragma once

#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The clients of a GPU as the DRM core describes them in
// /proc/<pid>/fdinfo/<fd> (Documentation/gpu/drm-usage-stats.rst): what
// memory each holds and how long each engine worked for it. Any driver
// that writes the keys is read, i915, xe and amdgpu among them.
//
// What it sees are the processes whose fdinfo the user may read, his own
// unless he is root, and of those not the ones the kernel keeps to root:
// a program with file capabilities or one that made itself undumpable.
// KWin is one (cap_sys_nice), so on a Plasma desktop the compositor's
// memory and engine time are missing; Totals::unreadable names such
// processes. A client is counted once, by drm-client-id, however
// many file descriptors and processes share it. A buffer shared between
// clients (a window's buffer, held by the application and the compositor)
// counts for each of them: fdinfo has sums per client and no buffers, so
// the totals are an upper bound.
class DrmClients
{
public:
    struct Totals
    {
        int clients = 0;
        // Bytes resident per memory region ("system0", "stolen-system0",
        // "vram", "gtt"), from drm-resident-<region>; where a driver has
        // only the older drm-memory-<region>, from that.
        std::map<std::string, uint64_t> resident;
        // Nanoseconds each engine was busy, summed over the clients, from
        // drm-engine-<name>. A client that goes takes its time with it, so
        // the sum can fall.
        std::map<std::string, uint64_t> engineNs;
        // Whether any client had a memory key: older kernels have none.
        bool memory = false;
        // The share of time each engine worked since the read before, in
        // %, over the clients seen in both; of all engines of its class
        // where the driver says how many there are
        // (drm-engine-capacity-<name>). Empty until the second read with
        // a time.
        std::map<std::string, double> busy;
        // The clients an engine worked for in that time, the busiest
        // first.
        struct Client
        {
            int pid = 0;            // the first process found with it
            std::string name;       // its comm
            std::map<std::string, double> busy;     // %, as above
            double total = 0;       // over all engines
        };
        std::vector<Client> active;
        // The processes holding device memory (regions "vram*" and
        // "local*"), by the first process found with each client, the
        // most first: who else takes the VRAM a game needs.
        struct Holder
        {
            int pid = 0;
            std::string name;
            uint64_t bytes = 0;
        };
        std::vector<Holder> vramHolders;
        // The user's own processes whose file descriptors he may not
        // read, by comm, sorted and each once: clients among them are
        // missing from everything above. Whether one uses the GPU can't
        // be seen.
        std::vector<std::string> unreadable;

        uint64_t residentBytes() const;
        // An engine's share, NaN if the driver has no such engine or
        // there was no read before.
        double busyOf(const std::string &engine) const;
    };

    // pdev: the GPU's PCI address as drm-pdev has it ("0000:00:02.0");
    // proc: the root of procfs.
    explicit DrmClients(std::string pdev = std::string(), std::string proc = "/proc");
    // Whether a process of this name draws the desktop, and so is a
    // client for sure: the Wayland compositors and X servers gpuwatch
    // knows.
    static bool isCompositor(const std::string &name);
    ~DrmClients();
    DrmClients(const DrmClients &) = delete;
    DrmClients &operator=(const DrmClients &) = delete;

    // Looks through the file descriptors of all processes for DRM devices
    // and reads the clients' values. now_ns is the time of the read for
    // the engines' shares, 0 for none.
    void discover(int64_t now_ns = 0);
    // Reads the file descriptors found by discover() again.
    void refresh(int64_t now_ns = 0);
    // What the last discover() or refresh() read.
    const Totals &totals() const { return m_totals; }

    // discover() every kDiscoverNs, refresh() every kRefreshNs, else
    // nothing: reading every process is too much for each sample.
    // Once start() was called it reads nothing itself and returns what
    // the thread read last.
    static constexpr int64_t kRefreshNs = 1000000000LL;
    static constexpr int64_t kDiscoverNs = 2 * kRefreshNs;
    const Totals &sample(int64_t now_ns);

    // Reads in a thread of its own from now on, at the pace of sample():
    // looking through every process takes 15 to 45 ms, too long for the
    // thread that samples and draws. discover(), refresh() and totals()
    // are not to be called after it.
    void start(int64_t refresh_ns = kRefreshNs);
    bool started() const { return m_thread.joinable(); }

private:
    void readAll(int64_t now_ns);
    // A process's comm, read once per discover().
    std::string nameOf(int pid);
    void run(int64_t refresh_ns);

    struct File
    {
        std::string path;   // the fdinfo file of a DRM file descriptor
        int pid;
    };
    std::string m_pdev, m_proc;
    std::vector<File> m_files;
    std::map<int, std::string> m_names;     // comm by pid
    // Processes whose fd directory can't be read, by pid: the comm of
    // the user's own, empty for the others'. Kept from one search to the
    // next, as most processes of a system are other users'.
    std::map<int, std::string> m_unreadable;
    // Each client's engine times at the read before, and its time.
    std::map<std::string, std::map<std::string, uint64_t>> m_before;
    int64_t m_beforeNs = 0;
    Totals m_totals;
    int64_t m_discoverNs = 0, m_refreshNs = 0;
    bool m_sampled = false;

    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    Totals m_published, m_handedOut;    // m_published under m_mutex
};
