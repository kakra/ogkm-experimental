// SPDX-License-Identifier: MIT
#include <QTest>

#include "audiochannel.h"

namespace {

constexpr int64_t kInterval = 250'000'000LL;
constexpr int64_t kMs = 1'000'000LL;
// Monotonic times are never 0.
constexpr int64_t kT0 = 1000 * kMs;

// A cycle of driver 40 at 1024 frames of 48 kHz (21.33 ms): signalled at
// t, the follower 50 runs from t + 1 ms for busyMs, the driver finishes
// after it.
audio::Point cycle(int64_t t, double busyMs, uint32_t driverXruns, uint32_t followerXruns)
{
    audio::Point p;
    p.rateNum = 1;
    p.rateDenom = 48000;
    p.duration = 1024;
    p.delay = 480;
    p.xruns = driverXruns;
    p.hasDriver = true;
    p.driver.id = 40;
    p.driver.signal = t;
    p.driver.awake = t + 1 * kMs + int64_t(busyMs * kMs);
    p.driver.finish = p.driver.awake + kMs / 10;
    p.driver.hasXruns = true;
    p.driver.xruns = driverXruns;
    audio::Block f;
    f.id = 50;
    f.signal = t;
    f.awake = t + 1 * kMs;
    f.finish = f.awake + int64_t(busyMs * kMs);
    f.latencyNum = 256;
    f.latencyDenom = 48000;
    f.hasXruns = true;
    f.xruns = followerXruns;
    p.followers.push_back(f);
    return p;
}

} // namespace

class TestAudioChannel : public QObject
{
    Q_OBJECT

private slots:
    void graphTime()
    {
        const audio::Point p = cycle(1000 * kMs, 4, 0, 0);
        QCOMPARE(audio::quantumFrames(p), 1024u);
        QCOMPARE(audio::rateHz(p), 48000u);
        QVERIFY(qAbs(audio::quantumNs(p) - 21'333'333.3) < 1);
        // Signal to the driver's finish: 1 + 4 + 0.1 ms.
        QCOMPARE(audio::graphNs(p), 5 * kMs + kMs / 10);
        QCOMPARE(audio::waitNs(p.followers[0]), kMs);
        QCOMPARE(audio::busyNs(p.followers[0]), 4 * kMs);

        // A follower that has not woken up yet has neither.
        audio::Block b;
        b.signal = 10;
        QVERIFY(audio::waitNs(b) < 0);
        QVERIFY(audio::busyNs(b) < 0);

        // A follower finishing after the driver extends the graph, an
        // async one (times of the cycle before) does not.
        audio::Point late = p;
        late.followers[0].finish = p.driver.finish + kMs;
        QCOMPARE(audio::graphNs(late), 6 * kMs + kMs / 10);
        late.followers[0].async = true;
        QCOMPARE(audio::graphNs(late), 5 * kMs + kMs / 10);
    }

    void keepsThePeakOfASample()
    {
        AudioChannel channel;
        channel.setSource(true);
        AudioChannel::NodeInfo sink;
        sink.name = "alsa_output.usb";
        sink.description = "Headset";
        sink.mediaClass = "Audio/Sink";
        channel.setNode(40, sink);
        AudioChannel::NodeInfo stream;
        stream.name = "Firefox";
        stream.app = "Firefox";
        stream.mediaClass = "Stream/Output/Audio";
        stream.pid = 1234;
        channel.setNode(50, stream);

        // Three cycles between two samples; the busiest is kept.
        channel.post({cycle(kT0, 1, 0, 0), cycle(kT0 + 21 * kMs, 9, 0, 0)});
        channel.post({cycle(kT0 + 42 * kMs, 2, 0, 0)});
        channel.sample(kInterval, kInterval);
        QVERIFY(channel.connected());
        QVERIFY(channel.running());
        QCOMPARE(channel.quantum(), 1024u);
        QCOMPARE(channel.rate(), 48000u);

        const Bucket &b = channel.reserve()->tier(0).back();
        const double q = 1024 / 48.0;     // ms
        QVERIFY(qAbs(b.max - (1 + 9 + 0.1) / q * 100) < 1e-6);
        QVERIFY(qAbs(b.min - (1 + 1 + 0.1) / q * 100) < 1e-6);
        QVERIFY(qAbs(b.avg() - (3 * 1.1 + 12) / 3 / q * 100) < 1e-6);

        const auto &nodes = channel.nodes();
        QCOMPARE(nodes.size(), size_t(2));
        QVERIFY(nodes[0].isDriver);
        QCOMPARE(nodes[0].label(), std::string("Headset"));
        QCOMPARE(nodes[0].quantum, 1024u);
        QVERIFY(qAbs(nodes[0].delayMs - 10.0) < 1e-9);
        QVERIFY(!nodes[1].isDriver);
        QCOMPARE(nodes[1].driver, 40u);
        QCOMPARE(nodes[1].label(), std::string("Firefox"));
        QCOMPARE(nodes[1].info.pid, 1234);
        QCOMPARE(nodes[1].quantum, 256u);
        QVERIFY(qAbs(nodes[1].busyUs - 9000) < 1e-6);
        QVERIFY(qAbs(nodes[1].waitUs - 1000) < 1e-6);
        QVERIFY(qAbs(nodes[1].busyShare - 9 / q * 100) < 1e-6);

        // A stream with neither application nor node name, as the
        // volume meter of Plasma's applet.
        AudioChannel::Node meter;
        meter.id = 7;
        QCOMPARE(meter.label(), std::string("7"));
        meter.info.media = "PlasmaPA-VolumeMeter";
        QCOMPARE(meter.label(), std::string("PlasmaPA-VolumeMeter"));
        QCOMPARE(meter.nodeName(), std::string("PlasmaPA-VolumeMeter"));
        meter.info.binary = "plasmashell";
        QCOMPARE(meter.label(), std::string("plasmashell"));

        // Nothing cycled: a gap, the nodes stay a while.
        channel.sample(2 * kInterval, kInterval);
        QVERIFY(!channel.running());
        QVERIFY(channel.reserve()->tier(0).back().empty());
        QCOMPARE(channel.nodes().size(), size_t(2));
        channel.sample(kInterval + AudioChannel::kNodeHold + 1, kInterval);
        QVERIFY(channel.nodes().empty());
    }

    void countsNewXruns()
    {
        AudioChannel channel;
        channel.setSource(true);
        // The counters a node has when first seen are its past.
        channel.post({cycle(kT0, 1, 7, 3)});
        channel.sample(kInterval, kInterval);
        QCOMPARE(channel.driverXruns()->tier(0).back().last, 0.0);
        QCOMPARE(channel.followerXruns()->tier(0).back().last, 0.0);

        channel.post({cycle(kT0 + 21 * kMs, 1, 8, 3), cycle(kT0 + 42 * kMs, 1, 9, 5)});
        channel.sample(2 * kInterval, kInterval);
        QCOMPARE(channel.driverXruns()->tier(0).back().last, 2.0);
        QCOMPARE(channel.followerXruns()->tier(0).back().last, 2.0);
        QCOMPARE(channel.nodes()[0].newXruns, 2u);
        QCOMPARE(channel.nodes()[0].xrun_ns, 2 * kInterval);
        QCOMPARE(channel.nodes()[1].xruns, uint64_t(2));

        // A node removed and its id given to a new one: its count starts
        // anew, without news.
        channel.removeNode(50);
        channel.post({cycle(kT0 + 63 * kMs, 1, 9, 0)});
        channel.post({cycle(kT0 + 84 * kMs, 1, 9, 1)});
        channel.sample(3 * kInterval, kInterval);
        QCOMPARE(channel.followerXruns()->tier(0).back().last, 1.0);
        QCOMPARE(channel.driverXruns()->tier(0).back().last, 0.0);
        QCOMPARE(channel.xruns()->tier(0).back().last, 1.0);

        // A source per node with xruns, from its first on, every sample.
        const auto &sources = channel.xrunSources();
        QCOMPARE(sources.size(), size_t(2));
        QCOMPARE(sources[0]->id, 40u);
        QVERIFY(sources[0]->isDriver);
        QCOMPARE(sources[0]->store.tier(0).size(), size_t(2));
        QCOMPARE(sources[0]->store.tier(0).front().last, 2.0);
        QCOMPARE(sources[0]->store.tier(0).back().last, 0.0);
        QCOMPARE(sources[1]->id, 50u);
        QVERIFY(!sources[1]->isDriver);
        QCOMPARE(sources[1]->store.tier(0).back().last, 1.0);

        // The id back with another name: a new source.
        AudioChannel::NodeInfo other;
        other.app = "mpv";
        channel.setNode(50, other);
        channel.post({cycle(kT0 + 105 * kMs, 1, 9, 2)});
        channel.sample(4 * kInterval, kInterval);
        QCOMPARE(sources.size(), size_t(3));
        QCOMPARE(sources[2]->label, std::string("mpv"));
        QCOMPARE(sources[1]->store.tier(0).back().last, 0.0);
        QCOMPARE(sources[2]->store.tier(0).back().last, 1.0);
    }

    void gapWithoutSource()
    {
        AudioChannel channel;
        channel.setSource(false, "PipeWire is not running");
        channel.sample(kInterval, kInterval);
        QVERIFY(!channel.connected());
        QCOMPARE(channel.error(), std::string("PipeWire is not running"));
        QVERIFY(channel.driverXruns()->tier(0).back().empty());
        QVERIFY(channel.reserve()->tier(0).back().empty());
    }
};

QTEST_GUILESS_MAIN(TestAudioChannel)
#include "test_audiochannel.moc"
