// SPDX-License-Identifier: MIT
#pragma once

#include "audioprofile.h"
#include "seriesstore.h"

#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// The audio graph of PipeWire as gpuwatch records it: how much of each
// cycle the graph needed, and the xruns of the drivers (the device's
// buffer ran empty or full) and of the nodes they drive (a node had not
// finished when the next cycle began). A source (PipeWireSource) posts
// the profiler's cycles and the nodes' names from its own thread; each
// sample() takes what came since the one before, so a short peak or a
// single xrun between two samples is kept.
class AudioChannel
{
public:
    // What the registry says of a node.
    struct NodeInfo
    {
        std::string name;           // node.name
        std::string description;    // node.description, or node.nick
        std::string app;            // application.name
        std::string binary;         // application.process.binary
        std::string media;          // media.name, what a stream plays
        std::string mediaClass;     // media.class, "Audio/Sink"
        int pid = 0;                // application.process.id, 0 if none
    };

    AudioChannel();
    AudioChannel(const AudioChannel &) = delete;
    AudioChannel &operator=(const AudioChannel &) = delete;

    // From the source's thread. connected: it reaches PipeWire's
    // profiler; error says why not.
    void setSource(bool connected, const std::string &error = std::string());
    void setNode(uint32_t id, const NodeInfo &info);
    void removeNode(uint32_t id);
    // The cycles of one profiler event.
    void post(const std::vector<audio::Point> &points);

    // Takes what was posted since the last sample, taken at now_ns;
    // interval_ns as for SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns);

    // As of the latest sample.
    bool connected() const { return m_connected; }
    const std::string &error() const { return m_error; }
    // A driver cycled since the sample before.
    bool running() const { return m_running; }

    // A node seen in a cycle not long ago (kNodeHold), with the figures of
    // the latest sample it cycled in.
    struct Node
    {
        uint32_t id = 0;
        uint32_t driver = 0;        // the driver's id; its own for a driver
        bool isDriver = false;
        bool async = false;
        NodeInfo info;
        // A driver's clock; a follower's wish (pw-top's QUANT and RATE).
        uint32_t quantum = 0;
        uint32_t rate = 0;
        double waitUs = NAN;        // of the busiest cycle
        double busyUs = NAN;
        double busyShare = NAN;     // busy over the driver's quantum, % (B/Q)
        double reserve = NAN;       // drivers: the graph's time over the quantum, %, the most
        double delayMs = NAN;       // drivers: from the clock to the device
        uint64_t xruns = 0;         // since gpuwatch started
        uint32_t newXruns = 0;      // in the latest sample
        int64_t seen_ns = 0;        // the latest sample it cycled in
        int64_t xrun_ns = 0;        // the latest sample with xruns of it, 0 for none
        // A name for people: the application, else the description, the
        // program, node.name or media.name, else the id.
        std::string label() const;
        // node.name, else media.name: some streams have only that.
        std::string nodeName() const;
    };
    static constexpr int64_t kNodeHold = 10'000'000'000LL;
    // Each driver followed by its followers, the drivers by id.
    const std::vector<Node> &nodes() const { return m_nodes; }

    // The busiest driver's graph time over its quantum, %: per sample a
    // band over its cycles. A gap while no driver cycles.
    SeriesStore *reserve() { return &m_reserve; }
    const SeriesStore *reserve() const { return &m_reserve; }
    // Xruns per sample: of the drivers and of their followers. A gap
    // while not connected.
    SeriesStore *driverXruns() { return &m_driverXruns; }
    const SeriesStore *driverXruns() const { return &m_driverXruns; }
    SeriesStore *followerXruns() { return &m_followerXruns; }
    const SeriesStore *followerXruns() const { return &m_followerXruns; }
    // All xruns per sample, of drivers and followers.
    const SeriesStore *xruns() const { return &m_xruns; }
    // Each node that had an xrun since the start, in the order of its
    // first, with its xruns per sample from then on; their addresses
    // stay. A node is a new source when its id comes back with another
    // name.
    struct XrunSource
    {
        uint32_t id = 0;
        std::string label;
        bool isDriver = false;
        SeriesStore store;
    };
    const std::vector<std::unique_ptr<XrunSource>> &xrunSources() const { return m_xrunSources; }
    // The quantum and rate of the busiest driver of the latest sample.
    uint32_t quantum() const { return m_quantum; }
    uint32_t rate() const { return m_rate; }

private:
    // What came since the last sample, per node. Under m_mutex.
    struct Pending
    {
        uint32_t driver = 0;
        bool isDriver = false;
        bool async = false;
        uint32_t quantum = 0, rate = 0;
        int64_t waitNs = -1, busyNs = -1;   // of the busiest cycle
        double busyShare = NAN;             // the most, 0..1
        double reserveMin = NAN, reserveMax = NAN, reserveSum = 0;
        int reserveCycles = 0;
        double delayMs = NAN;
        uint32_t xruns = 0;
    };
    void postBlock(const audio::Block &b, uint32_t driver, bool isDriver, double quantumNs,
                   uint32_t xruns, bool hasXruns);

    std::mutex m_mutex;
    bool m_sourceConnected = false;
    std::string m_sourceError;
    std::map<uint32_t, NodeInfo> m_info;
    std::map<uint32_t, Pending> m_pending;
    std::map<uint32_t, uint32_t> m_lastXruns;    // each node's counter

    // The UI thread's.
    bool m_connected = false;
    std::string m_error;
    bool m_running = false;
    std::map<uint32_t, Node> m_known;
    std::vector<Node> m_nodes;
    uint32_t m_quantum = 0, m_rate = 0;
    SeriesStore m_reserve, m_driverXruns, m_followerXruns, m_xruns;
    std::vector<std::unique_ptr<XrunSource>> m_xrunSources;
};
