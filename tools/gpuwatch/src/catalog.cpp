// SPDX-License-Identifier: MIT
#include "catalog.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace catalog {

namespace {

std::vector<std::string> strings(const QJsonValue &v)
{
    std::vector<std::string> out;
    for (const QJsonValue &x : v.toArray())
        out.push_back(x.toString().toStdString());
    return out;
}

bool contains(const std::set<std::string> &s, const std::string &x)
{
    return s.find(x) != s.end();
}

bool nameHas(const std::string &name, const std::vector<std::string> &any)
{
    const QString n = QString::fromStdString(name);
    for (const std::string &a : any)
        if (n.contains(QString::fromStdString(a), Qt::CaseInsensitive))
            return true;
    return false;
}

void sortByValue(std::vector<const Option *> &v)
{
    std::stable_sort(v.begin(), v.end(), [](const Option *a, const Option *b) {
        if (a->verified != b->verified)
            return a->verified;
        if (a->value() != b->value())
            return a->value() > b->value();
        if (a->gain != b->gain)
            return a->gain > b->gain;
        return a->id < b->id;
    });
}

} // namespace

const Option *Catalog::find(const std::string &id) const
{
    for (const Option &o : options)
        if (o.id == id)
            return &o;
    return nullptr;
}

bool parse(const QByteArray &json, Catalog &out, std::string &error)
{
    QJsonParseError e;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &e);
    if (doc.isNull()) {
        error = e.errorString().toStdString();
        return false;
    }
    const QJsonObject root = doc.object();
    const int format = root.value(QLatin1String("format")).toInt(0);
    if (format != kFormat) {
        error = "format " + std::to_string(format) + ", not " + std::to_string(kFormat);
        return false;
    }
    Catalog c;
    c.format = format;
    c.name = root.value(QLatin1String("name")).toString().toStdString();
    for (const QJsonValue &v : root.value(QLatin1String("options")).toArray()) {
        const QJsonObject o = v.toObject();
        Option opt;
        opt.id = o.value(QLatin1String("id")).toString().toStdString();
        if (opt.id.empty()) {
            error = "an option without id";
            return false;
        }
        opt.text = o.value(QLatin1String("text")).toString().toStdString();
        opt.raise = o.value(QLatin1String("raise")).toString().toStdString();
        for (const std::string &a : strings(o.value(QLatin1String("affects"))))
            opt.affects.insert(a);
        opt.gain = std::clamp(o.value(QLatin1String("gain")).toInt(1), 1, 3);
        opt.visual = std::clamp(o.value(QLatin1String("visual")).toInt(1), 1, 3);
        opt.verified = o.value(QLatin1String("verified")).toBool(false);
        opt.source = o.value(QLatin1String("source")).toString().toStdString();
        opt.findings = strings(o.value(QLatin1String("findings")));
        opt.note = o.value(QLatin1String("note")).toBool(false);
        opt.frameCap = o.value(QLatin1String("frameCap")).toBool(false);
        const QJsonObject w = o.value(QLatin1String("when")).toObject();
        opt.when.vendor = w.value(QLatin1String("vendor")).toString().toStdString();
        opt.when.gpuName = strings(w.value(QLatin1String("gpuName")));
        opt.when.notGpuName = strings(w.value(QLatin1String("notGpuName")));
        opt.when.minHeight = unsigned(w.value(QLatin1String("minHeight")).toInt(0));
        if (w.contains(QLatin1String("minLowFps")))
            opt.when.minLowFps = w.value(QLatin1String("minLowFps")).toDouble();
        if (w.contains(QLatin1String("minMedianFps")))
            opt.when.minMedianFps = w.value(QLatin1String("minMedianFps")).toDouble();
        opt.when.allFindings = strings(w.value(QLatin1String("allFindings")));
        opt.when.noFindings = strings(w.value(QLatin1String("noFindings")));
        opt.when.noCap = w.value(QLatin1String("noCap")).toBool(false);
        if (opt.text.empty() && opt.raise.empty()) {
            error = "option " + opt.id + " has neither text nor raise";
            return false;
        }
        c.options.push_back(std::move(opt));
    }
    out = std::move(c);
    return true;
}

const Catalog &builtIn()
{
    static const Catalog cat = [] {
        Catalog c;
        QFile f(QStringLiteral(":/optimize/catalog.json"));
        std::string error;
        if (f.open(QIODevice::ReadOnly))
            parse(f.readAll(), c, error);
        return c;
    }();
    return cat;
}

Catalog overlay(const Catalog &base, const Catalog &over)
{
    Catalog c = base;
    if (!over.name.empty())
        c.name = base.name.empty() ? over.name : base.name + " + " + over.name;
    for (const Option &o : over.options) {
        auto it = std::find_if(c.options.begin(), c.options.end(), [&](const Option &x) { return x.id == o.id; });
        if (it != c.options.end())
            *it = o;
        else
            c.options.push_back(o);
    }
    return c;
}

bool applies(const Option &o, const Context &c)
{
    const Option::When &w = o.when;
    if (!w.vendor.empty() && w.vendor != c.vendor)
        return false;
    if (!w.gpuName.empty() && !nameHas(c.gpuName, w.gpuName))
        return false;
    if (!w.notGpuName.empty() && nameHas(c.gpuName, w.notGpuName))
        return false;
    if (w.minHeight && c.height < w.minHeight)
        return false;
    if (!std::isnan(w.minLowFps) && !(c.lowFps >= w.minLowFps))
        return false;
    if (!std::isnan(w.minMedianFps) && !(c.medianFps >= w.minMedianFps))
        return false;
    for (const std::string &f : w.allFindings)
        if (!contains(c.findings, f))
            return false;
    for (const std::string &f : w.noFindings)
        if (contains(c.findings, f))
            return false;
    if (w.noCap && c.capActive)
        return false;
    return true;
}

std::vector<const Option *> forFinding(const Catalog &cat, const std::string &finding, const Context &c)
{
    std::vector<const Option *> out;
    for (const Option &o : cat.options) {
        if (o.text.empty() || !applies(o, c))
            continue;
        if (std::find(o.findings.begin(), o.findings.end(), finding) != o.findings.end())
            out.push_back(&o);
    }
    sortByValue(out);
    // What takes load from the finding's resource alone first, then what
    // takes it from that among others, then the rest; by value within.
    const std::string res = resourceOf(finding);
    auto rank = [&](const Option *o) {
        if (res.empty() || !o->affects.count(res))
            return 2;
        return o->affects.size() == 1 ? 0 : 1;
    };
    std::stable_sort(out.begin(), out.end(), [&](const Option *a, const Option *b) {
        if (a->verified != b->verified)
            return a->verified;
        return rank(a) < rank(b);
    });
    // Hints after the settings.
    std::stable_partition(out.begin(), out.end(), [](const Option *o) { return !o->note; });
    return out;
}

std::string resourceOf(const std::string &finding)
{
    if (finding == "vram-full" || finding == "vram-tight" || finding == "headroom-vram")
        return "VRAM";
    if (finding == "gpu-bound" || finding == "gpu-power" || finding == "gpu-thermal" || finding == "headroom-gpu")
        return "GPU";
    if (finding == "cpu-thread" || finding == "cpu-all" || finding == "cpu-throttled")
        return "CPU";
    return std::string();
}

std::vector<const Option *> toRaise(const Catalog &cat, const std::set<std::string> &room, const Context &c)
{
    std::vector<const Option *> out;
    for (const Option &o : cat.options) {
        if (o.note || o.raise.empty() || o.affects.empty() || !applies(o, c))
            continue;
        if (std::all_of(o.affects.begin(), o.affects.end(), [&](const std::string &a) { return contains(room, a); }))
            out.push_back(&o);
    }
    // Raised, what costs visual quality when lowered shows when raised;
    // what gains when lowered costs when raised.
    std::stable_sort(out.begin(), out.end(), [](const Option *a, const Option *b) {
        if (a->verified != b->verified)
            return a->verified;
        if (a->visual - a->gain != b->visual - b->gain)
            return a->visual - a->gain > b->visual - b->gain;
        if (a->visual != b->visual)
            return a->visual > b->visual;
        return a->id < b->id;
    });
    return out;
}

std::vector<const Option *> notes(const Catalog &cat, const Context &c)
{
    std::vector<const Option *> out;
    for (const Option &o : cat.options)
        if (o.note && o.findings.empty() && applies(o, c))
            out.push_back(&o);
    return out;
}

Cap frameCap(double lowFps, double refreshHz, int vrr, double below, double floor)
{
    Cap cap;
    const double refresh = refreshHz > 0 ? refreshHz : 60;
    const bool lower = !std::isnan(below);
    if (!lower && !(lowFps > 0))
        return cap;
    // Holds the refresh rate already: vsync is the cap.
    if (!lower && lowFps >= refresh * 0.97)
        return cap;
    if (vrr == 1 && refreshHz > 0) {
        const double top = std::min(lower ? below - 1 : lowFps, refresh - kVrrMargin);
        cap.fps = std::floor(top / 5) * 5;
    } else {
        cap.divisor = true;
        // 0.5 fps slack: 59.94 Hz halves to 29.97, which is 30 for this.
        for (int k = 2; refresh / k >= kCapMin - 0.5; ++k) {
            const double c = refresh / k;
            if (lower ? c < below - 0.5 : c <= lowFps + 0.5) {
                cap.fps = c;
                break;
            }
        }
    }
    if (!(cap.fps >= kCapMin - 0.5)) {
        cap.fps = NAN;
        return cap;
    }
    cap.belowFloor = cap.fps < floor - 0.5;
    return cap;
}

Cap ceilingCap(double refreshHz)
{
    Cap cap;
    if (!(refreshHz > 0))
        return cap;
    cap.fps = std::floor(refreshHz + 0.05) - kVrrMargin;
    if (!(cap.fps >= kCapMin - 0.5))
        cap.fps = NAN;
    return cap;
}

} // namespace catalog
