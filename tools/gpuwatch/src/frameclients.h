// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "framering.h"
#include "seriesstore.h"

// A process that presents with the gpuwatch layer loaded: its frame data
// over all of its swapchains, one at a time.
class FrameClient
{
public:
    int pid = 0;
    uint64_t startTime = 0;
    std::string comm, exe, app, engine;
    // Of the swapchain it presents on now (a new one after a resize):
    // image size, VkFormat, VkPresentModeKHR and VkColorSpaceKHR.
    uint32_t width = 0, height = 0, format = 0, presentMode = 0, colorSpace = 0;
    int64_t firstSeenNs = 0;
    bool ended = false;     // its files are gone
    // The GPU its swapchain's device runs on, as the layer reports it;
    // vendor 0 if the layer did not (an older one).
    struct Device
    {
        unsigned vendor = 0, device = 0;
        std::string pci;    // "0000:01:00.0" as in sysfs; empty if unknown
        bool operator==(const Device &o) const { return vendor == o.vendor && device == o.device && pci == o.pci; }
    } device;
    // The device of a layer's header.
    static Device deviceOf(const gpuwatch_shm_header &h);
    // The layer could not lock its file or GPU timing in RAM (see
    // GPUWATCH_SHM_FLAG_UNLOCKED): under memory pressure the measuring
    // itself may then stall the game's threads.
    bool unlocked = false;

    // Per gpuwatch sample: frames per second, and the frame time in ms as
    // min..max with the mean of the interval.
    SeriesStore fps, frameTime;
    // GPU busy time per frame in ms (min..max with the mean of the frames
    // whose GPU time came in the interval); gaps without a reader's
    // measurements.
    SeriesStore gpuTime;
    // How the layer's GPU timing goes (counts since the device was made),
    // see gpuwatch_shm_header.
    struct GpuStats
    {
        uint64_t frames = 0, framesIncomplete = 0, submissions = 0, copy = 0, full = 0, other = 0;
        uint64_t busyNs = 0, overlapNs = 0;
    } gpuStats;
    // A line on it for tooltips, empty while nothing was measured.
    std::string gpuStatsText() const;

    // The name to show: the executable, else comm.
    std::string name() const;
    // "<name> · DXVK · 2560×1440 · FIFO · HDR10", the engine only if
    // named, the colour space only if it is not plain sRGB.
    std::string label() const;
    // Its other swapchains, if it presents on several: their size, mode
    // and presents per second. Only the main one counts (see
    // FrameClients::kMainWindowNs).
    struct Other
    {
        uint32_t width = 0, height = 0, presentMode = 0;
        double fps = 0;
    };
    std::vector<Other> others;
    // Its swapchain in full, for a tooltip: "2560×1440, FIFO (vsync),
    // A2B10G10R10, HDR10", the others not counted, and whether the
    // layer's memory is not locked; empty before the layer reported one.
    std::string swapchainText() const;
    // "FIFO", "Mailbox", ...; null for a mode without a name here.
    static const char *presentModeName(uint32_t mode);
    // Whether a present mode waits for the display's refresh (vsync).
    static bool vsyncMode(uint32_t mode) { return mode == 2 || mode == 3; }
    // "HDR10", "scRGB", "Display P3", ...; null for sRGB (the default)
    // and for colour spaces without a name here.
    static const char *colorSpaceName(uint32_t colorSpace);
    // Whether a colour space is one for HDR output (PQ, HLG, scRGB, linear
    // BT.2020).
    static bool hdrColorSpace(uint32_t colorSpace);
    // "B8G8R8A8 sRGB", "A2B10G10R10", "RGBA16F" for the formats swapchains
    // usually have, else "VkFormat <n>".
    static std::string formatName(uint32_t format);
    int64_t lastFrameNs() const { return m_lastFrameNs; }
    // The thread that presented the latest frame, 0 before the first.
    int presentTid() const { return m_presentTid; }
    // Whether a frame came within the last 2 s.
    bool presenting(int64_t now_ns) const;

    // A gap: no frame for longer than gapNs(), as while a game loads or
    // hangs. In a gap the frame series have no values (a hole, not a
    // frame time that climbs), and the frame that ends it is no frame of
    // the statistics: its time is the gap's.
    // The time without a frame that makes a gap: kGapFactor × the median
    // of the recent frame times, at least kMinGapNs.
    static constexpr int64_t kMinGapNs = 1'000'000'000LL;
    static constexpr int kGapFactor = 4;
    int64_t gapNs() const;
    // The time of the last frame while in a gap, else 0.
    int64_t gapSince(int64_t now_ns) const;
    // Per sample the share of its interval in a gap, 0..1.
    SeriesStore gaps;

    struct Stats
    {
        // 1 % low: the frame rate of the 99th percentile frame time.
        double low1_10s = NAN, low1_60s = NAN;
        // 0.1 % low: of the 99.9th percentile, only from kMinFrames01
        // frames in the window on, below that a single frame decides.
        double low01_10s = NAN, low01_60s = NAN;
        // Frame time percentiles in ms, [0] over 10 s, [1] over a minute;
        // P99.9 only from kMinFrames01 frames on.
        double p95[2] = {NAN, NAN}, p99[2] = {NAN, NAN}, p999[2] = {NAN, NAN};
        // Of the slowest frame.
        double min10s = NAN, min60s = NAN;
        // Median time per frame the presenting thread waited in
        // vkAcquireNextImage(2)KHR over 10 s, in ms: with FIFO most of
        // the frame when the application is faster than the display.
        double acquire10s = NAN;
        // GPU busy time per frame over 10 s, median in ms, and what the GPU
        // could render at that: 1000 / gpu10s. An estimate at the clocks
        // the GPU ran at, which drop when a limiter leaves it idle.
        double gpu10s = NAN, gpuMax = NAN;
        // The GPU was busy for most of the frame time (≥ 90 %).
        bool gpuLimited = false;
        size_t gpuFrames10s = 0;
        size_t frames10s = 0;
    };
    Stats stats(int64_t now_ns) const;

    // Medians over a short window, for telling what limits the frames.
    struct Window
    {
        size_t frames = 0;
        double frameMs = NAN;       // median frame time
        double jitter = NAN;        // P95 / median frame time
        double blockedMs = NAN;     // median wait in present, acquire and fences per frame
        double gpuMs = NAN;         // median GPU time, NaN without measurements
        double spike = NAN;         // longest / median frame time
        // GPU time of the window's frames over their frame times, 0..1:
        // busy time is counted once per time (see the layer), so this
        // never exceeds 1, unlike a ratio of medians.
        double gpuShare = NAN;
    };
    Window window(int64_t now_ns, int64_t window_ns) const;
    // The frames of the interval ending at now_ns, and how many of them
    // took at least spikeMs.
    struct Counts
    {
        int frames = 0, spikes = 0;
    };
    Counts counts(int64_t now_ns, int64_t interval_ns, double spikeMs) const;
    static constexpr size_t kMinFrames01 = 1000;
    // Frames kept for the statistics: a minute at up to 1000 fps.
    static constexpr size_t kMaxRecent = 60000;

    // Feeds the frames of one interval of length interval_ns ending at
    // now_ns. Frame times need the previous present: prev_ns is that of
    // the swapchain the frames come from, 0 if unknown, and
    // prevPresentSpent_ns the time spent in its call, which lies in the
    // first frame's time.
    void addFrames(int64_t now_ns, int64_t interval_ns, const std::vector<FrameRecord> &frames,
                   int64_t prev_ns, uint32_t prevPresentSpent_ns = 0);
    // An interval without data, e.g. after the client ended.
    void addGap(int64_t now_ns, int64_t interval_ns);
    // GPU times that came in during the interval, for earlier frames.
    void addGpu(int64_t now_ns, int64_t interval_ns, const std::vector<GpuRecord> &records);

private:
    struct Frame
    {
        int64_t t_ns;
        float frame_ms;
        float acquire_ms;
        float blocked_ms;           // the previous present, acquire and waits
    };
    std::deque<Frame> m_recent;     // the last 60 s
    struct Gpu
    {
        int64_t t_ns;               // the frame's present
        float busy_ms;
    };
    std::deque<Gpu> m_gpu;          // the last 60 s
    std::deque<float> m_typical;    // the latest frame times outside gaps, ms
    int64_t m_lastFrameNs = 0;
    int m_presentTid = 0;
};

// Finds the files of the gpuwatch layer, reads them and keeps a
// FrameClient per process. Files of processes that are gone are removed.
class FrameClients
{
public:
    explicit FrameClients(std::string dir = "/dev/shm");
    ~FrameClients();
    FrameClients(const FrameClients &) = delete;
    FrameClients &operator=(const FrameClients &) = delete;

    // Looks for new and vanished files; about once a second is enough.
    void scan(int64_t now_ns);
    // Reads new frames into the clients, once per gpuwatch sample, and
    // tells the layers that a reader is there.
    void sample(int64_t now_ns, int64_t interval_ns);

    // Oldest first. Ended clients stay, up to kKeepEnded of them.
    const std::vector<std::unique_ptr<FrameClient>> &clients() const { return m_clients; }
    int activeCount() const;
    // Records the layer overwrote before gpuwatch read them.
    uint64_t lostRecords() const { return m_lost; }
    // Files of a layer with another protocol version (or not a layer
    // file at all): left alone, neither read nor removed.
    struct Incompatible
    {
        std::string name;
        int pid = 0;                // from the file name
        uint32_t version = 0;       // of the layer, 0 if not a layer file
        uint64_t startTime = 0;     // of the process when the file was found
        std::string comm;
        // Whether the process that wrote it still runs.
        bool running() const;
    };
    const std::vector<Incompatible> &incompatible() const { return m_incompatible; }

    static constexpr int kKeepEnded = 8;
    // Of a client that presents on several swapchains, the one with the
    // most presents in this time is the main one: its frames, size and
    // present mode are the client's.
    static constexpr int64_t kMainWindowNs = 1'000'000'000LL;

private:
    struct Swapchain;
    void open(const std::string &name, int64_t now_ns);
    void close(Swapchain &s, bool remove);
    FrameClient *clientFor(const gpuwatch_shm_header &h, int64_t now_ns);

    std::string m_dir;
    std::vector<std::unique_ptr<Swapchain>> m_swapchains;
    std::vector<std::unique_ptr<FrameClient>> m_clients;
    std::vector<FrameRecord> m_frames;
    std::vector<Incompatible> m_incompatible;
    uint64_t m_lost = 0;
};

// The start time of a process (field 22 of /proc/<pid>/stat), 0 if there
// is no such process.
uint64_t processStartTime(int pid);
