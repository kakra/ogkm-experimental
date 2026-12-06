// SPDX-License-Identifier: MIT
#include <QTest>

#include "autopick.h"

using autopick::dimmed;

class TestAutoPick : public QObject
{
    Q_OBJECT

private slots:
    void autoDimsTheOthers()
    {
        // Auto | Chips | Board | Drives, Auto checked and picking Board.
        QCOMPARE(dimmed(4, 0, 0, 2), (std::vector<bool>{false, true, false, true}));
    }

    void chosenGroupDimsNothing()
    {
        QCOMPARE(dimmed(4, 3, 0, 2), std::vector<bool>(4, false));
        QCOMPARE(dimmed(4, 2, 0, 2), std::vector<bool>(4, false));
    }

    void unknownPickDimsNothing()
    {
        QCOMPARE(dimmed(4, 0, 0, -1), std::vector<bool>(4, false));
        QCOMPARE(dimmed(4, 0, 0, 4), std::vector<bool>(4, false));
        QCOMPARE(dimmed(4, 0, 0, 0), std::vector<bool>(4, false));
    }

    void withoutAutoNothing()
    {
        QCOMPARE(dimmed(3, -1, -1, 1), std::vector<bool>(3, false));
        QCOMPARE(dimmed(3, -1, 0, 1), std::vector<bool>(3, false));
    }
};

QTEST_GUILESS_MAIN(TestAutoPick)
#include "test_autopick.moc"
