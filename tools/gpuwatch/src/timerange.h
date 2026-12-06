// SPDX-License-Identifier: MIT
#pragma once

#include <optional>
#include <string>

// Text of a time range marked on a page, as its summary window shows and
// edits it: ages before now as offsets, or times of day when pinned.

// An age (s) as an offset before now, with its unit as the crosshair
// writes it: "−30 s", "−2:00 min", "−1:02:03 h".
std::string formatOffset(double age);
// A length of time (s) the same way, without the sign: "45 s", "2:35 min".
std::string formatDuration(double seconds);
// The inverse of formatOffset(), the sign ("-" or "−") and the unit
// optional: "−2:00 min", "-90 s", "90", "1:30" (minutes and seconds),
// "1:02:03 h", "5 min", "2 h"; the age in seconds, nullopt where the text
// is none.
std::optional<double> parseOffset(const std::string &text);

// A time of day in seconds since midnight as "12:31:05".
std::string formatClock(int seconds);
// The inverse: "12:31" or "12:31:05"; nullopt where the text is none.
std::optional<int> parseClock(const std::string &text);

// Whether a range from oldest to newest age (s) can be summarized: the
// start before the end, the end not in the future, the start within the
// history kept (s). An empty string where it can, else the reason.
std::string checkRange(double oldest, double newest, double history);
