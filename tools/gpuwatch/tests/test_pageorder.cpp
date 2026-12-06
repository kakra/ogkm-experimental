// SPDX-License-Identifier: MIT
#include <QTest>

#include "pageorder.h"

class TestPageOrder : public QObject
{
    Q_OBJECT

    static QStringList placed(const std::vector<QString> &names, QString *marks = nullptr)
    {
        QStringList out;
        for (const pageorder::Slot &s : pageorder::arrange(names)) {
            out << names[s.page];
            if (marks)
                *marks += s.groupStart ? QLatin1Char('|') : QLatin1Char('.');
        }
        return out;
    }

private slots:
    void pinsTheOrder()
    {
        // In the order GpuView builds them.
        const std::vector<QString> built = {"Power", "Clocks", "Temperature", "Utilization", "Video", "Memory", "PCIe",
                                            "Fans", "Driver events", "Audio", "CPU", "Frames", "Bottleneck"};
        QString marks;
        QCOMPARE(placed(built, &marks),
                 QStringList({"Bottleneck", "Frames", "Utilization", "Clocks", "Power", "Temperature", "Fans", "Memory",
                              "PCIe", "Video", "Driver events", "CPU", "Audio"}));
        // The Overview, there before them, opens the first group.
        QCOMPARE(marks, QString("..|........|."));
    }

    void leavesGapsWhereAPageIsMissing()
    {
        // No PipeWire, no video engines: the others keep their order, a
        // group without pages leaves no mark.
        QString marks;
        QCOMPARE(placed({"CPU", "Clocks", "Frames", "Bottleneck"}, &marks),
                 QStringList({"Bottleneck", "Frames", "Clocks", "CPU"}));
        QCOMPARE(marks, QString("..||"));
        marks.clear();
        QCOMPARE(placed({"CPU", "Bottleneck"}, &marks), QStringList({"Bottleneck", "CPU"}));
        QCOMPARE(marks, QString(".|"));
    }

    void unknownPagesComeLast()
    {
        QString marks;
        QCOMPARE(placed({"New", "Audio", "Frames"}, &marks), QStringList({"Frames", "Audio", "New"}));
        QCOMPARE(marks, QString(".|."));
    }
};

QTEST_GUILESS_MAIN(TestPageOrder)
#include "test_pageorder.moc"
