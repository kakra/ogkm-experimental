// SPDX-License-Identifier: MIT
#include <QTest>

#include "settingsundo.h"

class TestSettingsUndo : public QObject
{
    Q_OBJECT

private slots:
    void revertsToTheValueOfTheStart()
    {
        SettingsUndo u;
        u.set("rate", "60");                // not on the page: nothing kept
        QVERIFY(!u.changed("rate"));
        u.start({{"rate", "4"}, {"smooth", "0"}});
        QVERIFY(!u.anyChanged());
        u.set("rate", "30");
        u.set("rate", "60");                // no steps: back to the start
        QVERIFY(u.changed("rate"));
        QVERIFY(!u.changed("smooth"));
        QCOMPARE(u.revert("rate"), std::string("4"));
        QVERIFY(!u.anyChanged());
        u.set("smooth", "1");
        u.set("smooth", "0");               // set back by hand: unchanged
        QVERIFY(!u.changed("smooth"));
    }
    void revertsAllAndNewFields()
    {
        SettingsUndo u;
        u.start({{"fan.nct6798.fan2", "CPU"}, {"temp.nct6798.temp9", "Old"}});
        u.set("fan.nct6798.fan2", "");      // the name removed: default
        u.set("fan.nct6798.fan3", "Front"); // a field new on the page
        u.set("temp.nct6798.temp9", "");    // an unknown sensor removed
        QCOMPARE(u.changedKeys().size(), size_t(3));
        const SettingsUndo::Values back = u.revertAll();
        QCOMPARE(back.at("fan.nct6798.fan2"), std::string("CPU"));
        QCOMPARE(back.at("fan.nct6798.fan3"), std::string(""));
        QCOMPARE(back.at("temp.nct6798.temp9"), std::string("Old"));
        QVERIFY(!u.anyChanged());
    }
    void mergesChangesFromOutside()
    {
        SettingsUndo u;
        u.start({{"a", "1"}, {"b", "1"}, {"c", "1"}});
        u.set("a", "2");                    // the user's
        const SettingsUndo::Values now = u.merge({{"a", "9"}, {"b", "9"}, {"d", "9"}});
        QCOMPARE(now.at("a"), std::string("2"));    // the user's value stays
        QCOMPARE(now.at("b"), std::string("9"));    // untouched: taken over
        QCOMPARE(now.at("c"), std::string(""));     // removed outside
        QCOMPARE(now.at("d"), std::string("9"));
        QVERIFY(u.changed("a"));
        QCOMPARE(u.base("a"), std::string("1"));
        QVERIFY(!u.changed("b"));
        QCOMPARE(u.revert("b"), std::string("9"));  // the new base
        QVERIFY(!u.changed("c"));
        u.clear();                          // the page left: kept for good
        QVERIFY(!u.active());
        QVERIFY(!u.changed("a"));
        QCOMPARE(u.merge({{"a", "5"}}).at("a"), std::string("5"));
    }
};

QTEST_GUILESS_MAIN(TestSettingsUndo)
#include "test_settingsundo.moc"
