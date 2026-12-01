// SPDX-License-Identifier: MIT
#include <QTest>

#include "gridcolumns.h"

class TestGridColumns : public QObject
{
    Q_OBJECT

private slots:
    void balancesTheRows()
    {
        // Room for 3, everything fits the height.
        QCOMPARE(gridColumns(4, 3, 3, 10), 2);     // 2 + 2, not 3 + 1
        QCOMPARE(gridColumns(5, 3, 3, 10), 3);     // 3 + 2
        QCOMPARE(gridColumns(6, 3, 3, 10), 3);
        QCOMPARE(gridColumns(7, 3, 3, 10), 3);     // 2 columns would be 4 rows
        QCOMPARE(gridColumns(8, 3, 3, 10), 3);
        QCOMPARE(gridColumns(9, 2, 3, 10), 2);     // only 2 fit the width
        QCOMPARE(gridColumns(3, 1, 3, 10), 1);
        QCOMPARE(gridColumns(0, 3, 3, 10), 3);
    }

    void widensWhereTheHeightIsShort()
    {
        // 8 cards, 3 preferred: 3 rows; 2 fit the height and 4 the width.
        QCOMPARE(gridColumns(8, 4, 3, 2), 4);      // 4 + 4
        // Not wider than the width allows.
        QCOMPARE(gridColumns(8, 3, 3, 2), 3);
        // 9 cards, 2 rows fit: 5 columns would do, the width has 4: 3 rows
        // either way, so the balanced 3 stays.
        QCOMPARE(gridColumns(9, 4, 3, 2), 3);
        // 9 cards, 5 fit the width: 5 + 4.
        QCOMPARE(gridColumns(9, 5, 3, 2), 5);
    }
};

QTEST_GUILESS_MAIN(TestGridColumns)
#include "test_gridcolumns.moc"
