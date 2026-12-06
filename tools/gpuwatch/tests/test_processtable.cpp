// SPDX-License-Identifier: MIT
#include <QImage>
#include <QLabel>
#include <QTest>

#include "processtable.h"

// A process table's alignment, row colours and tints, offscreen.
class TestProcessTable : public QObject
{
    Q_OBJECT

    static QLabel *label(const ProcessTable &table, const QString &text)
    {
        for (QLabel *l : table.findChildren<QLabel *>()) {
            if (l->text() == text && l->isVisibleTo(&table))
                return l;
        }
        return nullptr;
    }

    static std::vector<QStringList> rows()
    {
        return {{QStringLiteral("game"), QStringLiteral("12"), QStringLiteral("presents")},
                {QStringLiteral("audio"), QStringLiteral("3"), QString()}};
    }

private slots:
    void alignment()
    {
        ProcessTable table({QStringLiteral("Thread"), QStringLiteral("CPU"), QStringLiteral("Note")}, QString());
        table.setColumnAlignment(2, Qt::AlignLeft);
        table.setRows(rows());
        QCOMPARE(label(table, QStringLiteral("Thread"))->alignment() & Qt::AlignHorizontal_Mask, Qt::AlignLeft);
        QCOMPARE(label(table, QStringLiteral("CPU"))->alignment() & Qt::AlignHorizontal_Mask, Qt::AlignRight);
        QCOMPARE(label(table, QStringLiteral("12"))->alignment() & Qt::AlignHorizontal_Mask, Qt::AlignRight);
        QCOMPARE(label(table, QStringLiteral("Note"))->alignment() & Qt::AlignHorizontal_Mask, Qt::AlignLeft);
        QCOMPARE(label(table, QStringLiteral("presents"))->alignment() & Qt::AlignHorizontal_Mask, Qt::AlignLeft);
        // Rows added later take it too.
        auto more = rows();
        more.push_back({QStringLiteral("worker"), QStringLiteral("1"), QStringLiteral("later")});
        table.setRows(more);
        QCOMPARE(label(table, QStringLiteral("later"))->alignment() & Qt::AlignHorizontal_Mask, Qt::AlignLeft);
    }

    void rowColor()
    {
        ProcessTable table({QStringLiteral("Thread"), QStringLiteral("CPU"), QStringLiteral("Note")}, QString());
        table.setRows(rows());
        const QColor text = table.palette().color(QPalette::WindowText);
        const QColor red(200, 30, 30);
        table.setRowColor(0, red);
        QCOMPARE(label(table, QStringLiteral("game"))->palette().color(QPalette::WindowText), red);
        QCOMPARE(label(table, QStringLiteral("12"))->palette().color(QPalette::WindowText), red);
        QCOMPARE(label(table, QStringLiteral("audio"))->palette().color(QPalette::WindowText), text);
        // Back to the table's text colour.
        table.setRowColor(0, QColor());
        QCOMPARE(label(table, QStringLiteral("game"))->palette().color(QPalette::WindowText), text);
        // A colour set before the row exists holds once it does.
        table.setRowColor(2, red);
        auto more = rows();
        more.push_back({QStringLiteral("worker"), QStringLiteral("1"), QString()});
        table.setRows(more);
        QCOMPARE(label(table, QStringLiteral("worker"))->palette().color(QPalette::WindowText), red);
    }

    void tint()
    {
        ProcessTable table({QStringLiteral("Thread"), QStringLiteral("CPU"), QStringLiteral("Note")}, QString());
        table.setAutoFillBackground(true);
        table.reserveRowTints();
        table.setRows(rows());
        table.resize(table.sizeHint());
        table.show();
        QVERIFY(QTest::qWaitForWindowExposed(&table));
        const QSize size = table.size();
        const QColor tint(0, 0, 255);
        table.setRowTint(0, tint);
        // A tint changes nothing in the layout.
        QCOMPARE(table.sizeHint(), size);
        const QImage image = table.grab().toImage();
        const QColor background = table.palette().color(QPalette::Window);
        // Left of the first column, inside the reserved room: tinted in the
        // tinted row only.
        const QLabel *game = label(table, QStringLiteral("game"));
        const QLabel *audio = label(table, QStringLiteral("audio"));
        const int x = game->geometry().left() - 2;
        QVERIFY(x >= 0);
        QCOMPARE(image.pixelColor(x, game->geometry().center().y()), tint);
        QCOMPARE(image.pixelColor(x, audio->geometry().center().y()), background);
        table.setRowTint(0, QColor());
        const QImage plain = table.grab().toImage();
        QCOMPARE(plain.pixelColor(x, game->geometry().center().y()), background);
    }
};

QTEST_MAIN(TestProcessTable)
#include "test_processtable.moc"
