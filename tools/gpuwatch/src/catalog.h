// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>

#include <cmath>
#include <set>
#include <string>
#include <vector>

// The options the Optimize page offers for a finding: settings most games
// have, each with what it takes load from, how much it gains and how much
// it costs to look at, by experience over many games, not measured for
// the game that runs. A data file (data/optimize-catalog.json, built in
// as a resource), so a catalog of the same format, e.g. one for a single
// game, can overlay it: same option IDs replace, new ones add.
namespace catalog {

// The format of the file; a file of another format is not read.
constexpr int kFormat = 1;

// Three steps each: 1 small, 2 medium, 3 large gain; 1 barely, 2
// somewhat, 3 clearly visible.
struct Option
{
    std::string id;
    // To lower a setting, for a problem; empty where it is never lowered
    // (anisotropic filtering costs little and shows a lot).
    std::string text;
    // To raise it, where there is room; empty where it is not raised.
    std::string raise;
    std::set<std::string> affects;      // "GPU", "VRAM", "CPU"
    int gain = 1;
    int visual = 1;
    bool verified = true;               // tried on the test system
    std::string source;
    std::vector<std::string> findings;  // the findings it helps
    // A hint, not a setting: shown after the settings of its findings,
    // or, without findings, in the notes section.
    bool note = false;
    // A frame cap: its value is computed (frameCap()), "{fps}" in the
    // text stands for it.
    bool frameCap = false;
    // Conditions, all must hold; empty or NaN: none.
    struct When
    {
        std::string vendor;                 // "nvidia", "amd", "intel"
        std::vector<std::string> gpuName;   // one of these in the GPU's name
        std::vector<std::string> notGpuName;
        unsigned minHeight = 0;             // of the swapchain
        double minLowFps = NAN;             // Summary::lowFps
        double minMedianFps = NAN;
        std::vector<std::string> allFindings, noFindings;
        bool noCap = false;                 // no active frame cap
    } when;
    // Gain against visual cost: the higher, the earlier.
    int value() const { return gain - visual; }
};

struct Catalog
{
    int format = kFormat;
    std::string name;
    std::vector<Option> options;
    const Option *find(const std::string &id) const;
};

// Reads a catalog; on an error returns false and says why.
bool parse(const QByteArray &json, Catalog &out, std::string &error);
// The built-in catalog (the resource :/optimize/catalog.json).
const Catalog &builtIn();
// base with overlay over it.
Catalog overlay(const Catalog &base, const Catalog &overlay);

// What the conditions are checked against.
struct Context
{
    std::string vendor;         // "nvidia", "amd", "intel", empty unknown
    std::string gpuName;
    unsigned width = 0, height = 0;
    double lowFps = NAN, medianFps = NAN;
    bool capActive = false;
    std::set<std::string> findings;     // the summary's
};
bool applies(const Option &o, const Context &c);

// The resource a finding is short of: "GPU", "VRAM", "CPU", or "" where
// it is none of them (stutter, stalls, an unsteady cap).
std::string resourceOf(const std::string &finding);
// The options for a finding whose conditions hold: those that take load
// from its resource alone, then those that take it among others, then
// the rest; within each the best value first (then the larger gain,
// then by ID). Unverified ones after the others, then its hints.
std::vector<const Option *> forFinding(const Catalog &cat, const std::string &finding, const Context &c);
// The options to raise where only the resources in room have room: those
// that take load from these alone, the most visible at the least cost
// first.
std::vector<const Option *> toRaise(const Catalog &cat, const std::set<std::string> &room, const Context &c);
// The hints without a finding whose conditions hold, for the notes
// section.
std::vector<const Option *> notes(const Catalog &cat, const Context &c);

// A frame cap a little below what the game holds nearly always (lowFps,
// the 5th percentile), or one step below a cap that does not hold
// (below, NaN otherwise). Without VRR only a whole divisor of the
// refresh rate (60 Hz: 30; 144 Hz: 72, 48, 36), else the frames come at
// uneven distances; with VRR a multiple of 5 a few fps below the refresh
// rate, so VRR stays on. Without a refresh rate as for 60 Hz. Never below
// kCapMin; below floor (default kCapFloor) it says so.
constexpr double kCapMin = 30;
constexpr double kCapFloor = 60;
constexpr double kVrrMargin = 3;
struct Cap
{
    double fps = NAN;           // NaN: no cap to suggest
    bool belowFloor = false;    // too few for fast games
    bool divisor = false;       // a divisor of the refresh rate (no VRR)
};
Cap frameCap(double lowFps, double refreshHz, int vrr, double below = NAN, double floor = kCapFloor);
// With VRR at its ceiling (optimize::id::VrrCeiling): kVrrMargin below
// the refresh rate in whole fps (57 at 60 Hz, 162 at 164.97 Hz), so the
// frames stay in VRR's range; NaN without a refresh rate. Never below
// the floor: the refresh rate itself was held.
Cap ceilingCap(double refreshHz);

} // namespace catalog
