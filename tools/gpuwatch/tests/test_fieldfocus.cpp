// SPDX-License-Identifier: MIT
#include <QApplication>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QTest>
#include <QVBoxLayout>

#include "fieldfocus.h"

// Rows of named fields rebuilt while one of them has the focus, in a
// scrolling page with more fields below, offscreen.
class TestFieldFocus : public QObject
{
    Q_OBJECT

    struct Page {
        QScrollArea scroll;
        QVBoxLayout *rows = nullptr;

        Page()
        {
            auto *content = new QWidget;
            auto *page = new QVBoxLayout(content);
            rows = new QVBoxLayout;
            page->addLayout(rows);
            addRows();
            for (int i = 0; i < 10; ++i)
                page->addWidget(new QLineEdit(QStringLiteral("below %1").arg(i), content));
            scroll.setWidgetResizable(true);
            scroll.setWidget(content);
            scroll.resize(300, 200);
        }

        void addRows()
        {
            for (int i = 0; i < 10; ++i) {
                auto *row = new QWidget(scroll.widget());
                auto *h = new QHBoxLayout(row);
                auto *edit = new QLineEdit(QStringLiteral("fan %1").arg(i), row);
                edit->setProperty("key", QStringLiteral("fan.%1").arg(i));
                h->addWidget(edit);
                rows->addWidget(row);
            }
        }

        void removeRows()
        {
            while (QLayoutItem *item = rows->takeAt(0)) {
                item->widget()->hide();
                item->widget()->deleteLater();
                delete item;
            }
        }

        QLineEdit *field(int row) const { return rows->itemAt(row)->widget()->findChild<QLineEdit *>(); }
    };

    static void focusField(Page &page, int row)
    {
        page.scroll.show();
        QVERIFY(QTest::qWaitForWindowActive(&page.scroll));
        page.scroll.ensureWidgetVisible(page.field(row));
        page.field(row)->setFocus();
        QVERIFY(page.field(row)->hasFocus());
    }

private slots:
    void hidingTheFocusScrolls()
    {
        // Why the field gives up its focus: else the page jumps.
        Page page;
        focusField(page, 2);
        const int at = page.scroll.verticalScrollBar()->value();
        page.removeRows();
        page.addRows();
        QVERIFY(page.scroll.verticalScrollBar()->value() > at);
    }

    void keepsPlaceAndCursor()
    {
        Page page;
        focusField(page, 2);
        page.field(2)->setCursorPosition(1);
        const int at = page.scroll.verticalScrollBar()->value();

        const FieldFocus focus(page.rows, "key");
        page.removeRows();
        page.addRows();
        focus.restore(page.rows);
        QCoreApplication::processEvents();

        QCOMPARE(page.scroll.verticalScrollBar()->value(), at);
        QCOMPARE(QApplication::focusWidget(), page.field(2));
        QCOMPARE(page.field(2)->cursorPosition(), 1);
    }

    void keepsSelection()
    {
        Page page;
        focusField(page, 2);
        page.field(2)->setSelection(4, -3);   // "an ", cursor at its start

        const FieldFocus focus(page.rows, "key");
        page.removeRows();
        page.addRows();
        focus.restore(page.rows);

        QCOMPARE(page.field(2)->selectionStart(), 1);
        QCOMPARE(page.field(2)->selectedText(), QStringLiteral("an "));
        QCOMPARE(page.field(2)->cursorPosition(), 1);
    }

    void leavesOtherFocus()
    {
        // A field outside the rows keeps its focus untouched.
        Page page;
        page.scroll.show();
        QVERIFY(QTest::qWaitForWindowActive(&page.scroll));
        auto *below = page.scroll.widget()->findChildren<QLineEdit *>().last();
        below->setFocus();
        const FieldFocus focus(page.rows, "key");
        QVERIFY(below->hasFocus());
        focus.restore(page.rows);
        QVERIFY(below->hasFocus());
    }
};

QTEST_MAIN(TestFieldFocus)
#include "test_fieldfocus.moc"
