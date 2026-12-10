// SPDX-License-Identifier: MIT
#include <QTest>

#include "pagerefresh.h"

class TestPageRefresh : public QObject
{
    Q_OBJECT

private slots:
    void drawsEverySampleWhilePresenting()
    {
        PageRefresh r;
        QVERIFY(r.due(true, true, true));
        QVERIFY(r.due(true, true, true));
        // Off the page nothing draws.
        QVERIFY(!r.due(false, true, true));
    }

    void keepsTheLastPictureWithoutFrames()
    {
        PageRefresh r;
        QVERIFY(r.due(true, true, true));
        // The client paused or ended: the page keeps what it showed.
        QVERIFY(!r.due(true, false, true));
        QVERIFY(!r.due(true, false, true));
        // Without a client it draws its empty picture.
        QVERIFY(r.due(true, false, false));
    }

    void anEndedChoiceDrawsOnce()
    {
        // ETS2 presented and filled the thread table; then the choice went
        // to Elite Dangerous, which had ended. The page must draw once for
        // Elite, or ETS2's threads stay under Elite's name.
        PageRefresh r;
        QVERIFY(r.due(true, true, true));
        r.invalidate();
        QVERIFY(r.pending());
        QVERIFY(r.due(true, false, true));
        QVERIFY(!r.pending());
        QVERIFY(!r.due(true, false, true));
    }

    void aChoiceOffThePageWaitsForThePage()
    {
        PageRefresh r;
        r.invalidate();
        QVERIFY(!r.due(false, false, true));
        QVERIFY(!r.due(false, false, true));
        QVERIFY(r.pending());
        QVERIFY(r.due(true, false, true));
        QVERIFY(!r.pending());
    }
};

QTEST_GUILESS_MAIN(TestPageRefresh)
#include "test_pagerefresh.moc"
