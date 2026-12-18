// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// The display outputs as the kernel's DRM drivers have them: the mode
// each active output runs at, its refresh rate, whether its monitor can
// do VRR and whether VRR is on now. Read from /dev/dri/card* without
// becoming DRM master, so without the compositor's help; for the
// Optimize page's target frame rate and frame cap.
namespace display {

// What a DRM device says, as libdrm returns it: the part of a mode the
// refresh rate is computed from, the CRTCs and connectors with their
// properties by name. Filled by a Reader, so the rules below can be
// tested with fixture values.
struct Mode
{
    uint32_t clockKHz = 0;
    uint16_t hdisplay = 0, htotal = 0, vdisplay = 0, vtotal = 0, vscan = 0;
    uint32_t flags = 0;     // DRM_MODE_FLAG_*
};

struct Crtc
{
    uint32_t id = 0;
    bool active = false;    // a mode is set
    Mode mode;
    std::map<std::string, uint64_t> props;
};

struct Connector
{
    uint32_t id = 0;
    std::string name;       // "DP-1", "HDMI-A-2", as KWin and sysfs name it
    bool connected = false;
    uint32_t crtc = 0;      // the CRTC that drives it, 0 none
    std::map<std::string, uint64_t> props;
};

struct Card
{
    std::string name;       // "card1"
    std::string error;      // why it could not be read; the rest is empty then
    std::vector<Crtc> crtcs;
    std::vector<Connector> connectors;
};

// Reads all cards; an implementation per source.
class Reader
{
public:
    virtual ~Reader() = default;
    virtual std::vector<Card> read() = 0;
};

// The cards in dir (/dev/dri) through libdrm; without libdrm at build
// time, one that says so.
std::unique_ptr<Reader> drmReader(const std::string &dir = "/dev/dri");

// An output that shows something: a connected connector with an active
// CRTC.
struct Output
{
    std::string card, name;
    uint32_t width = 0, height = 0;
    // From the mode's pixel clock and totals, NaN where they are 0.
    double refreshHz = NAN;
    // 1 yes, 0 no, -1 where the driver has no such property: the
    // monitor can do VRR (connector property vrr_capable); VRR is on now
    // (CRTC property VRR_ENABLED, which the compositor sets, KWin only
    // for a fullscreen game with its policy "automatic").
    int vrrCapable = -1, vrrEnabled = -1;
};

struct Snapshot
{
    bool read = false;              // false before the first read
    std::vector<Output> outputs;
    // Cards that could not be read, and why ("card1: permission denied");
    // where no output was found, they explain the empty values.
    std::vector<std::string> problems;
    // The output each process's window is on, by its connector name, as
    // the compositor told it (KWin: Outputs::setWindows()).
    std::map<int64_t, std::string> windows;
};

// The refresh rate of a mode in Hz, as the kernel computes it
// (drm_mode_vrefresh), exact rather than rounded; NaN for no mode.
double refreshHz(const Mode &mode);
// The active outputs of the cards, in their order.
Snapshot outputs(const std::vector<Card> &cards);

// Which output an application presents on, by the rules in this order:
// the one output with VRR on (the compositor switches it on for a
// fullscreen game), the one output whose mode is the swapchain's size,
// the outputs of its size (or, with none of its size, all of them) when
// they share the refresh rate and VRR state (Alike: the target is the
// same on each, index the first of them), the output the compositor
// puts the process's window on (Snapshot::windows), the only output
// there is. None where these leave a choice or nothing.
struct Match
{
    int index = -1;             // into Snapshot::outputs, -1 unknown
    enum class By { None, Vrr, Size, Alike, Window, Only } by = By::None;
    // Alike: all of them, index the first.
    std::vector<int> alike;
    // Why it is that one, or why none: for a tooltip.
    std::string reason;
};
// Refresh rates this close (relative) count as the same for Alike.
constexpr double kAlikeRefresh = 0.005;
Match match(const Snapshot &snapshot, uint32_t width, uint32_t height, int64_t pid = 0);
// Whether a match left a choice that the compositor could settle: more
// than one output and none told.
bool undecided(const Snapshot &snapshot, const Match &match);

// The windows' outputs from the KWin script's report, one window a line:
// "pid fullscreen area output". Of several windows of a process, a
// fullscreen one, else the largest, tells.
std::map<int64_t, std::string> parseWindows(const std::string &report);

// "DP-1, 2560×1440 at 164.97 Hz, VRR on" ("VRR off", "no VRR", "VRR
// unknown"), for tooltips.
std::string describe(const Output &output);
// The matched output described, "DP-2 or DP-3, 3840×2160 at 60.00 Hz,
// VRR off" for alike ones; "" where none matched.
std::string describe(const Snapshot &snapshot, const Match &match);

// Reads the outputs in a thread of its own, every kPeriodNs: they change
// rarely (a mode set, VRR switched as a game goes fullscreen), and a
// read is a few ioctls per card, which the thread that samples should
// not wait for.
class Outputs
{
public:
    explicit Outputs(std::unique_ptr<Reader> reader = drmReader());
    ~Outputs();
    Outputs(const Outputs &) = delete;
    Outputs &operator=(const Outputs &) = delete;

    static constexpr int64_t kPeriodNs = 2'000'000'000LL;
    void start(int64_t period_ns = kPeriodNs);
    // Reads now, in the calling thread; for tests and before start().
    void readNow();
    Snapshot latest() const;
    // The outputs of the processes' windows, as the compositor told them.
    void setWindows(std::map<int64_t, std::string> windows);

private:
    void run(int64_t period_ns);

    std::unique_ptr<Reader> m_reader;
    std::thread m_thread;
    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    bool m_stop = false;
    Snapshot m_latest;          // under m_mutex
    std::map<int64_t, std::string> m_windows;   // under m_mutex
};

} // namespace display
