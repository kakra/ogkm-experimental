// SPDX-License-Identifier: MIT
#include "windowplacement.h"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace WindowPlacement {

namespace {

bool contains(const Rect &r, int x, int y)
{
    return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// A JavaScript string literal.
std::string quoted(const std::string &s)
{
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\x%02x", static_cast<unsigned char>(c));
            out += buf;
        } else {
            out += c;
        }
    }
    return out + "\"";
}

} // namespace

std::optional<Rect> fitSize(int width, int height, const std::vector<Rect> &screens)
{
    if (width <= 0 || height <= 0 || screens.empty())
        return std::nullopt;
    int maxWidth = 0;
    int maxHeight = 0;
    for (const Rect &s : screens) {
        maxWidth = std::max(maxWidth, s.width);
        maxHeight = std::max(maxHeight, s.height);
    }
    if (maxWidth <= 0 || maxHeight <= 0)
        return std::nullopt;
    return Rect{0, 0, std::min(width, maxWidth), std::min(height, maxHeight)};
}

std::optional<Rect> fitOnScreen(const Rect &kept, const std::vector<Rect> &screens)
{
    if (kept.width <= 0 || kept.height <= 0)
        return std::nullopt;
    const int topX = kept.x + kept.width / 2;
    const int topY = kept.y;
    auto it = std::find_if(screens.begin(), screens.end(),
                           [&](const Rect &s) { return contains(s, topX, topY); });
    if (it == screens.end())
        return std::nullopt;
    const Rect &s = *it;
    Rect r = kept;
    r.width = std::min(r.width, s.width);
    r.height = std::min(r.height, s.height);
    r.x = std::clamp(r.x, s.x, s.x + s.width - r.width);
    r.y = std::clamp(r.y, s.y, s.y + s.height - r.height);
    return r;
}

std::string formatPosition(int x, int y)
{
    return std::to_string(x) + ' ' + std::to_string(y);
}

bool parsePosition(const std::string &text, int &x, int &y)
{
    std::istringstream in(text);
    int px = 0;
    int py = 0;
    if (!(in >> px >> py))
        return false;
    in >> std::ws;
    if (!in.eof())
        return false;
    x = px;
    y = py;
    return true;
}

std::string kwinScript(int64_t pid, const std::optional<Rect> &moveTo, const ScriptTarget &target)
{
    std::ostringstream js;
    js << "(function () {\n"
          "    const pid = " << pid << ";\n";
    if (moveTo)
        js << "    const moveTo = {x: " << moveTo->x << ", y: " << moveTo->y << "};\n";
    else
        js << "    const moveTo = null;\n";
    js << "    let tracked = null;\n"
          "    function report() {\n"
          "        const g = tracked.frameGeometry;\n"
          "        callDBus(" << quoted(target.service) << ", " << quoted(target.path) << ", "
       << quoted(target.interface) << ", " << quoted(target.method) << ",\n"
          "                 Math.round(g.x) + \" \" + Math.round(g.y));\n"
          "    }\n"
          "    function track(w) {\n"
          "        if (tracked || w.pid != pid || !w.normalWindow)\n"
          "            return;\n"
          "        tracked = w;\n"
          "        workspace.windowAdded.disconnect(track);\n"
          "        if (moveTo) {\n"
          "            const g = w.frameGeometry;\n"
          "            w.frameGeometry = {x: moveTo.x, y: moveTo.y, width: g.width, height: g.height};\n"
          "        }\n"
          "        w.frameGeometryChanged.connect(report);\n"
          "        report();\n"
          "    }\n"
          "    workspace.windowAdded.connect(track);\n"
          "    for (const w of workspace.windowList())\n"
          "        track(w);\n"
          "})();\n";
    return js.str();
}

std::string outputsScript(const std::vector<int64_t> &pids, const ScriptTarget &target)
{
    std::ostringstream js;
    js << "(function () {\n"
          "    const pids = [";
    for (size_t i = 0; i < pids.size(); ++i)
        js << (i ? ", " : "") << pids[i];
    js << "];\n"
          "    const lines = [];\n"
          "    for (const w of workspace.windowList()) {\n"
          "        if (pids.indexOf(w.pid) < 0 || !w.output || !(w.normalWindow || w.fullScreen))\n"
          "            continue;\n"
          "        const g = w.frameGeometry;\n"
          "        lines.push(w.pid + \" \" + (w.fullScreen ? 1 : 0) + \" \" + Math.round(g.width * g.height)\n"
          "                   + \" \" + w.output.name);\n"
          "    }\n"
          "    callDBus(" << quoted(target.service) << ", " << quoted(target.path) << ", "
       << quoted(target.interface) << ", " << quoted(target.method) << ", lines.join(\"\\n\"));\n"
          "})();\n";
    return js.str();
}

std::string keepAboveScript(int64_t pid, bool on)
{
    std::ostringstream js;
    js << "(function () {\n"
          "    const pid = " << pid << ";\n"
          "    let done = false;\n"
          "    function apply(w) {\n"
          "        if (done || w.pid != pid || !w.normalWindow)\n"
          "            return;\n"
          "        done = true;\n"
          "        workspace.windowAdded.disconnect(apply);\n"
          "        w.keepAbove = " << (on ? "true" : "false") << ";\n"
          "    }\n"
          "    workspace.windowAdded.connect(apply);\n"
          "    for (const w of workspace.windowList())\n"
          "        apply(w);\n"
          "})();\n";
    return js.str();
}

} // namespace WindowPlacement
