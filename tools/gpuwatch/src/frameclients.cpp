// SPDX-License-Identifier: MIT
#include "frameclients.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

constexpr int64_t kSecond = 1'000'000'000LL;
// A file whose process is gone and that got no record for this long is
// removed; a pid namespace (a container) can hide a live writer's pid, so
// activity counts too.
constexpr int64_t kDeadAfterNs = 10 * kSecond;
// A file whose magic is still 0 after this long was never finished (its
// writer died while creating it) and is removed.
constexpr int64_t kInvalidAfterNs = 30 * kSecond;

std::string field(const char *s, size_t size)
{
    return std::string(s, strnlen(s, size));
}

double percentile(std::vector<float> &v, double p)
{
    if (v.empty())
        return NAN;
    const size_t k = std::min(v.size() - 1, size_t(p * double(v.size() - 1) + 0.5));
    std::nth_element(v.begin(), v.begin() + std::ptrdiff_t(k), v.end());
    return v[k];
}

} // namespace

uint64_t processStartTime(int pid)
{
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    FILE *f = std::fopen(path, "re");
    if (!f)
        return 0;
    char buf[1024];
    const size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
    std::fclose(f);
    buf[n] = 0;
    const char *p = std::strrchr(buf, ')');
    if (!p)
        return 0;
    ++p;
    for (int field = 3; field < 22 && *p; ++field) {
        while (*p == ' ')
            ++p;
        while (*p && *p != ' ')
            ++p;
    }
    return std::strtoull(p, nullptr, 10);
}

// --- FrameClient ---------------------------------------------------------------

std::string FrameClient::gpuStatsText() const
{
    const GpuStats &g = gpuStats;
    if (!g.frames && !g.framesIncomplete && !g.submissions && !g.copy && !g.full && !g.other)
        return {};
    std::string s = "GPU timing: " + std::to_string(g.frames) + " frames measured, "
                    + std::to_string(g.framesIncomplete) + " incomplete; submissions: "
                    + std::to_string(g.submissions) + " measured, " + std::to_string(g.copy)
                    + " on copy queues (not counted), " + std::to_string(g.full)
                    + " skipped (ring full), " + std::to_string(g.other) + " skipped (other)";
    if (g.busyNs + g.overlapNs > 0) {
        char share[32];
        std::snprintf(share, sizeof(share), "%.1f", 100.0 * double(g.overlapNs) / double(g.busyNs + g.overlapNs));
        s += std::string("; ") + share + " % of the GPU time overlapped earlier frames' work";
    }
    return s;
}

std::string FrameClient::name() const
{
    return exe.empty() ? comm : exe;
}

std::string FrameClient::label() const
{
    std::string s = name();
    if (!engine.empty())
        s += " · " + engine;
    if (width && height)
        s += " · " + std::to_string(width) + "×" + std::to_string(height);
    if (const char *mode = presentModeName(presentMode))
        s += std::string(" · ") + mode;
    if (const char *space = colorSpaceName(colorSpace))
        s += std::string(" · ") + space;
    return s;
}

std::string FrameClient::swapchainText() const
{
    if (!width || !height)
        return {};
    std::string more;
    for (const Other &o : others) {
        more += "; also " + std::to_string(o.width) + "×" + std::to_string(o.height);
        if (const char *mode = presentModeName(o.presentMode))
            more += std::string(" ") + mode;
        more += " at " + std::to_string(int(std::lround(o.fps))) + " fps, not counted";
    }
    std::string s = std::to_string(width) + "×" + std::to_string(height);
    if (const char *mode = presentModeName(presentMode))
        s += std::string(", ") + mode + (vsyncMode(presentMode) ? " (vsync)" : " (no vsync)");
    s += ", " + formatName(format);
    const char *space = colorSpaceName(colorSpace);
    s += std::string(", ") + (space ? space : "sRGB");
    s += hdrColorSpace(colorSpace) ? " (HDR)" : " (SDR)";
    if (unlocked)
        more += "; the layer's memory is not locked in RAM (RLIMIT_MEMLOCK), "
                "so it may stall the game under memory pressure";
    return s + more;
}

const char *FrameClient::presentModeName(uint32_t mode)
{
    switch (mode) {
    case 0:
        return "Immediate";
    case 1:
        return "Mailbox";
    case 2:
        return "FIFO";
    case 3:
        return "FIFO relaxed";
    default:
        return nullptr;
    }
}

const char *FrameClient::colorSpaceName(uint32_t colorSpace)
{
    switch (colorSpace) {
    case 1000104001:
        return "Display P3";
    case 1000104002:
        return "scRGB";             // extended sRGB, linear
    case 1000104003:
        return "Display P3 linear";
    case 1000104004:
        return "DCI-P3";
    case 1000104005:
        return "BT.709 linear";
    case 1000104006:
        return "BT.709";
    case 1000104007:
        return "BT.2020 linear";
    case 1000104008:
        return "HDR10";             // BT.2020 with the PQ curve (ST 2084)
    case 1000104009:
        return "Dolby Vision";
    case 1000104010:
        return "HDR HLG";
    case 1000104011:
        return "Adobe RGB linear";
    case 1000104012:
        return "Adobe RGB";
    case 1000104013:
        return "pass-through";
    case 1000104014:
        return "extended sRGB";
    case 1000213000:
        return "display native";
    default:
        return nullptr;
    }
}

bool FrameClient::hdrColorSpace(uint32_t colorSpace)
{
    switch (colorSpace) {
    case 1000104002:    // scRGB
    case 1000104007:    // BT.2020 linear
    case 1000104008:    // HDR10
    case 1000104009:    // Dolby Vision
    case 1000104010:    // HLG
    case 1000104014:    // extended sRGB
        return true;
    default:
        return false;
    }
}

std::string FrameClient::formatName(uint32_t format)
{
    switch (format) {
    case 37:
        return "R8G8B8A8";
    case 43:
        return "R8G8B8A8 sRGB";
    case 44:
        return "B8G8R8A8";
    case 50:
        return "B8G8R8A8 sRGB";
    case 58:
        return "A2R10G10B10";
    case 64:
        return "A2B10G10R10";
    case 97:
        return "RGBA16F";
    case 122:
        return "B10G11R11F";
    default:
        return "VkFormat " + std::to_string(format);
    }
}

bool FrameClient::presenting(int64_t now_ns) const
{
    return !ended && m_lastFrameNs && now_ns - m_lastFrameNs < 2 * kSecond;
}

int64_t FrameClient::gapNs() const
{
    if (m_typical.empty())
        return kMinGapNs;
    std::vector<float> recent(m_typical.begin(), m_typical.end());
    std::nth_element(recent.begin(), recent.begin() + recent.size() / 2, recent.end());
    return std::max(kMinGapNs, int64_t(double(recent[recent.size() / 2]) * 1e6 * kGapFactor));
}

int64_t FrameClient::gapSince(int64_t now_ns) const
{
    return !ended && m_lastFrameNs && now_ns - m_lastFrameNs > gapNs() ? m_lastFrameNs : 0;
}

namespace {

// How much of [a0, a1] lies in [b0, b1].
int64_t overlap(int64_t a0, int64_t a1, int64_t b0, int64_t b1)
{
    return std::max<int64_t>(0, std::min(a1, b1) - std::max(a0, b0));
}

// Frame times outside gaps whose median sets the gap's threshold.
constexpr size_t kTypicalFrames = 32;

} // namespace

void FrameClient::addFrames(int64_t now_ns, int64_t interval_ns, const std::vector<FrameRecord> &frames,
                            int64_t prev_ns, uint32_t prevPresentSpent_ns)
{
    double ftMin = INFINITY, ftMax = -INFINITY, ftSum = 0;
    int n = 0;
    int64_t inGap = 0;      // of this interval
    const int64_t from = now_ns - interval_ns;
    for (const FrameRecord &r : frames) {
        const int64_t gap = gapNs();
        if (prev_ns && r.present_ns > prev_ns && r.present_ns - prev_ns > gap) {
            // The frame that ends a gap: the time before it is the gap's.
            inGap += overlap(prev_ns + gap, r.present_ns, from, now_ns);
        } else if (prev_ns && r.present_ns > prev_ns) {
            const double ft = double(r.present_ns - prev_ns) / 1e6;
            m_typical.push_back(float(ft));
            if (m_typical.size() > kTypicalFrames)
                m_typical.pop_front();
            ftMin = std::min(ftMin, ft);
            ftMax = std::max(ftMax, ft);
            ftSum += ft;
            ++n;
            // A frame runs from one present's entry to the next: the
            // previous present call is in it, this one in the next frame.
            const double blocked = (double(r.acquire_ns) + prevPresentSpent_ns + r.wait_ns) / 1e6;
            m_recent.push_back({r.present_ns, float(ft), float(r.acquire_ns / 1e6), float(blocked)});
        }
        prev_ns = r.present_ns;
        prevPresentSpent_ns = r.present_spent_ns;
        m_lastFrameNs = std::max(m_lastFrameNs, r.present_ns);
        if (r.tid)
            m_presentTid = int(r.tid);
    }
    while (!m_recent.empty()
           && (now_ns - m_recent.front().t_ns > 60 * kSecond || m_recent.size() > kMaxRecent))
        m_recent.pop_front();

    if (n > 0) {
        fps.add(now_ns, 1000.0 * n / ftSum, interval_ns);
        frameTime.addRange(now_ns, ftMin, ftMax, ftSum / n, interval_ns);
    } else if (m_lastFrameNs && !ended && !gapSince(now_ns)) {
        // No frame in this interval: the one in flight already took
        // this long, so the rate is at most this.
        const double ongoing = double(now_ns - m_lastFrameNs) / 1e6;
        fps.add(now_ns, 1000.0 / ongoing, interval_ns);
        frameTime.add(now_ns, ongoing, interval_ns);
    } else {
        // In a gap, or no frames at all: a hole.
        fps.add(now_ns, NAN, interval_ns);
        frameTime.add(now_ns, NAN, interval_ns);
    }
    if (n == 0 && m_lastFrameNs && !ended)
        inGap += overlap(m_lastFrameNs + gapNs(), now_ns, from, now_ns);
    gaps.add(now_ns, m_lastFrameNs && !ended ? std::min(1.0, double(inGap) / double(interval_ns)) : NAN,
             interval_ns);
}

void FrameClient::addGpu(int64_t now_ns, int64_t interval_ns, const std::vector<GpuRecord> &records)
{
    double lo = INFINITY, hi = -INFINITY, sum = 0;
    for (const GpuRecord &r : records) {
        const double ms = r.busy_ns / 1e6;
        lo = std::min(lo, ms);
        hi = std::max(hi, ms);
        sum += ms;
        m_gpu.push_back({r.present_ns, float(ms)});
    }
    while (!m_gpu.empty() && (now_ns - m_gpu.front().t_ns > 60 * kSecond || m_gpu.size() > kMaxRecent))
        m_gpu.pop_front();
    if (records.empty())
        gpuTime.add(now_ns, NAN, interval_ns);
    else
        gpuTime.addRange(now_ns, lo, hi, sum / double(records.size()), interval_ns);
}

void FrameClient::addGap(int64_t now_ns, int64_t interval_ns)
{
    fps.add(now_ns, NAN, interval_ns);
    frameTime.add(now_ns, NAN, interval_ns);
    gpuTime.add(now_ns, NAN, interval_ns);
    gaps.add(now_ns, NAN, interval_ns);
}

FrameClient::Stats FrameClient::stats(int64_t now_ns) const
{
    Stats s;
    std::vector<float> frames10, frames60, acquire10;
    for (const Frame &f : m_recent) {
        const int64_t age = now_ns - f.t_ns;
        if (age > 60 * kSecond)
            continue;
        frames60.push_back(f.frame_ms);
        if (age <= 10 * kSecond) {
            frames10.push_back(f.frame_ms);
            acquire10.push_back(f.acquire_ms);
        }
    }
    s.frames10s = frames10.size();
    if (!frames10.empty()) {
        s.min10s = 1000.0 / *std::max_element(frames10.begin(), frames10.end());
        s.p95[0] = percentile(frames10, 0.95);
        s.p99[0] = percentile(frames10, 0.99);
        s.low1_10s = 1000.0 / s.p99[0];
        if (frames10.size() >= kMinFrames01) {
            s.p999[0] = percentile(frames10, 0.999);
            s.low01_10s = 1000.0 / s.p999[0];
        }
        s.acquire10s = percentile(acquire10, 0.5);
        std::vector<float> gpu10;
        for (const Gpu &g : m_gpu) {
            if (now_ns - g.t_ns <= 10 * kSecond)
                gpu10.push_back(g.busy_ms);
        }
        s.gpuFrames10s = gpu10.size();
        if (!gpu10.empty()) {
            s.gpu10s = percentile(gpu10, 0.5);
            if (s.gpu10s > 0)
                s.gpuMax = 1000.0 / s.gpu10s;
            std::vector<float> frames = frames10;
            s.gpuLimited = s.gpu10s >= 0.9 * percentile(frames, 0.5);
        }
    }
    if (!frames60.empty()) {
        s.min60s = 1000.0 / *std::max_element(frames60.begin(), frames60.end());
        s.p95[1] = percentile(frames60, 0.95);
        s.p99[1] = percentile(frames60, 0.99);
        s.low1_60s = 1000.0 / s.p99[1];
        if (frames60.size() >= kMinFrames01) {
            s.p999[1] = percentile(frames60, 0.999);
            s.low01_60s = 1000.0 / s.p999[1];
        }
    }
    return s;
}

FrameClient::Window FrameClient::window(int64_t now_ns, int64_t window_ns) const
{
    Window w;
    std::vector<float> frames, blocked, gpu;
    for (auto it = m_recent.rbegin(); it != m_recent.rend() && now_ns - it->t_ns <= window_ns; ++it) {
        frames.push_back(it->frame_ms);
        blocked.push_back(it->blocked_ms);
    }
    for (auto it = m_gpu.rbegin(); it != m_gpu.rend() && now_ns - it->t_ns <= window_ns; ++it)
        gpu.push_back(it->busy_ms);
    w.frames = frames.size();
    if (!frames.empty()) {
        w.frameMs = percentile(frames, 0.5);
        w.jitter = percentile(frames, 0.95) / w.frameMs;
        w.spike = *std::max_element(frames.begin(), frames.end()) / w.frameMs;
        w.blockedMs = percentile(blocked, 0.5);
    }
    if (!gpu.empty()) {
        double busy = 0, frame = 0;
        for (float g : gpu)
            busy += g;
        for (float f : frames)
            frame += f;
        w.gpuMs = percentile(gpu, 0.5);
        if (frame > 0)
            w.gpuShare = std::min(1.0, busy / frame);
    }
    return w;
}

FrameClient::Counts FrameClient::counts(int64_t now_ns, int64_t interval_ns, double spikeMs) const
{
    Counts c;
    for (auto it = m_recent.rbegin(); it != m_recent.rend() && now_ns - it->t_ns < interval_ns; ++it) {
        if (it->t_ns > now_ns)
            continue;
        ++c.frames;
        if (it->frame_ms >= spikeMs)
            ++c.spikes;
    }
    return c;
}

// --- FrameClients --------------------------------------------------------------

struct FrameClients::Swapchain
{
    std::string name, path;
    void *map = nullptr;            // whole file, read only
    size_t size = 0;
    gpuwatch_shm_header *rw = nullptr;  // header page, for the heartbeat
    const gpuwatch_shm_header *header = nullptr;
    std::unique_ptr<FrameReader> reader;
    std::unique_ptr<GpuReader> gpuReader;
    std::vector<GpuRecord> gpu;
    FrameClient *client = nullptr;
    int64_t openedNs = 0;
    int64_t lastAdvanceNs = 0;
    uint64_t lastWritten = 0;
    int64_t prevPresentNs = 0;
    uint32_t prevPresentSpentNs = 0;   // in the first frame of the next sample
    std::vector<FrameRecord> pending;
    // The presents of the last kMainWindowNs: (sample time, count).
    std::deque<std::pair<int64_t, size_t>> recent;
    size_t presents = 0;            // their sum
};

FrameClients::FrameClients(std::string dir)
    : m_dir(std::move(dir))
{
}

FrameClients::~FrameClients()
{
    for (auto &s : m_swapchains)
        close(*s, false);
}

int FrameClients::activeCount() const
{
    return int(std::count_if(m_clients.begin(), m_clients.end(),
                             [](const auto &c) { return !c->ended; }));
}

void FrameClients::close(Swapchain &s, bool remove)
{
    if (remove)
        unlink(s.path.c_str());
    s.reader.reset();
    s.gpuReader.reset();
    if (s.rw)
        munmap(s.rw, GPUWATCH_SHM_HEADER_SIZE);
    if (s.map)
        munmap(s.map, s.size);
    s.rw = nullptr;
    s.map = nullptr;
    s.header = nullptr;
}

FrameClient::Device FrameClient::deviceOf(const gpuwatch_shm_header &h)
{
    Device d;
    if (!(h.flags & GPUWATCH_SHM_FLAG_DEVICE))
        return d;
    d.vendor = h.vendor_id;
    d.device = h.device_id;
    if (h.flags & GPUWATCH_SHM_FLAG_PCI) {
        char pci[32];
        std::snprintf(pci, sizeof(pci), "%04x:%02x:%02x.%x", h.pci_domain, h.pci_bus, h.pci_device,
                      h.pci_function);
        d.pci = pci;
    }
    return d;
}

FrameClient *FrameClients::clientFor(const gpuwatch_shm_header &h, int64_t now_ns)
{
    // The same process again, e.g. with a new swapchain after the old one
    // went: its client goes on, even if it counted as ended meanwhile.
    for (auto &c : m_clients) {
        if (c->pid == h.pid && c->startTime == h.start_time) {
            c->ended = false;
            return c.get();
        }
    }
    auto c = std::make_unique<FrameClient>();
    c->pid = h.pid;
    c->startTime = h.start_time;
    c->comm = field(h.comm, sizeof(h.comm));
    c->exe = field(h.exe, sizeof(h.exe));
    c->app = field(h.app_name, sizeof(h.app_name));
    c->engine = field(h.engine_name, sizeof(h.engine_name));
    c->firstSeenNs = now_ns;
    m_clients.push_back(std::move(c));
    return m_clients.back().get();
}

void FrameClients::open(const std::string &name, int64_t now_ns)
{
    auto s = std::make_unique<Swapchain>();
    s->name = name;
    s->path = m_dir + "/" + name;
    s->openedNs = now_ns;
    const int fd = ::open(s->path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return;
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == getuid()
        && size_t(st.st_size) >= GPUWATCH_SHM_HEADER_SIZE) {
        s->size = size_t(st.st_size);
        void *map = mmap(nullptr, s->size, PROT_READ, MAP_SHARED, fd, 0);
        void *rw = mmap(nullptr, GPUWATCH_SHM_HEADER_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        s->map = map == MAP_FAILED ? nullptr : map;
        s->rw = rw == MAP_FAILED ? nullptr : static_cast<gpuwatch_shm_header *>(rw);
    }
    ::close(fd);
    if (!s->map || !s->rw) {
        close(*s, false);
        return;
    }
    m_swapchains.push_back(std::move(s));
}

void FrameClients::scan(int64_t now_ns)
{
    // Files that vanished: the layer removed them with their swapchain.
    for (auto &s : m_swapchains) {
        struct stat st;
        if (::stat(s->path.c_str(), &st) != 0)
            close(*s, false);
    }
    m_incompatible.erase(std::remove_if(m_incompatible.begin(), m_incompatible.end(),
                                        [&](const Incompatible &i) {
                                            struct stat st;
                                            return ::stat((m_dir + "/" + i.name).c_str(), &st) != 0;
                                        }),
                         m_incompatible.end());

    if (DIR *dir = opendir(m_dir.c_str())) {
        while (dirent *e = readdir(dir)) {
            if (std::strncmp(e->d_name, GPUWATCH_SHM_PREFIX, std::strlen(GPUWATCH_SHM_PREFIX)) != 0)
                continue;
            const bool known = std::any_of(m_swapchains.begin(), m_swapchains.end(),
                                           [&](const auto &s) { return s->name == e->d_name; })
                               || std::any_of(m_incompatible.begin(), m_incompatible.end(),
                                              [&](const Incompatible &i) { return i.name == e->d_name; });
            if (!known)
                open(e->d_name, now_ns);
        }
        closedir(dir);
    }

    for (auto &s : m_swapchains) {
        if (!s->map)
            continue;
        const auto *h = static_cast<const gpuwatch_shm_header *>(s->map);
        if (!s->header) {
            const uint64_t magic = __atomic_load_n(&h->magic, __ATOMIC_ACQUIRE);
            if (magic != 0 && !frameHeaderValid(h, s->size)) {
                // Another version's layout: nothing in it can be trusted,
                // not even pid and start time, so it is left alone.
                Incompatible i;
                i.name = s->name;
                i.pid = std::atoi(s->name.c_str() + std::strlen(GPUWATCH_SHM_PREFIX));
                if (magic == GPUWATCH_SHM_MAGIC)
                    i.version = __atomic_load_n(&h->version, __ATOMIC_RELAXED);
                if (i.pid > 0) {
                    i.startTime = processStartTime(i.pid);
                    std::ifstream comm("/proc/" + std::to_string(i.pid) + "/comm");
                    std::getline(comm, i.comm);
                }
                m_incompatible.push_back(std::move(i));
                close(*s, false);
                continue;
            }
            if (magic != 0) {
                s->header = h;
                // Only frames from now on: older ones would all land in
                // the first interval.
                s->reader = std::make_unique<FrameReader>(h);
                std::vector<FrameRecord> old;
                s->reader->read(old);
                if (!old.empty()) {
                    s->prevPresentNs = old.back().present_ns;
                    s->prevPresentSpentNs = old.back().present_spent_ns;
                }
                s->lastWritten = s->reader->cursor();
                s->gpuReader = std::make_unique<GpuReader>(h);
                std::vector<GpuRecord> oldGpu;
                s->gpuReader->read(oldGpu);
                s->lastAdvanceNs = now_ns;
                s->client = clientFor(*h, now_ns);
                s->client->width = h->width;
                s->client->height = h->height;
                s->client->format = h->format;
                s->client->presentMode = h->present_mode;
                s->client->colorSpace = h->color_space;
                s->client->device = FrameClient::deviceOf(*h);
                s->client->unlocked = (h->flags & GPUWATCH_SHM_FLAG_UNLOCKED) != 0;
            } else if (now_ns - s->openedNs > kInvalidAfterNs) {
                close(*s, true);
            }
            continue;
        }
        // Gone: the process does not exist (or is another one) and the
        // file got no record for a while.
        if (now_ns - s->lastAdvanceNs > kDeadAfterNs
            && processStartTime(s->header->pid) != s->header->start_time)
            close(*s, true);
    }

    // Swapchains without a mapping are done; clients without a swapchain
    // have ended.
    m_swapchains.erase(std::remove_if(m_swapchains.begin(), m_swapchains.end(),
                                      [](const auto &s) { return !s->map; }),
                       m_swapchains.end());
    for (auto &c : m_clients) {
        const bool any = std::any_of(m_swapchains.begin(), m_swapchains.end(),
                                     [&](const auto &s) { return s->client == c.get(); });
        if (!any)
            c->ended = true;
    }
    int ended = int(m_clients.size()) - activeCount();
    for (auto it = m_clients.begin(); it != m_clients.end() && ended > kKeepEnded;) {
        if ((*it)->ended) {
            it = m_clients.erase(it);
            --ended;
        } else {
            ++it;
        }
    }
}

void FrameClients::sample(int64_t now_ns, int64_t interval_ns)
{
    for (auto &s : m_swapchains) {
        s->pending.clear();
        if (!s->reader)
            continue;
        __atomic_store_n(&s->rw->reader_heartbeat_ns, uint64_t(now_ns), __ATOMIC_RELAXED);
        m_lost += s->reader->read(s->pending);
        s->recent.emplace_back(now_ns, s->pending.size());
        s->presents += s->pending.size();
        while (!s->recent.empty() && s->recent.front().first <= now_ns - kMainWindowNs) {
            s->presents -= s->recent.front().second;
            s->recent.pop_front();
        }
        s->gpu.clear();
        m_lost += s->gpuReader->read(s->gpu);
        const uint64_t written = s->reader->cursor();
        if (written != s->lastWritten) {
            s->lastWritten = written;
            s->lastAdvanceNs = now_ns;
        }
    }
    for (auto &c : m_clients) {
        // An ended client keeps its series as they were: the pages hold
        // their last picture instead of running empty.
        if (c->ended)
            continue;
        // One swapchain per client: the main one, with the most presents
        // of the last kMainWindowNs; of equals the larger, then the
        // newest. A launcher's or overlay's second swapchain stays aside.
        Swapchain *primary = nullptr;
        auto area = [](const Swapchain *s) { return uint64_t(s->header->width) * s->header->height; };
        c->others.clear();
        for (auto &s : m_swapchains) {
            if (s->client != c.get() || !s->header)
                continue;
            if (!primary || s->presents > primary->presents
                || (s->presents == primary->presents && area(s.get()) >= area(primary)))
                primary = s.get();
        }
        for (auto &s : m_swapchains) {
            if (s->client == c.get() && s->header && s.get() != primary)
                c->others.push_back({s->header->width, s->header->height, s->header->present_mode,
                                     double(s->presents) * 1e9 / double(kMainWindowNs)});
        }
        if (!primary) {
            c->addGap(now_ns, interval_ns);
            continue;
        }
        if (!primary->pending.empty()) {
            c->width = primary->header->width;
            c->height = primary->header->height;
            c->format = primary->header->format;
            c->presentMode = primary->header->present_mode;
            c->colorSpace = primary->header->color_space;
            c->device = FrameClient::deviceOf(*primary->header);
            c->unlocked = (primary->header->flags & GPUWATCH_SHM_FLAG_UNLOCKED) != 0;
        }
        c->addFrames(now_ns, interval_ns, primary->pending, primary->prevPresentNs, primary->prevPresentSpentNs);
        const gpuwatch_shm_header *h = primary->header;
        auto get = [](const uint64_t &v) { return __atomic_load_n(&v, __ATOMIC_RELAXED); };
        c->gpuStats = {get(h->gpu_frames),           get(h->gpu_frames_incomplete),
                       get(h->gpu_submissions),      get(h->gpu_submissions_copy),
                       get(h->gpu_submissions_full), get(h->gpu_submissions_other),
                       get(h->gpu_busy_ns),          get(h->gpu_overlap_ns)};
        c->addGpu(now_ns, interval_ns, primary->gpu);
    }
    for (auto &s : m_swapchains) {
        if (!s->pending.empty()) {
            s->prevPresentNs = s->pending.back().present_ns;
            s->prevPresentSpentNs = s->pending.back().present_spent_ns;
        }
    }
}

bool FrameClients::Incompatible::running() const
{
    return pid > 0 && startTime && processStartTime(pid) == startTime;
}
