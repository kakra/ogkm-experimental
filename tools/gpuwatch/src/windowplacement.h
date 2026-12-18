// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Where gpuwatch's window goes at the start, from what it kept at the
// last end, and the KWin script that puts it there on Wayland, where a
// client neither learns nor sets its position. Logical pixels in the
// desktop's global coordinates, as the screens' geometry.
namespace WindowPlacement {

struct Rect
{
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool operator==(const Rect &o) const
    {
        return x == o.x && y == o.y && width == o.width && height == o.height;
    }
};

// The kept size, no larger than the largest screen; nullopt for a size
// that is no size, or no screen.
std::optional<Rect> fitSize(int width, int height, const std::vector<Rect> &screens);

// The kept rectangle on the screen under the middle of its top edge (the
// title bar), shrunk to that screen and moved into it. nullopt where no
// screen is there any more: then the window manager places it.
std::optional<Rect> fitOnScreen(const Rect &kept, const std::vector<Rect> &screens);

// "x y" as the KWin script reports the frame's position.
std::string formatPosition(int x, int y);
bool parsePosition(const std::string &text, int &x, int &y);

// The script for KWin: finds the first normal window of the process,
// moves its frame to the position if there is one (keeping the size the
// client chose), and reports the frame's position at every change, by
// calling method(string "x y") of the interface at path of the D-Bus
// service.
struct ScriptTarget
{
    std::string service;
    std::string path;
    std::string interface;
    std::string method;
};
std::string kwinScript(int64_t pid, const std::optional<Rect> &moveTo, const ScriptTarget &target);

// The script for KWin that keeps the first normal window of the process
// above the others (or no longer): at once where it is there already,
// else as soon as it shows up, which at a start under load can take
// seconds.
std::string keepAboveScript(int64_t pid, bool on);

// The script for KWin that reports, once, the output each window of the
// processes is on, one window a line, "pid fullscreen area output"
// (display::parseWindows() reads it), as the single argument of the
// target's method.
std::string outputsScript(const std::vector<int64_t> &pids, const ScriptTarget &target);

} // namespace WindowPlacement
