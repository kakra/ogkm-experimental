// SPDX-License-Identifier: MIT
#include "optimizetext.h"

#include <QCoreApplication>
#include <QStringList>

#include "frameclients.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace optimizetext {

namespace {

using optimize::Finding;
using optimize::Impact;
using optimize::Kind;
namespace id = optimize::id;

QString tr(const char *s)
{
    return QCoreApplication::translate("Optimize", s);
}

QString esc(const std::string &s)
{
    return QString::fromStdString(s).toHtmlEscaped();
}

QString num(double v, int decimals = 0)
{
    return std::isnan(v) ? QStringLiteral("–") : QString::number(v, 'f', decimals);
}

QString percent(double share)
{
    return std::isnan(share) ? QStringLiteral("–") : QStringLiteral("%1 %").arg(std::lround(share * 100));
}

// "60", "164.97": whole where it is close to it.
QString hz(double v)
{
    const double whole = std::round(v);
    return std::abs(v - whole) < 0.05 ? num(whole) : num(v, 2);
}

QString gib(uint64_t bytes)
{
    return QString::number(double(bytes) / double(1ULL << 30), 'f', 1);
}

QString duration(int64_t ns)
{
    const int64_t s = ns / 1'000'000'000LL;
    return QStringLiteral("%1:%2 min").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

// The figures that triggered it, one line.
QString figures(const Finding &f, const Input &in)
{
    const optimize::Figures &g = f.figures;
    QStringList parts;
    auto vram = [&] {
        if (g.vramPeakBytes && g.vramTotal)
            parts << tr("VRAM up to %1 of %2 GiB").arg(gib(g.vramPeakBytes), gib(g.vramTotal));
        else if (!std::isnan(g.vramPeak))
            parts << tr("VRAM up to %1").arg(percent(g.vramPeak));
    };
    if (f.id == id::VramFull || f.id == id::VramTight) {
        vram();
        if (!std::isnan(g.refusedPerSecond))
            parts << tr("%1 refused allocations/s").arg(num(g.refusedPerSecond));
    } else if (f.id == id::HeadroomVram) {
        vram();
    } else if (f.id == id::GpuBound) {
        parts << tr("GPU busy for %1 of the frame time").arg(percent(g.gpuShareMedian));
        if (!std::isnan(g.gpuUtilizationMedian))
            parts << tr("%1 by its driver").arg(percent(g.gpuUtilizationMedian));
    } else if (f.id == id::HeadroomGpu) {
        parts << tr("GPU at most %1 of the frame time, %2 in the median")
                     .arg(percent(g.gpuSharePeak), percent(g.gpuShareMedian));
    } else if (f.id == id::CpuThread) {
        if (!g.thread.empty() && g.threadShare >= optimize::kThreadConcentrated)
            parts << tr("thread “%1” in %2 of it").arg(esc(g.thread), percent(g.threadShare));
        else
            parts << tr("several threads take turns: one setting helps little");
        parts << tr("busiest thread %1 % of a core").arg(num(g.busiestMedian));
    } else if (f.id == id::CpuAll || f.id == id::CpuThrottled) {
        parts << tr("busiest thread %1 % of a core").arg(num(g.busiestMedian));
    } else if (f.id == id::CpuOther) {
        if (!in.otherLoad.empty()) {
            QStringList names;
            for (const std::string &o : in.otherLoad)
                names << esc(o);
            parts << names.join(QStringLiteral(", "));
        }
    } else if (f.id == id::RamStalls || f.id == id::IoStalls) {
        parts << tr("stalled %1 of the time").arg(percent(g.stallMedian));
        if (!std::isnan(g.swapInsMedian))
            parts << tr("%1 pages/s from swap").arg(num(g.swapInsMedian));
        if (!std::isnan(g.faultsMedian))
            parts << tr("%1 major faults/s").arg(num(g.faultsMedian));
    } else if (f.id == id::Stutter) {
        parts << tr("%1 spikes a minute").arg(num(g.spikesPerMinute, 1));
        QStringList causes;
        for (const auto &c : g.causes)
            causes << QStringLiteral("%1 %2").arg(c.first == "unclear" ? tr("no clear cause") : title(c.first))
                          .arg(c.second);
        if (!causes.isEmpty())
            parts << tr("at: %1").arg(causes.join(QStringLiteral(", ")));
    } else if (f.id == id::VrrCeiling) {
        parts << tr("VRR on, FIFO, within 1 fps of %1 Hz: the frames switch between VRR and vsync, and motion can "
                    "look uneven while the frame times stay smooth")
                     .arg(hz(in.summary.display.refreshHz));
    } else if (f.id == id::UnsteadyCap) {
        parts << tr("cap %1 fps, P95 %2 × the median").arg(num(g.capFps), num(g.jitterMedian, 2));
    }
    return parts.join(QStringLiteral(" · "));
}

// The parts of a finding that come with options of their own: the GPU at
// its power or a thermal limit for a part of gpu-bound.
std::vector<std::pair<const char *, double>> parts(const Finding &f)
{
    std::vector<std::pair<const char *, double>> p;
    if (f.id != id::GpuBound)
        return p;
    for (const auto &[pid, sh] : {std::pair(id::GpuPower, f.figures.powerShare),
                                  std::pair(id::GpuThermal, f.figures.thermalShare)})
        if (sh >= optimize::kLowTime)
            p.push_back({pid, sh});
    return p;
}

QString partText(const char *pid, double share)
{
    return std::strcmp(pid, id::GpuPower) == 0 ? tr("held at its power limit for %1 of it").arg(percent(share))
                                               : tr("held at a thermal limit for %1 of it").arg(percent(share));
}

QString share(const Finding &f, const optimize::Summary &sum)
{
    if (f.kind == Kind::Headroom)
        return QString();
    QString s = f.kind == Kind::Problem && !std::isnan(sum.targetFps)
                    ? tr("%1 of the time below the target").arg(percent(f.timeShare))
                    : tr("%1 of the time").arg(percent(f.timeShare));
    if (!std::isnan(f.spikeShare) && f.id != id::Stutter)
        s += tr(", %1 of the spikes").arg(percent(f.spikeShare));
    return s;
}

QString affects(const catalog::Option &o)
{
    QStringList a;
    for (const char *r : {"GPU", "VRAM", "CPU"})
        if (o.affects.count(r))
            a << QLatin1String(r);
    return a.join(QLatin1Char(' '));
}

// One option line, or none (a frame cap that has no value).
QString option(const catalog::Option &o, const std::string &text, const Input &in, const std::string &finding)
{
    QString line = esc(text);
    if (o.frameCap) {
        const optimize::Summary &s = in.summary;
        const double below = finding == id::UnsteadyCap ? s.capFps : NAN;
        const catalog::Cap cap = finding == id::VrrCeiling
                                     ? catalog::ceilingCap(s.display.refreshHz)
                                     : catalog::frameCap(s.lowFps, s.display.refreshHz, s.display.vrr, below);
        if (std::isnan(cap.fps))
            return QString();
        const double rounded = std::round(cap.fps);
        const QString fps = std::abs(cap.fps - rounded) < 0.05 ? num(rounded) : num(cap.fps, 2);
        line.replace(QLatin1String("{fps}"), fps);
        if (cap.belowFloor)
            line += tr(" (few for fast games)");
        if (std::isnan(s.display.refreshHz))
            line += tr(" (refresh rate unknown: a divisor of 60; with VRR any value)");
    }
    if (o.note)
        return QStringLiteral("<li>%1</li>").arg(line);
    QString scales = QStringLiteral("&nbsp;&nbsp;<span style=\"color:%1\">%2&nbsp;&nbsp;%3 %4&nbsp;&nbsp;%5 %6</span>")
                         .arg(in.muted, affects(o), tr("gain"), dots(o.gain), tr("visual"), dots(o.visual));
    if (!o.verified)
        return QStringLiteral("<li><i>%1</i> <span style=\"color:%2\">%3</span>%4</li>")
            .arg(line, in.muted, tr("(untried)"), scales);
    return QStringLiteral("<li>%1%2</li>").arg(line, scales);
}

// The options of a finding, its parts' with them, each once, hints last.
std::vector<const catalog::Option *> optionsOf(const Finding &f, const Input &in)
{
    std::vector<const catalog::Option *> options = catalog::forFinding(*in.catalog, f.id, in.context);
    for (const auto &p : parts(f))
        for (const catalog::Option *o : catalog::forFinding(*in.catalog, p.first, in.context))
            if (std::find(options.begin(), options.end(), o) == options.end())
                options.push_back(o);
    std::stable_partition(options.begin(), options.end(), [](const catalog::Option *o) { return !o->note; });
    return options;
}

// The option lines of the findings shown, in the order shown: an option
// that applies to several of them goes to the first (the highest
// impact) and names the others ("also helps: VRAM full"); the others
// show their next options instead. At most max settings each, unless
// expanded; hints do not count, and come only where hints is set.
struct Lines
{
    struct Line
    {
        QString text;
        QStringList also;
    };
    std::vector<Line> lines;
    int more = 0;           // settings left out by the limit
};

std::map<std::string, Lines> assign(const std::vector<std::pair<const Finding *, std::pair<int, bool>>> &order,
                                    const Input &in)
{
    std::map<std::string, Lines> out;
    if (!in.catalog)
        return out;
    std::map<const catalog::Option *, std::pair<std::string, size_t>> owner;
    for (const auto &[f, limits] : order) {
        const auto [max, hints] = limits;
        Lines &mine = out[f->id];
        if (!mine.lines.empty() || mine.more)
            continue;
        int settings = 0;
        const bool all = in.expanded.count(f->id) > 0;
        for (const catalog::Option *o : optionsOf(*f, in)) {
            if (o->note && !hints)
                continue;
            const auto taken = owner.find(o);
            if (taken != owner.end()) {
                if (!o->note)
                    out[taken->second.first].lines[taken->second.second].also << title(f->id);
                continue;
            }
            if (!o->note && !all && settings >= max) {
                ++mine.more;
                continue;
            }
            const QString l = option(*o, o->text, in, f->id);
            if (l.isEmpty())
                continue;
            if (!o->note)
                ++settings;
            owner[o] = {f->id, mine.lines.size()};
            mine.lines.push_back({l, {}});
        }
    }
    return out;
}

QString finding(const Finding &f, const Input &in, const Lines *options, bool dimmed, int64_t offNs, bool holders)
{
    QString head = QStringLiteral("<b>%1</b>").arg(title(f.id));
    if (f.id == id::CpuThread && !f.figures.thread.empty() && f.figures.threadShare >= optimize::kThreadConcentrated)
        head = QStringLiteral("<b>%1 “%2”</b>").arg(title(f.id), esc(f.figures.thread));
    const QString sh = share(f, in.summary);
    if (!sh.isEmpty())
        head += QStringLiteral(" &nbsp;%1").arg(sh);
    if (dimmed)
        head += tr(" &nbsp;(gone %1 s ago)").arg((in.now_ns - offNs) / 1'000'000'000LL);
    QString out = QStringLiteral("<p style=\"margin-bottom:2px\">%1 <span style=\"color:%2\">[%3]</span><br>")
                      .arg(head, in.muted, esc(f.id));
    const QString fig = figures(f, in);
    if (!fig.isEmpty())
        out += QStringLiteral("<span style=\"color:%1\">%2</span>").arg(in.muted, fig);
    for (const auto &[pid, sh] : parts(f))
        out += QStringLiteral("<br><span style=\"color:%1\">%2</span>").arg(in.muted, partText(pid, sh));
    out += QStringLiteral("</p>");

    QStringList lines;
    if (options) {
        for (const Lines::Line &l : options->lines) {
            QString text = l.text;
            if (!l.also.isEmpty())
                text.insert(text.lastIndexOf(QLatin1String("</li>")),
                            QStringLiteral(" <span style=\"color:%1\">· %2</span>")
                                .arg(in.muted, tr("also helps: %1").arg(l.also.join(QStringLiteral(", ")))));
            lines << text;
        }
        if (options->more)
            lines << QStringLiteral("<li><a href=\"more:%1\">%2</a></li>")
                         .arg(esc(f.id), QCoreApplication::translate("Optimize", "%n more", nullptr, options->more));
    }
    if (f.id == id::VramFull || f.id == id::VramTight) {
        if (!in.vramHolders.empty()) {
            QStringList names;
            for (const auto &h : in.vramHolders)
                names << tr("%1 %2 GiB").arg(esc(h.first), gib(h.second));
            lines << tr("<li>Other programs holding VRAM: %1</li>").arg(names.join(QStringLiteral(", ")));
        } else if (!in.holdersKnown && holders) {
            lines << tr("<li><span style=\"color:%1\">Which programs hold VRAM is not known: the driver does not "
                        "report it per process.</span></li>")
                         .arg(in.muted);
        }
    }
    if (!lines.isEmpty())
        out += QStringLiteral("<ul style=\"margin-top:0px\">%1</ul>").arg(lines.join(QString()));
    if (dimmed)
        out = QStringLiteral("<div style=\"color:%1\">%2</div>").arg(in.muted, out);
    return out;
}

QString heading(const QString &text)
{
    return QStringLiteral("<h4 style=\"margin-top:14px; margin-bottom:4px\">%1</h4>").arg(text.toHtmlEscaped());
}

} // namespace

QString statusText(optimize::Status status)
{
    switch (status) {
    case optimize::Status::NotSmooth:
        return tr("Not smooth");
    case optimize::Status::Tight:
        return tr("Tight");
    case optimize::Status::Smooth:
        return tr("Smooth");
    case optimize::Status::NoFrames:
        break;
    }
    return tr("No frames");
}

QString title(const std::string &fid)
{
    static const std::pair<const char *, const char *> titles[] = {
        {id::VramFull, "VRAM full"},
        {id::VramTight, "VRAM nearly full"},
        {id::GpuBound, "GPU-bound"},
        {id::CpuThread, "CPU · one thread"},
        {id::CpuAll, "CPU · all cores"},
        {id::CpuOther, "CPU · other load"},
        {id::CpuThrottled, "CPU throttled"},
        {id::RamStalls, "Memory short: stalls on swap"},
        {id::IoStalls, "Disk stalls"},
        {id::Stutter, "Stutter"},
        {id::HeadroomGpu, "GPU has room"},
        {id::HeadroomVram, "VRAM has room"},
        {id::UnsteadyCap, "Frame cap does not hold"},
        {id::VrrCeiling, "VRR at its ceiling"},
    };
    for (const auto &t : titles)
        if (fid == t.first)
            return tr(t.second);
    return QString::fromStdString(fid);
}

QString dots(int level)
{
    QString s;
    for (int i = 1; i <= 3; ++i)
        s += i <= level ? QChar(0x25CF) : QChar(0x25CB);
    return s;
}

QString html(const Input &in)
{
    const optimize::Summary &s = in.summary;
    QString out;

    // The status line and what it rests on.
    QString target;
    if (!std::isnan(s.targetFps)) {
        QString why;
        if (s.targetIsCap)
            why = tr(" (the frame cap)");
        else if (in.presentMode >= 0 && FrameClient::vsyncMode(uint32_t(in.presentMode)))
            why = tr(" (vsync at %1 Hz)").arg(hz(s.display.refreshHz));
        else
            why = tr(" (the refresh rate)");
        target = tr(", target %1 fps%2").arg(num(s.targetFps), why);
    }
    QString status = statusText(s.status);
    if (s.status == optimize::Status::Smooth && s.overall.gpuShareMedian >= optimize::kNoRoomGpu)
        status += tr(" · GPU at its limit");
    out += QStringLiteral("<p><b>%1</b> &nbsp;%2</p>")
               .arg(status,
                    s.status == optimize::Status::NoFrames
                        ? QString()
                        : tr("%1 with frames · median %2 fps, 95 % of the time at least %3 fps%4")
                              .arg(duration(s.ns), num(s.medianFps), num(s.lowFps), target));
    out += QStringLiteral("<p style=\"color:%1\">%2</p>")
               .arg(in.muted, (in.outputKnown ? tr("Output: %1") : tr("Output unknown: %1")).arg(esc(in.output)));
    if (s.status == optimize::Status::NoFrames)
        return out;
    out += QStringLiteral("<p style=\"color:%1\">%2</p>")
               .arg(in.muted, tr("Gains and visual costs are typical, from experience over many games, not measured "
                                 "for this one. Tip: start with a preset that runs smoothly, then raise single "
                                 "settings where there is room."));

    // What to show: the summary's findings, or the live entries.
    struct Shown
    {
        Finding finding;
        bool dimmed = false;
        int64_t offNs = 0;
    };
    std::vector<Shown> shown;
    if (in.live) {
        for (const auto &e : in.entries)
            shown.push_back({e.finding, e.dimmed, e.offNs});
    } else {
        for (const Finding &f : s.findings)
            shown.push_back({f, false, 0});
    }

    // Which problems show, in the order shown: by impact (live at most
    // kLiveProblems not dimmed), then live the ones without impact; then
    // the notes. Their options are assigned in that order.
    std::vector<std::vector<const Shown *>> groups(3);
    std::vector<const Shown *> recent, noteShown;
    int problemCount = 0;
    const Impact impacts[] = {Impact::High, Impact::Medium, Impact::Low};
    for (size_t g = 0; g < 3; ++g) {
        for (const Shown &sh : shown) {
            if (sh.finding.kind != Kind::Problem || sh.finding.impact != impacts[g])
                continue;
            if (in.live && !sh.dimmed && problemCount >= kLiveProblems)
                continue;
            if (!sh.dimmed)
                ++problemCount;
            groups[g].push_back(&sh);
        }
    }
    for (const Shown &sh : shown) {
        if (in.live && sh.finding.kind == Kind::Problem && sh.finding.impact == Impact::None)
            recent.push_back(&sh);
        if (sh.finding.kind == Kind::Note && (sh.finding.impact != Impact::None || sh.dimmed || in.live))
            noteShown.push_back(&sh);
    }
    const int maxOptions = in.live ? kLiveOptions : kMaxOptions;
    std::vector<std::pair<const Finding *, std::pair<int, bool>>> order;
    for (const auto &g : groups)
        for (const Shown *sh : g)
            order.push_back({&sh->finding, {maxOptions, !in.live}});
    for (const Shown *sh : recent)
        order.push_back({&sh->finding, {maxOptions, !in.live}});
    for (const Shown *sh : noteShown)
        order.push_back({&sh->finding, {in.live ? 1 : kMaxOptions, !in.live}});
    const std::map<std::string, Lines> assigned = assign(order, in);
    auto render = [&](const Shown *sh) {
        const auto it = assigned.find(sh->finding.id);
        return finding(sh->finding, in, it == assigned.end() ? nullptr : &it->second, sh->dimmed, sh->offNs,
                       !in.live);
    };

    // Problems by impact.
    QString problems;
    if (s.status == optimize::Status::NotSmooth && in.catalog) {
        if (const catalog::Option *p = in.catalog->find("preset-lower"))
            problems += QStringLiteral("<p>%1</p>").arg(tr("First: %1, then the targeted options below.")
                                                            .arg(esc(p->text).toLower()));
    }
    for (size_t g = 0; g < 3; ++g) {
        if (groups[g].empty())
            continue;
        problems += heading(g == 0 ? tr("High") : g == 1 ? tr("Medium") : tr("Low"));
        for (const Shown *sh : groups[g])
            problems += render(sh);
    }
    // Live: a problem whose impact the window has not given yet (none
    // there any more) is dimmed and listed last.
    if (!recent.empty()) {
        problems += heading(tr("Recent"));
        for (const Shown *sh : recent)
            problems += render(sh);
    }

    // Headroom: what may go higher.
    QString room;
    std::set<std::string> rooms;
    for (const Shown &sh : shown) {
        if (sh.finding.kind != Kind::Headroom)
            continue;
        room += finding(sh.finding, in, nullptr, sh.dimmed, sh.offNs, false);
        if (!sh.dimmed)
            rooms.insert(sh.finding.id == id::HeadroomVram ? "VRAM" : "GPU");
    }
    bool cpuProblem = false;
    for (const Finding &f : s.findings)
        cpuProblem = cpuProblem || f.id == id::CpuThread || f.id == id::CpuAll || f.id == id::CpuOther;
    // CPU settings only where no thread came near a core's limit.
    if (!rooms.empty() && !cpuProblem && s.busiestP95 < bottleneck::kBusyThread)
        rooms.insert("CPU");
    if (!rooms.empty() && in.catalog) {
        QStringList lines;
        for (const catalog::Option *o : catalog::toRaise(*in.catalog, rooms, in.context)) {
            const QString l = option(*o, o->raise, in, std::string());
            if (!l.isEmpty())
                lines << l;
            if (in.live && lines.size() >= kLiveOptions * 2)
                break;
        }
        if (s.find(id::CpuThread) && rooms.count("GPU"))
            room += QStringLiteral("<p>%1</p>").arg(tr("Settings that load the GPU cost no frames here: one CPU "
                                                       "thread limits."));
        if (!std::isnan(s.capFps) && rooms.count("GPU"))
            room += QStringLiteral("<p style=\"color:%1\">%2</p>")
                        .arg(in.muted, tr("Under a frame cap the GPU clocks down, so its room is smaller than it "
                                          "looks."));
        if (!lines.isEmpty())
            room += tr("<p style=\"margin-bottom:2px\">May go higher:</p>")
                    + QStringLiteral("<ul style=\"margin-top:0px\">%1</ul>").arg(lines.join(QString()));
    }
    // Nothing may go higher where the GPU or VRAM is near its end, said
    // so, rather than leaving it to the missing section.
    const optimize::Figures &all = s.overall;
    if (rooms.empty()
        && (all.gpuShareMedian >= optimize::kNoRoomGpu || all.vramPeak >= optimize::kNoRoomVram)) {
        QStringList parts;
        if (!std::isnan(all.gpuShareMedian)) {
            QString gpu = tr("GPU busy for %1 of the frame time").arg(percent(all.gpuShareMedian));
            if (!std::isnan(all.gpuUtilizationMedian))
                gpu += tr(" (%1 by its driver)").arg(percent(all.gpuUtilizationMedian));
            parts << gpu;
        }
        if (all.powerShare >= optimize::kLowTime)
            parts << tr("at its power limit %1 of the time").arg(percent(all.powerShare));
        if (all.thermalShare >= optimize::kLowTime)
            parts << tr("at a thermal limit %1 of the time").arg(percent(all.thermalShare));
        if (all.vramPeakBytes && all.vramTotal)
            parts << tr("VRAM up to %1 of %2 GiB").arg(gib(all.vramPeakBytes), gib(all.vramTotal));
        else if (!std::isnan(all.vramPeak))
            parts << tr("VRAM up to %1").arg(percent(all.vramPeak));
        room += QStringLiteral("<p>%1</p>").arg(tr("No headroom: %1.").arg(parts.join(QStringLiteral(", "))));
    }
    if (!room.isEmpty())
        room = heading(tr("Headroom")) + room;

    // Notes: nothing a game setting changes.
    QString notes;
    for (const Shown *sh : noteShown)
        notes += render(sh);
    if (const clocksource::Problem p = clocksource::problemOf(in.clock, in.x86); p != clocksource::Problem::None) {
        QString text = tr("Timers of Wine and Proton (QueryPerformanceCounter through clock_gettime) get coarse and "
                          "slow without the TSC, which can make motion uneven while the frame times look smooth.");
        text += QLatin1Char(' ')
                + (p == clocksource::Problem::TscUnstable
                       ? tr("The TSC is not available: the kernel marked it unstable (as root, dmesg shows "
                            "“tsc unstable”); that is a matter of the firmware or the kernel.")
                       : tr("The TSC is available: the kernel parameter clocksource=tsc selects it."));
        notes += QStringLiteral("<p style=\"margin-bottom:2px\"><b>%1</b> <span style=\"color:%2\">[clock-source]"
                                "</span><br><span style=\"color:%2\">%3</span></p>")
                     .arg(tr("Clock source %1, not tsc").arg(esc(in.clock.current)), in.muted, text);
    }
    if (in.catalog) {
        QStringList lines;
        for (const catalog::Option *o : catalog::notes(*in.catalog, in.context))
            lines << option(*o, o->text, in, std::string());
        if (!lines.isEmpty())
            notes += QStringLiteral("<ul>%1</ul>").arg(lines.join(QString()));
    }
    if (!notes.isEmpty())
        notes = heading(tr("Notes")) + notes;

    // Smooth: room first, problems (low ones) after it.
    if (s.status == optimize::Status::Smooth)
        out += room + problems;
    else
        out += problems + room;
    out += notes;
    if (problems.isEmpty() && room.isEmpty() && notes.isEmpty())
        out += QStringLiteral("<p>%1</p>").arg(in.live ? tr("Nothing stands out in the last minute.")
                                                       : tr("Nothing stands out."));
    if (!in.live && s.hidden)
        out += QStringLiteral("<p style=\"color:%1\">%2</p>")
                   .arg(in.muted, QCoreApplication::translate("Optimize", "%n more below 5 % of the time.", nullptr,
                                                              s.hidden));
    return out;
}

} // namespace optimizetext
