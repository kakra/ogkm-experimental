// SPDX-License-Identifier: MIT
#include <QTest>

#include "labelmode.h"

class TestLabelMode : public QObject
{
    Q_OBJECT

private slots:
    void picksTheMostTextThatFits()
    {
        QCOMPARE(chooseLabelMode(1200, 1100, 600), LabelMode::Full);
        QCOMPARE(chooseLabelMode(1100, 1100, 600), LabelMode::Full);
        QCOMPARE(chooseLabelMode(1099, 1100, 600), LabelMode::Short);
        QCOMPARE(chooseLabelMode(600, 1100, 600), LabelMode::Short);
        QCOMPARE(chooseLabelMode(599, 1100, 600), LabelMode::None);
        QCOMPARE(chooseLabelMode(0, 1100, 600), LabelMode::None);
    }
};

QTEST_GUILESS_MAIN(TestLabelMode)
#include "test_labelmode.moc"
