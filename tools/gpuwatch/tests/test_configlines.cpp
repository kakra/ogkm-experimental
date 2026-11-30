// SPDX-License-Identifier: MIT
#include <QTest>

#include "configlines.h"

class TestConfigLines : public QObject
{
    Q_OBJECT

private slots:
    void keepsCommentsAndUnknownEntries()
    {
        ConfigLines c("# my fans\nfan.nct6798.fan2 = CPU\n\nfan.it87.fan1 = Old board\nfan.nct6798.fan3=Front\n");
        QCOMPARE(c.value("fan.nct6798.fan3"), std::string("Front"));
        c.set("fan.nct6798.fan2", "CPU cooler");
        c.set("fan.nct6798.fan7", "-");
        c.remove("fan.it87.fan1");
        QCOMPARE(c.text(), std::string("# my fans\nfan.nct6798.fan2 = CPU cooler\n\nfan.nct6798.fan3=Front\n"
                                       "fan.nct6798.fan7 = -\n"));
        QVERIFY(!c.has("fan.it87.fan1"));
        QCOMPARE(c.entries().size(), size_t(3));
    }

    void editsRepeatedKeysInPlace()
    {
        ConfigLines c("# leave out\nblacklist=EDLaunch.exe\nother=1\nblacklist=foo.exe\n");
        QCOMPARE(c.values("blacklist"), (std::vector<std::string>{"EDLaunch.exe", "foo.exe"}));
        c.setValues("blacklist", {"EDLaunch.exe", "bar.exe"});
        QCOMPARE(c.text(), std::string("# leave out\nblacklist=EDLaunch.exe\nblacklist=bar.exe\nother=1\n"));
        c.setValues("blacklist", {});
        QCOMPARE(c.text(), std::string("# leave out\nother=1\n"));
        ConfigLines empty;
        empty.setValues("blacklist", {"x"});
        QCOMPARE(empty.text(), std::string("blacklist=x\n"));
    }
};

QTEST_GUILESS_MAIN(TestConfigLines)
#include "test_configlines.moc"
