// SPDX-License-Identifier: MIT
#include <QTest>

#include <spa/param/profiler.h>
#include <spa/pod/builder.h>

#include <cstring>
#include <vector>

#include "pwprofiler.h"

namespace {

// A Profiler object as module-profiler (PipeWire 1.6) writes it: info,
// clock, the driver's block and the followers' blocks. legacy writes it
// as servers before the xrun counts and async flag did.
void addCycle(spa_pod_builder *b, int32_t driver, int64_t t, int32_t xruns, bool legacy = false)
{
    spa_pod_frame f;
    spa_pod_builder_push_object(b, &f, SPA_TYPE_OBJECT_Profiler, 0);

    spa_pod_builder_prop(b, SPA_PROFILER_info, 0);
    spa_pod_builder_add_struct(b, SPA_POD_Long(int64_t(1234)), SPA_POD_Float(0.1f), SPA_POD_Float(0.2f),
                               SPA_POD_Float(0.3f), SPA_POD_Int(xruns));

    spa_pod_builder_prop(b, SPA_PROFILER_clock, 0);
    const spa_fraction rate{1, 48000};
    if (legacy) {
        spa_pod_builder_add_struct(b, SPA_POD_Int(0), SPA_POD_Int(driver), SPA_POD_String("api.alsa.0"),
                                   SPA_POD_Long(t), SPA_POD_Fraction(&rate), SPA_POD_Long(int64_t(0)),
                                   SPA_POD_Long(int64_t(1024)), SPA_POD_Long(int64_t(480)), SPA_POD_Double(1.0),
                                   SPA_POD_Long(t + 21'333'333));
    } else {
        spa_pod_builder_add_struct(b, SPA_POD_Int(0), SPA_POD_Int(driver), SPA_POD_String("api.alsa.0"),
                                   SPA_POD_Long(t), SPA_POD_Fraction(&rate), SPA_POD_Long(int64_t(0)),
                                   SPA_POD_Long(int64_t(1024)), SPA_POD_Long(int64_t(480)), SPA_POD_Double(1.0),
                                   SPA_POD_Long(t + 21'333'333), SPA_POD_Int(1), SPA_POD_Int(77),
                                   SPA_POD_Long(int64_t(0)));
    }

    const spa_fraction latency{1024, 48000};
    spa_pod_builder_prop(b, SPA_PROFILER_driverBlock, 0);
    if (legacy)
        spa_pod_builder_add_struct(b, SPA_POD_Int(driver), SPA_POD_String("alsa_output"),
                                   SPA_POD_Long(t - 21'333'333), SPA_POD_Long(t), SPA_POD_Long(t + 3000),
                                   SPA_POD_Long(t + 9000), SPA_POD_Int(3), SPA_POD_Fraction(&latency));
    else
        spa_pod_builder_add_struct(b, SPA_POD_Int(driver), SPA_POD_String("alsa_output"),
                                   SPA_POD_Long(t - 21'333'333), SPA_POD_Long(t), SPA_POD_Long(t + 3000),
                                   SPA_POD_Long(t + 9000), SPA_POD_Int(3), SPA_POD_Fraction(&latency),
                                   SPA_POD_Int(xruns));

    const spa_fraction wish{256, 48000};
    spa_pod_builder_prop(b, SPA_PROFILER_followerBlock, 0);
    if (legacy)
        spa_pod_builder_add_struct(b, SPA_POD_Int(60), SPA_POD_String("Firefox"), SPA_POD_Long(t - 21'333'333),
                                   SPA_POD_Long(t), SPA_POD_Long(t + 1000), SPA_POD_Long(t + 2500), SPA_POD_Int(3),
                                   SPA_POD_Fraction(&wish));
    else
        spa_pod_builder_add_struct(b, SPA_POD_Int(60), SPA_POD_String("Firefox"), SPA_POD_Long(t - 21'333'333),
                                   SPA_POD_Long(t), SPA_POD_Long(t + 1000), SPA_POD_Long(t + 2500), SPA_POD_Int(3),
                                   SPA_POD_Fraction(&wish), SPA_POD_Int(5), SPA_POD_Bool(true));

    // Newer servers add a follower's clock; it is passed over.
    if (!legacy) {
        spa_pod_builder_prop(b, SPA_PROFILER_followerClock, 0);
        spa_pod_builder_add_struct(b, SPA_POD_Int(61), SPA_POD_String("other"), SPA_POD_Long(t),
                                   SPA_POD_Fraction(&rate), SPA_POD_Long(int64_t(0)), SPA_POD_Long(int64_t(1024)),
                                   SPA_POD_Long(int64_t(0)), SPA_POD_Double(1.0), SPA_POD_Long(t),
                                   SPA_POD_Long(int64_t(0)));
    }
    spa_pod_builder_pop(b, &f);
}

} // namespace

class TestPwProfiler : public QObject
{
    Q_OBJECT

private slots:
    void readsWhatPwTopReads()
    {
        std::vector<uint8_t> buffer(8192);
        spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer.data(), uint32_t(buffer.size()));
        spa_pod_frame f;
        spa_pod_builder_push_struct(&b, &f);
        addCycle(&b, 40, 1'000'000'000, 2);
        // Not a Profiler object: left out.
        spa_pod_builder_int(&b, 5);
        addCycle(&b, 41, 2'000'000'000, 0, true);
        auto *pod = static_cast<spa_pod *>(spa_pod_builder_pop(&b, &f));
        QVERIFY(pod);

        const std::vector<audio::Point> points = parseProfile(pod);
        QCOMPARE(points.size(), size_t(2));

        const audio::Point &p = points[0];
        QCOMPARE(p.cycles, int64_t(1234));
        QCOMPARE(p.xruns, 2u);
        QCOMPARE(audio::quantumFrames(p), 1024u);
        QCOMPARE(audio::rateHz(p), 48000u);
        QCOMPARE(p.delay, int64_t(480));
        QVERIFY(p.hasDriver);
        QCOMPARE(p.driver.id, 40u);
        QCOMPARE(p.driver.name, std::string("alsa_output"));
        QCOMPARE(audio::waitNs(p.driver), int64_t(3000));
        QCOMPARE(audio::busyNs(p.driver), int64_t(6000));
        QVERIFY(p.driver.hasXruns);
        QCOMPARE(p.driver.xruns, 2u);
        QCOMPARE(p.followers.size(), size_t(1));
        const audio::Block &fb = p.followers[0];
        QCOMPARE(fb.id, 60u);
        QCOMPARE(fb.name, std::string("Firefox"));
        QCOMPARE(fb.latencyNum, 256u);
        QCOMPARE(fb.latencyDenom, 48000u);
        QCOMPARE(audio::waitNs(fb), int64_t(1000));
        QCOMPARE(audio::busyNs(fb), int64_t(1500));
        QVERIFY(fb.hasXruns);
        QCOMPARE(fb.xruns, 5u);
        QVERIFY(fb.async);

        // The older layout: no xrun counts of the blocks, no async.
        const audio::Point &old = points[1];
        QCOMPARE(old.driver.id, 41u);
        QVERIFY(!old.driver.hasXruns);
        QCOMPARE(old.followers.size(), size_t(1));
        QVERIFY(!old.followers[0].hasXruns);
        QVERIFY(!old.followers[0].async);
        QCOMPARE(audio::quantumFrames(old), 1024u);
    }

    void leavesOutWhatDoesNotParse()
    {
        QVERIFY(parseProfile(nullptr).empty());

        // A cycle whose clock has the wrong types, and one without a
        // driver block.
        std::vector<uint8_t> buffer(4096);
        spa_pod_builder b = SPA_POD_BUILDER_INIT(buffer.data(), uint32_t(buffer.size()));
        spa_pod_frame f, o;
        spa_pod_builder_push_struct(&b, &f);
        spa_pod_builder_push_object(&b, &o, SPA_TYPE_OBJECT_Profiler, 0);
        spa_pod_builder_prop(&b, SPA_PROFILER_clock, 0);
        spa_pod_builder_add_struct(&b, SPA_POD_String("bad"));
        spa_pod_builder_pop(&b, &o);
        spa_pod_builder_push_object(&b, &o, SPA_TYPE_OBJECT_Profiler, 0);
        spa_pod_builder_prop(&b, SPA_PROFILER_info, 0);
        spa_pod_builder_add_struct(&b, SPA_POD_Long(int64_t(1)), SPA_POD_Float(0.f), SPA_POD_Float(0.f),
                                   SPA_POD_Float(0.f), SPA_POD_Int(0));
        spa_pod_builder_pop(&b, &o);
        auto *pod = static_cast<spa_pod *>(spa_pod_builder_pop(&b, &f));
        QVERIFY(parseProfile(pod).empty());

        // Not a struct at all.
        uint8_t ibuf[64];
        spa_pod_builder ib = SPA_POD_BUILDER_INIT(ibuf, sizeof(ibuf));
        spa_pod_builder_int(&ib, 1);
        QVERIFY(parseProfile(reinterpret_cast<spa_pod *>(ibuf)).empty());
    }
};

QTEST_GUILESS_MAIN(TestPwProfiler)
#include "test_pwprofiler.moc"
