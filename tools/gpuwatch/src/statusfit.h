// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// Which state LEDs under the sidebar entries give way first when the
// sidebar is too short for all of them, before it scrolls.
namespace statusfit {

// Routine states (the GPU idles, a display clock limit, the layer's
// application) may give way; critical ones (thermal or power limits, a
// stopped fan, video memory pressure) never do.
constexpr int kRoutine = 0;
constexpr int kCritical = 1;

struct Item
{
    int priority = kRoutine;
    bool lit = false;           // on or glowing on: never hidden
    int64_t lastActiveNs = -1;  // -1: never active
};

// A LED that showed stays at least this long after it was last active
// before it may give way, so the sidebar doesn't twitch.
constexpr int64_t kHoldNs = 60'000'000'000LL;

// The items that may be hidden at now_ns, in the order they are hidden:
// the routine ones that are not lit and were last active at least kHoldNs
// ago, the one inactive for longest first (never active before all
// others).
std::vector<size_t> hideOrder(const std::vector<Item> &items, int64_t now_ns);

// When the sidebar applies a new layout of its LEDs: not while the mouse
// is over it, and at most every kIntervalNs; the LEDs' colours change
// live regardless.
class LayoutGate
{
public:
    static constexpr int64_t kIntervalNs = 3'000'000'000LL;
    // Something changed that may move LEDs.
    void request() { m_pending = true; }
    bool pending() const { return m_pending; }
    // Whether to apply the layout now; true takes the request.
    bool due(int64_t now_ns, bool hovered);

private:
    bool m_pending = false;
    int64_t m_lastNs = 0;
};

} // namespace statusfit
