// SPDX-License-Identifier: MIT
#include "displayoutputs.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <unistd.h>

#ifdef GPUWATCH_LIBDRM
#include <xf86drm.h>
#include <xf86drmMode.h>
#endif

namespace display {

namespace {

// DRM_MODE_FLAG_* of the modes, as in drm_mode.h.
constexpr uint32_t kInterlace = 1u << 4;
constexpr uint32_t kDoubleScan = 1u << 5;

int property(const std::map<std::string, uint64_t> &props, const char *name)
{
    const auto it = props.find(name);
    return it == props.end() ? -1 : (it->second ? 1 : 0);
}

std::string size(const Output &o)
{
    return std::to_string(o.width) + "×" + std::to_string(o.height);
}

} // namespace

double refreshHz(const Mode &m)
{
    if (!m.clockKHz || !m.htotal || !m.vtotal)
        return NAN;
    double hz = m.clockKHz * 1000.0 / (double(m.htotal) * m.vtotal);
    if (m.flags & kInterlace)
        hz *= 2;
    if (m.flags & kDoubleScan)
        hz /= 2;
    if (m.vscan > 1)
        hz /= m.vscan;
    return hz;
}

Snapshot outputs(const std::vector<Card> &cards)
{
    Snapshot s;
    s.read = true;
    for (const Card &card : cards) {
        if (!card.error.empty()) {
            s.problems.push_back(card.name + ": " + card.error);
            continue;
        }
        for (const Connector &c : card.connectors) {
            if (!c.connected || !c.crtc)
                continue;
            const auto crtc = std::find_if(card.crtcs.begin(), card.crtcs.end(),
                                           [&](const Crtc &k) { return k.id == c.crtc; });
            if (crtc == card.crtcs.end() || !crtc->active)
                continue;
            Output o;
            o.card = card.name;
            o.name = c.name;
            o.width = crtc->mode.hdisplay;
            o.height = crtc->mode.vdisplay;
            o.refreshHz = refreshHz(crtc->mode);
            o.vrrCapable = property(c.props, "vrr_capable");
            o.vrrEnabled = property(crtc->props, "VRR_ENABLED");
            s.outputs.push_back(std::move(o));
        }
    }
    return s;
}

Match match(const Snapshot &snapshot, uint32_t width, uint32_t height, int64_t pid)
{
    Match m;
    const auto &outs = snapshot.outputs;
    if (outs.empty()) {
        m.reason = snapshot.read ? "no active output found" : "outputs not read yet";
        for (const std::string &p : snapshot.problems)
            m.reason += "; " + p;
        return m;
    }
    std::vector<int> vrr, sized;
    for (size_t i = 0; i < outs.size(); ++i) {
        if (outs[i].vrrEnabled == 1)
            vrr.push_back(int(i));
        if (width && outs[i].width == width && outs[i].height == height)
            sized.push_back(int(i));
    }
    if (vrr.size() == 1) {
        m.index = vrr.front();
        m.by = Match::By::Vrr;
        m.reason = outs[size_t(m.index)].name + " has VRR on, as for a fullscreen game";
        return m;
    }
    if (sized.size() == 1) {
        m.index = sized.front();
        m.by = Match::By::Size;
        m.reason = outs[size_t(m.index)].name + " runs at the swapchain's size, " + size(outs[size_t(m.index)]);
        return m;
    }
    // Several candidates that run alike: the target does not depend on
    // which one it is.
    std::vector<int> candidates = sized;
    if (sized.empty() && vrr.empty())
        for (size_t i = 0; i < outs.size(); ++i)
            candidates.push_back(int(i));
    if (candidates.size() > 1) {
        const Output &first = outs[size_t(candidates.front())];
        bool same = !std::isnan(first.refreshHz);
        for (int i : candidates) {
            const Output &o = outs[size_t(i)];
            same = same && std::abs(o.refreshHz / first.refreshHz - 1) <= kAlikeRefresh
                   && o.vrrCapable == first.vrrCapable && o.vrrEnabled == first.vrrEnabled;
        }
        if (same) {
            m.index = candidates.front();
            m.by = Match::By::Alike;
            m.alike = candidates;
            std::string names;
            for (size_t k = 0; k < candidates.size(); ++k)
                names += (k == 0 ? "" : k + 1 == candidates.size() ? " and " : ", ") + outs[size_t(candidates[k])].name;
            m.reason = names + (sized.empty() ? " run" : " run at the swapchain's size")
                       + " alike: the target is the same on each";
            return m;
        }
    }
    if (pid > 0) {
        const auto w = snapshot.windows.find(pid);
        if (w != snapshot.windows.end()) {
            for (size_t i = 0; i < outs.size(); ++i) {
                if (outs[i].name != w->second)
                    continue;
                m.index = int(i);
                m.by = Match::By::Window;
                m.reason = "the compositor shows its window on " + outs[i].name;
                return m;
            }
        }
    }
    if (outs.size() == 1) {
        m.index = 0;
        m.by = Match::By::Only;
        m.reason = outs.front().name + " is the only active output";
        return m;
    }
    if (vrr.size() > 1)
        m.reason = "several outputs have VRR on";
    else if (sized.size() > 1)
        m.reason = "several outputs run at the swapchain's size";
    else if (!width)
        m.reason = "the swapchain's size is not known";
    else
        m.reason = "no output runs at the swapchain's size and none has VRR on";
    return m;
}

std::string describe(const Output &o)
{
    std::string s = o.name + ", " + size(o);
    if (!std::isnan(o.refreshHz)) {
        // Not printf, whose decimal separator follows the locale.
        const long centi = std::lround(o.refreshHz * 100);
        const long frac = centi % 100;
        s += " at " + std::to_string(centi / 100) + (frac < 10 ? ".0" : ".") + std::to_string(frac) + " Hz";
    }
    if (o.vrrCapable == 0)
        s += ", no VRR";
    else if (o.vrrEnabled == 1)
        s += ", VRR on";
    else if (o.vrrEnabled == 0)
        s += o.vrrCapable == 1 ? ", VRR off" : ", VRR off (capability unknown)";
    else
        s += ", VRR unknown";
    return s;
}

bool undecided(const Snapshot &snapshot, const Match &m)
{
    return m.index < 0 && snapshot.outputs.size() > 1;
}

std::map<int64_t, std::string> parseWindows(const std::string &report)
{
    struct Best
    {
        bool fullscreen = false;
        double area = -1;
        std::string output;
    };
    std::map<int64_t, Best> best;
    std::istringstream lines(report);
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        int64_t pid = 0;
        int full = 0;
        double area = 0;
        std::string output;
        if (!(in >> pid >> full >> area >> output) || pid <= 0)
            continue;
        Best &b = best[pid];
        if (b.area >= 0 && (b.fullscreen > bool(full) || (b.fullscreen == bool(full) && b.area >= area)))
            continue;
        b = {bool(full), area, output};
    }
    std::map<int64_t, std::string> out;
    for (const auto &[pid, b] : best)
        out[pid] = b.output;
    return out;
}

std::string describe(const Snapshot &snapshot, const Match &m)
{
    if (m.index < 0 || size_t(m.index) >= snapshot.outputs.size())
        return std::string();
    const std::string one = describe(snapshot.outputs[size_t(m.index)]);
    if (m.by != Match::By::Alike)
        return one;
    std::string names;
    for (size_t k = 0; k < m.alike.size(); ++k)
        names += (k == 0 ? "" : " or ") + snapshot.outputs[size_t(m.alike[k])].name;
    return names + one.substr(snapshot.outputs[size_t(m.index)].name.size());
}

#ifdef GPUWATCH_LIBDRM

namespace {

std::map<std::string, uint64_t> properties(int fd, uint32_t id, uint32_t type)
{
    std::map<std::string, uint64_t> out;
    drmModeObjectProperties *props = drmModeObjectGetProperties(fd, id, type);
    if (!props)
        return out;
    for (uint32_t i = 0; i < props->count_props; ++i) {
        if (drmModePropertyRes *p = drmModeGetProperty(fd, props->props[i])) {
            out[p->name] = props->prop_values[i];
            drmModeFreeProperty(p);
        }
    }
    drmModeFreeObjectProperties(props);
    return out;
}

Card readCard(const std::string &dir, const std::string &name)
{
    Card card;
    card.name = name;
    const std::string path = dir + "/" + name;
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        card.error = std::strerror(errno);
        if (errno == EACCES)
            card.error += " (usually the group video)";
        return card;
    }
    // The first to open a card without a master becomes its master, e.g.
    // a GPU no compositor drives: give that back at once, so a compositor
    // that starts now can take it.
    if (drmIsMaster(fd))
        drmDropMaster(fd);
    drmModeRes *res = drmModeGetResources(fd);
    if (!res) {
        // A render-only GPU has no modesetting: no outputs, no problem.
        if (errno != EOPNOTSUPP && errno != EINVAL)
            card.error = std::strerror(errno);
        ::close(fd);
        return card;
    }
    for (int i = 0; i < res->count_crtcs; ++i) {
        drmModeCrtc *c = drmModeGetCrtc(fd, res->crtcs[i]);
        if (!c)
            continue;
        Crtc k;
        k.id = c->crtc_id;
        k.active = c->mode_valid;
        k.mode.clockKHz = c->mode.clock;
        k.mode.hdisplay = c->mode.hdisplay;
        k.mode.htotal = c->mode.htotal;
        k.mode.vdisplay = c->mode.vdisplay;
        k.mode.vtotal = c->mode.vtotal;
        k.mode.vscan = c->mode.vscan;
        k.mode.flags = c->mode.flags;
        drmModeFreeCrtc(c);
        k.props = properties(fd, k.id, DRM_MODE_OBJECT_CRTC);
        card.crtcs.push_back(std::move(k));
    }
    for (int i = 0; i < res->count_connectors; ++i) {
        // Current: without probing the monitor, which can take long.
        drmModeConnector *c = drmModeGetConnectorCurrent(fd, res->connectors[i]);
        if (!c)
            continue;
        Connector n;
        n.id = c->connector_id;
        const char *type = drmModeGetConnectorTypeName(c->connector_type);
        n.name = std::string(type ? type : "Unknown") + "-" + std::to_string(c->connector_type_id);
        n.connected = c->connection == DRM_MODE_CONNECTED;
        if (c->encoder_id) {
            if (drmModeEncoder *e = drmModeGetEncoder(fd, c->encoder_id)) {
                n.crtc = e->crtc_id;
                drmModeFreeEncoder(e);
            }
        }
        drmModeFreeConnector(c);
        n.props = properties(fd, n.id, DRM_MODE_OBJECT_CONNECTOR);
        card.connectors.push_back(std::move(n));
    }
    drmModeFreeResources(res);
    ::close(fd);
    return card;
}

class DrmReader : public Reader
{
public:
    explicit DrmReader(std::string dir) : m_dir(std::move(dir)) {}
    std::vector<Card> read() override
    {
        std::vector<std::string> names;
        if (DIR *d = opendir(m_dir.c_str())) {
            while (const dirent *e = readdir(d)) {
                if (std::strncmp(e->d_name, "card", 4) == 0 && e->d_name[4] >= '0' && e->d_name[4] <= '9')
                    names.emplace_back(e->d_name);
            }
            closedir(d);
        }
        std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) {
            return std::atoi(a.c_str() + 4) < std::atoi(b.c_str() + 4);
        });
        std::vector<Card> cards;
        for (const std::string &n : names)
            cards.push_back(readCard(m_dir, n));
        if (names.empty()) {
            Card none;
            none.name = m_dir;
            none.error = "no DRM device";
            cards.push_back(std::move(none));
        }
        return cards;
    }

private:
    std::string m_dir;
};

} // namespace

std::unique_ptr<Reader> drmReader(const std::string &dir)
{
    return std::make_unique<DrmReader>(dir);
}

#else

namespace {

class NoReader : public Reader
{
public:
    std::vector<Card> read() override
    {
        Card c;
        c.name = "gpuwatch";
        c.error = "built without libdrm";
        return {c};
    }
};

} // namespace

std::unique_ptr<Reader> drmReader(const std::string &)
{
    return std::make_unique<NoReader>();
}

#endif

Outputs::Outputs(std::unique_ptr<Reader> reader) : m_reader(std::move(reader)) {}

Outputs::~Outputs()
{
    if (!m_thread.joinable())
        return;
    {
        const std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void Outputs::readNow()
{
    Snapshot s = outputs(m_reader->read());
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_latest = std::move(s);
}

void Outputs::start(int64_t period_ns)
{
    if (m_thread.joinable())
        return;
    m_thread = std::thread([this, period_ns] { run(period_ns); });
    pthread_setname_np(m_thread.native_handle(), "drm-outputs");
}

void Outputs::run(int64_t period_ns)
{
    for (;;) {
        readNow();
        std::unique_lock<std::mutex> lock(m_mutex);
        if (m_wake.wait_for(lock, std::chrono::nanoseconds(period_ns), [this] { return m_stop; }))
            return;
    }
}

Snapshot Outputs::latest() const
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    Snapshot s = m_latest;
    s.windows = m_windows;
    return s;
}

void Outputs::setWindows(std::map<int64_t, std::string> windows)
{
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_windows = std::move(windows);
}

} // namespace display
