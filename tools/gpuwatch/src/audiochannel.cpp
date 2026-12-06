// SPDX-License-Identifier: MIT
#include "audiochannel.h"

#include <algorithm>

std::string AudioChannel::Node::label() const
{
    if (!info.app.empty())
        return info.app;
    if (!info.description.empty())
        return info.description;
    if (!info.binary.empty())
        return info.binary;
    if (!info.name.empty())
        return info.name;
    if (!info.media.empty())
        return info.media;
    return std::to_string(id);
}

std::string AudioChannel::Node::nodeName() const
{
    return info.name.empty() ? info.media : info.name;
}

AudioChannel::AudioChannel() = default;

void AudioChannel::setSource(bool connected, const std::string &error)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sourceConnected = connected;
    m_sourceError = error;
}

void AudioChannel::setNode(uint32_t id, const NodeInfo &info)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_info[id] = info;
}

void AudioChannel::removeNode(uint32_t id)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_info.erase(id);
    // A new node may get the id again, with its own counter.
    m_lastXruns.erase(id);
}

void AudioChannel::postBlock(const audio::Block &b, uint32_t driver, bool isDriver, double quantumNs,
                             uint32_t xruns, bool hasXruns)
{
    Pending &pd = m_pending[b.id];
    pd.driver = driver;
    pd.isDriver = isDriver;
    pd.async = b.async;
    const int64_t busy = audio::busyNs(b);
    if (busy >= 0 && quantumNs > 0) {
        const double share = double(busy) / quantumNs;
        if (std::isnan(pd.busyShare) || share >= pd.busyShare) {
            pd.busyShare = share;
            pd.busyNs = busy;
            pd.waitNs = audio::waitNs(b);
        }
    }
    if (hasXruns) {
        // The first count of a node is its past, not news.
        auto it = m_lastXruns.find(b.id);
        if (it != m_lastXruns.end() && xruns > it->second)
            pd.xruns += xruns - it->second;
        m_lastXruns[b.id] = xruns;
    }
}

void AudioChannel::post(const std::vector<audio::Point> &points)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const audio::Point &p : points) {
        const double q = audio::quantumNs(p);
        const uint32_t driver = p.driver.id;
        // The driver's block counts the same xruns as the info, where it
        // has them.
        postBlock(p.driver, driver, true, q, p.driver.hasXruns ? p.driver.xruns : p.xruns, true);
        Pending &pd = m_pending[driver];
        pd.quantum = audio::quantumFrames(p);
        pd.rate = audio::rateHz(p);
        if (p.rateDenom)
            pd.delayMs = double(p.delay) * p.rateNum * 1e3 / p.rateDenom;
        const int64_t graph = audio::graphNs(p);
        if (graph >= 0 && q > 0) {
            const double share = double(graph) / q;
            pd.reserveMin = std::isnan(pd.reserveMin) ? share : std::min(pd.reserveMin, share);
            pd.reserveMax = std::isnan(pd.reserveMax) ? share : std::max(pd.reserveMax, share);
            pd.reserveSum += share;
            ++pd.reserveCycles;
        }
        for (const audio::Block &f : p.followers) {
            postBlock(f, driver, false, q, f.xruns, f.hasXruns);
            Pending &fd = m_pending[f.id];
            fd.quantum = f.latencyNum;
            fd.rate = f.latencyDenom;
        }
    }
}

void AudioChannel::sample(int64_t now, int64_t interval)
{
    std::map<uint32_t, Pending> pending;
    std::map<uint32_t, NodeInfo> info;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        pending.swap(m_pending);
        info = m_info;
        m_connected = m_sourceConnected;
        m_error = m_sourceError;
    }

    for (auto &[id, n] : m_known)
        n.newXruns = 0;
    const Pending *busiest = nullptr;
    uint32_t driverXruns = 0, followerXruns = 0;
    m_running = false;
    for (const auto &[id, pd] : pending) {
        Node &n = m_known[id];
        n.id = id;
        n.driver = pd.driver;
        n.isDriver = pd.isDriver;
        n.async = pd.async;
        n.quantum = pd.quantum;
        n.rate = pd.rate;
        n.waitUs = pd.waitNs >= 0 ? pd.waitNs / 1e3 : NAN;
        n.busyUs = pd.busyNs >= 0 ? pd.busyNs / 1e3 : NAN;
        n.busyShare = pd.busyShare * 100;
        n.reserve = pd.isDriver ? pd.reserveMax * 100 : NAN;
        n.delayMs = pd.delayMs;
        n.newXruns = pd.xruns;
        n.xruns += pd.xruns;
        n.seen_ns = now;
        if (pd.xruns)
            n.xrun_ns = now;
        if (pd.isDriver) {
            m_running = true;
            driverXruns += pd.xruns;
            if (pd.reserveCycles && (!busiest || pd.reserveMax > busiest->reserveMax))
                busiest = &pd;
        } else {
            followerXruns += pd.xruns;
        }
    }
    for (auto it = m_known.begin(); it != m_known.end();) {
        if (now - it->second.seen_ns > kNodeHold) {
            it = m_known.erase(it);
            continue;
        }
        auto i = info.find(it->first);
        if (i != info.end())
            it->second.info = i->second;
        ++it;
    }

    if (busiest) {
        m_reserve.addRange(now, busiest->reserveMin * 100, busiest->reserveMax * 100,
                           busiest->reserveSum / busiest->reserveCycles * 100, interval);
        m_quantum = busiest->quantum;
        m_rate = busiest->rate;
    } else {
        m_reserve.add(now, NAN, interval);
    }
    m_driverXruns.add(now, m_connected ? double(driverXruns) : NAN, interval);
    m_followerXruns.add(now, m_connected ? double(followerXruns) : NAN, interval);

    // Each driver, then what it drives; a follower whose driver is gone
    // from view at the end.
    m_nodes.clear();
    for (const auto &[id, n] : m_known) {
        if (!n.isDriver)
            continue;
        m_nodes.push_back(n);
        for (const auto &[fid, f] : m_known) {
            if (!f.isDriver && f.driver == id)
                m_nodes.push_back(f);
        }
    }
    for (const auto &[id, n] : m_known) {
        if (!n.isDriver && std::none_of(m_nodes.begin(), m_nodes.end(), [&](const Node &d) {
                return d.isDriver && d.id == n.driver;
            }))
            m_nodes.push_back(n);
    }
}
