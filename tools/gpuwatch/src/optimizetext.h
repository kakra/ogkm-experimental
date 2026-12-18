// SPDX-License-Identifier: MIT
#pragma once

#include "catalog.h"
#include "clocksource.h"
#include "optimize.h"

#include <QString>

#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The Optimize page's text: the findings of a summary or of the live view
// with their figures and options, as plain rich text (headings, lines,
// three-dot scales), without cards or charts yet.
namespace optimizetext {

struct Input
{
    // The live view (its entries) or the summary of the recorded window.
    bool live = false;
    optimize::Summary summary;
    std::vector<optimize::Live::Entry> entries;
    int64_t now_ns = 0;                 // for "gone 40 s ago"
    const catalog::Catalog *catalog = nullptr;
    catalog::Context context;
    // "DP-2, 3840×2160 at 60.00 Hz, VRR off", or why it is not known.
    std::string output;
    bool outputKnown = false;
    // The main swapchain's VkPresentModeKHR, -1 unknown: FIFO is vsync.
    int presentMode = -1;
    // Processes holding VRAM besides the application, the most first;
    // holdersKnown false where the driver does not report them.
    std::vector<std::pair<std::string, uint64_t>> vramHolders;
    bool holdersKnown = false;
    // While the verdict is other load: the busiest other processes.
    std::vector<std::string> otherLoad;
    QString muted = QStringLiteral("#888888");      // colour of dimmed text
    // The kernel's clock source, for a note where it is not the TSC.
    clocksource::Info clock;
    bool x86 = clocksource::kX86;
    // Findings whose options show in full: their "N more" link
    // ("more:<id>") was followed.
    std::set<std::string> expanded;
};

// "Not smooth", "Tight", "Smooth", "No frames".
QString statusText(optimize::Status status);
// The finding's title: "VRAM full", "CPU · one thread".
QString title(const std::string &id);
// "●●○"
QString dots(int level);

// In live mode at most this many problems with this many options each;
// in the summary this many options each. Hints do not count.
constexpr int kLiveProblems = 3;
constexpr int kLiveOptions = 2;
constexpr int kMaxOptions = 4;

QString html(const Input &in);

} // namespace optimizetext
