// SPDX-License-Identifier: MIT
#include <QTest>

#include "statusfit.h"

using namespace statusfit;

class TestStatusFit : public QObject
{
    Q_OBJECT

private slots:
    void onlyRoutineOnesLongestIdleFirst()
    {
        const std::vector<Item> items = {
            {kRoutine, false, 500},     // 0: IDLE, active a while ago
            {kCritical, false, -1},     // 1: HTH, never
            {kRoutine, false, -1},      // 2: APP, never
            {kCritical, true, 900},     // 3: THERM, glowing: stays
            {kCritical, false, 100},    // 4: FAN, long ago
            {kRoutine, true, 1000},     // 5: VK, on: stays
            {kRoutine, false, 800},     // 6: FIX, recently
        };
        // Critical ones (1, 4) never give way, lit ones (3, 5) neither.
        const int64_t later = 1000 + kHoldNs;
        QCOMPARE(hideOrder(items, later), (std::vector<size_t>{2, 0, 6}));
    }

    void neverHidesLitItems()
    {
        QVERIFY(hideOrder({{kRoutine, true, 1}, {kCritical, true, -1}}, kHoldNs * 2).empty());
    }

    void holdsALedAMinuteAfterItWasActive()
    {
        const std::vector<Item> items = {{kRoutine, false, 10'000'000'000LL}, {kRoutine, false, -1}};
        // 30 s after: only the never active one may go.
        QCOMPARE(hideOrder(items, 40'000'000'000LL), std::vector<size_t>{1});
        // A minute after: both, the never active one first.
        QCOMPARE(hideOrder(items, 10'000'000'000LL + kHoldNs), (std::vector<size_t>{1, 0}));
    }

    void gateWaitsForTheMouseAndBundles()
    {
        LayoutGate gate;
        QVERIFY(!gate.due(kHoldNs, false));     // nothing asked for
        gate.request();
        QVERIFY(!gate.due(kHoldNs, true));      // the mouse is over the sidebar: frozen
        QVERIFY(gate.pending());
        QVERIFY(gate.due(kHoldNs + 1, false));  // left: applied
        gate.request();
        QVERIFY(!gate.due(kHoldNs + LayoutGate::kIntervalNs / 2, false));  // too soon
        QVERIFY(gate.due(kHoldNs + 1 + LayoutGate::kIntervalNs, false));
        QVERIFY(!gate.pending());
    }
};

QTEST_GUILESS_MAIN(TestStatusFit)
#include "test_statusfit.moc"
