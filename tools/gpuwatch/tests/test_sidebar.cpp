// SPDX-License-Identifier: MIT
#include <QAbstractItemDelegate>
#include <QListWidget>
#include <QStyleOptionViewItem>
#include <QTest>

#include "sidebar.h"

// The sidebar's rows against what its delegate draws in them, offscreen.
class TestSidebar : public QObject
{
    Q_OBJECT

    // The height a row has against the one its LEDs need.
    static std::pair<int, int> rowHeights(Sidebar &sidebar, int entry)
    {
        auto *list = sidebar.findChildren<QListWidget *>().value(0);
        const QModelIndex index = list->model()->index(entry, 0);
        QStyleOptionViewItem option;
        option.initFrom(list);
        return {list->visualRect(index).height(), list->itemDelegate()->sizeHint(option, index).height()};
    }

    // Critical as the power limits are: never given way for room.
    static Sidebar::Status led(const char *name, Category color, bool shown = true)
    {
        Sidebar::Status s{QString::fromLatin1(name), color};
        s.shown = shown;
        s.priority = statusfit::kCritical;
        return s;
    }

    static int shown(const Sidebar &sidebar, int entry)
    {
        const auto *status = sidebar.status(entry);
        return int(std::count_if(status->begin(), status->end(), [](const Sidebar::Status &s) { return s.visible(); }));
    }

private slots:
    void initTestCase()
    {
        QVERIFY(QGuiApplication::platformName() == QStringLiteral("offscreen"));
    }

    // A rare LED (Board limit) that lights the first time: drawn only
    // once its row has grown, never into the next entry's row.
    void rareLedWaitsForItsRow()
    {
        Sidebar sidebar;
        sidebar.resize(Sidebar::collapsedWidth() * 4, 800);
        sidebar.addEntry(QStringLiteral("Overview"));
        const int power = sidebar.addEntry(QStringLiteral("Power"), int(Category::GpuPower));
        const int clocks = sidebar.addEntry(QStringLiteral("Clocks"), int(Category::GpuClock));
        sidebar.setStatus(power, {led("Power limit", Category::GpuPower), led("Power brake", Category::GpuPower),
                                  led("Board limit", Category::GpuPower, false)});
        sidebar.setStatus(clocks, {led("Idle", Category::GpuClock)});
        sidebar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sidebar));

        auto [has, needs] = rowHeights(sidebar, power);
        QCOMPARE(shown(sidebar, power), 2);
        QCOMPARE(has, needs);

        // Before the next layout: still two LEDs in a row for two.
        sidebar.setStatusShown(power, 2, true);
        std::tie(has, needs) = rowHeights(sidebar, power);
        QCOMPARE(shown(sidebar, power), 2);
        QCOMPARE(has, needs);

        // With it: three, and the row has grown for them.
        sidebar.fit();
        const int before = has;
        std::tie(has, needs) = rowHeights(sidebar, power);
        QCOMPARE(shown(sidebar, power), 3);
        QCOMPARE(has, needs);
        QVERIFY(has > before);
    }

    // The same while collapsed: no rows to grow, shown with the layout
    // all the same, and the rows fit once expanded.
    void rareLedWhileCollapsed()
    {
        Sidebar sidebar;
        sidebar.resize(Sidebar::collapsedWidth() * 4, 800);
        const int power = sidebar.addEntry(QStringLiteral("Power"), int(Category::GpuPower));
        sidebar.setStatus(power, {led("Power limit", Category::GpuPower), led("Board limit", Category::GpuPower, false)});
        sidebar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sidebar));

        sidebar.setCollapsed(true);
        sidebar.setStatusShown(power, 1, true);
        sidebar.fit();
        QVERIFY(sidebar.status(power)->at(1).shown);
        sidebar.setCollapsed(false);
        const auto [has, needs] = rowHeights(sidebar, power);
        QCOMPARE(shown(sidebar, power), 2);
        QCOMPARE(has, needs);
    }

    // A group's first entry has room above it; the entries keep their
    // indices, the bottom entry's after them.
    void groupsLeaveRoomAbove()
    {
        Sidebar sidebar;
        sidebar.resize(Sidebar::collapsedWidth() * 4, 800);
        sidebar.addEntry(QStringLiteral("Overview"));
        const int frames = sidebar.addEntry(QStringLiteral("Frames"), int(Category::Fps));
        sidebar.startGroup();
        const int clocks = sidebar.addEntry(QStringLiteral("Clocks"), int(Category::GpuClock));
        const int power = sidebar.addEntry(QStringLiteral("Power"), int(Category::GpuPower));
        const int settings = sidebar.addBottomEntry(QStringLiteral("Settings"));
        QCOMPARE(clocks, 2);
        QCOMPARE(settings, 4);
        int picked = -1;
        sidebar.onSelect = [&](int entry) { picked = entry; };
        sidebar.show();
        QVERIFY(QTest::qWaitForWindowExposed(&sidebar));

        const int plain = rowHeights(sidebar, frames).first;
        QVERIFY(rowHeights(sidebar, clocks).first > plain);
        QCOMPARE(rowHeights(sidebar, power).first, plain);

        auto *list = sidebar.findChildren<QListWidget *>().value(0);
        const QRect row = list->visualRect(list->model()->index(clocks, 0));
        QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, row.center() + QPoint(0, 4));
        QCOMPARE(picked, clocks);
        QCOMPARE(sidebar.entryName(clocks), QStringLiteral("Clocks"));

        // A group asked for before the first entry leaves no room.
        Sidebar other;
        other.startGroup();
        other.addEntry(QStringLiteral("Overview"));
        other.addEntry(QStringLiteral("Frames"));
        other.show();
        QVERIFY(QTest::qWaitForWindowExposed(&other));
        QCOMPARE(rowHeights(other, 0).first, rowHeights(other, 1).first);
    }
};

QTEST_MAIN(TestSidebar)
#include "test_sidebar.moc"
