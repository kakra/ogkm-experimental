// SPDX-License-Identifier: MIT
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstdio>
#include <string>

#include <sys/stat.h>

#include "systemfans.h"

namespace {

void write(const std::string &path, const std::string &text)
{
    FILE *f = fopen(path.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

} // namespace

class TestSystemFans : public QObject
{
    Q_OBJECT

private slots:
    void parsesTheConfiguration()
    {
        const auto c = SystemFans::parseConfig("# names\nfan.nct6798.fan2 = CPU cooler\n"
                                               "  fan.nct6798.fan7=-  \nother = 1\nfan.x.fan1 =\n");
        QCOMPARE(c.size(), size_t(2));
        QCOMPARE(c.at("fan.nct6798.fan2"), std::string("CPU cooler"));
        QCOMPARE(c.at("fan.nct6798.fan7"), std::string("-"));
    }

    void showsFansOnceTheyTurned()
    {
        QTemporaryDir dir;
        const std::string root = dir.path().toStdString();
        for (const char *d : {"/hwmon1", "/hwmon11", "/hwmon2"})
            mkdir((root + d).c_str(), 0755);
        write(root + "/hwmon1/name", "nvidia\n");
        write(root + "/hwmon1/fan1_input", "1000\n");
        write(root + "/hwmon2/name", "thinkpad\n");
        write(root + "/hwmon2/fan1_input", "0\n");
        write(root + "/hwmon2/fan1_label", "Fan\n");
        write(root + "/hwmon11/name", "nct6798\n");
        write(root + "/hwmon11/fan1_input", "0\n");
        write(root + "/hwmon11/fan2_input", "1457\n");
        write(root + "/hwmon11/fan3_input", "0\n");
        write(root + "/hwmon11/fan10_input", "0\n");

        SystemFans fans(root, "fan.nct6798.fan3 = Front\nfan.nct6798.fan10 = -\n");
        const auto &f = fans.fans();
        // The GPU's own device is left out; hwmon2 before hwmon11.
        QCOMPARE(f.size(), size_t(5));
        QCOMPARE(f[0].name, std::string("Fan"));
        QCOMPARE(f[1].name, std::string("nct6798 fan1"));
        QCOMPARE(f[2].name, std::string("nct6798 fan2"));
        QCOMPARE(f[3].name, std::string("Front"));
        QCOMPARE(f[4].channel, std::string("fan10"));

        std::vector<double> rpm;
        QVERIFY(fans.read(rpm));        // fan2 turns
        QCOMPARE(rpm[2], 1457.0);
        QVERIFY(!f[0].visible() && !f[1].visible());
        QVERIFY(f[2].visible());
        QVERIFY(f[3].visible());        // configured
        QVERIFY(!f[4].visible());       // hidden

        // Stopping keeps it; a hidden fan turning stays hidden.
        write(root + "/hwmon11/fan2_input", "0\n");
        write(root + "/hwmon11/fan10_input", "900\n");
        QVERIFY(!fans.read(rpm));
        QVERIFY(f[2].visible());
        QVERIFY(!f[4].visible());
        QCOMPARE(rpm[2], 0.0);
    }
};

QTEST_GUILESS_MAIN(TestSystemFans)
#include "test_systemfans.moc"
