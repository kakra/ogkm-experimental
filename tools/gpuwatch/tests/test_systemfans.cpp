// SPDX-License-Identifier: MIT
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstdio>
#include <string>

#include <sys/stat.h>
#include <unistd.h>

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

        SystemFans fans(root, "fan.nct6798.fan3 = Front\nfan.nct6798.fan3.show = always\nfan.nct6798.fan10 = -\n");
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

        // A changed configuration, applied live: names, hidden, shown.
        fans.applyConfig("fan.nct6798.fan2 = CPU\nfan.nct6798.fan1 = Rear\nfan.nct6798.fan1.show = always\n");
        QCOMPARE(f[2].name, std::string("CPU"));
        QVERIFY(f[1].visible());            // configured: shown from now on
        QCOMPARE(f[3].name, std::string("nct6798 fan3"));
        QVERIFY(!f[3].visible());           // no longer configured, never turned
        QVERIFY(!f[4].hidden);
        QVERIFY(f[4].visible());            // turned before while hidden
    }
    void showsPlausibleBoardTemperatures()
    {
        QTemporaryDir dir;
        const std::string root = dir.path().toStdString();
        for (const char *d : {"/hwmon1", "/hwmon2", "/hwmon3"})
            mkdir((root + d).c_str(), 0755);
        write(root + "/hwmon1/name", "coretemp\n");
        write(root + "/hwmon1/temp1_input", "60000\n");
        write(root + "/hwmon2/name", "nct6798\n");
        write(root + "/hwmon2/temp1_input", "47000\n");
        write(root + "/hwmon2/temp1_label", "SYSTIN\n");
        write(root + "/hwmon2/temp3_input", "6000\n");
        write(root + "/hwmon2/temp3_label", "AUXTIN0\n");
        write(root + "/hwmon2/temp6_input", "-1000\n");
        write(root + "/hwmon2/temp7_input", "83500\n");
        write(root + "/hwmon2/temp7_label", "PECI Agent 0\n");
        write(root + "/hwmon3/name", "nvme\n");
        write(root + "/hwmon3/temp1_input", "40000\n");

        SystemTemps temps(root, "temp.nct6798.temp7.show = hide\ntemp.nct6798.temp6.group = drives\n");
        const auto &s = temps.sensors();
        QCOMPARE(s.size(), size_t(5));      // coretemp left out
        QCOMPARE(int(s[0].group), int(SystemTemps::Group::Board));
        QCOMPARE(int(s[2].group), int(SystemTemps::Group::Drives));   // configured
        QCOMPARE(int(s[3].group), int(SystemTemps::Group::Chips));    // PECI
        QCOMPARE(int(s[4].group), int(SystemTemps::Group::Drives));
        QCOMPARE(s[4].name, std::string("nvme temp1"));
        std::vector<double> c;
        temps.read(c);
        QCOMPARE(c[0], 47.0);
        QVERIFY(s[0].visible);              // SYSTIN
        QVERIFY(!s[1].visible);             // AUXTIN0 at 6 °C: not connected
        QVERIFY(!s[2].visible);             // -1 °C
        QCOMPARE(s[2].name, std::string("nct6798 temp6"));
        QVERIFY(!s[3].visible);             // hidden by the configuration
        QVERIFY(s[4].visible);              // the drive at 40 °C
        // Decided once: a later odd reading doesn't hide it.
        write(root + "/hwmon2/temp1_input", "5000\n");
        temps.read(c);
        QVERIFY(s[0].visible);
    }
    void tellsChipsOfTheSameNameApart()
    {
        // Two NVMe drives: their own devices name them, models show.
        QTemporaryDir dir;
        const std::string root = dir.path().toStdString();
        for (const char *d : {"/nvme0", "/nvme1", "/hwmon0", "/hwmon1", "/hwmon2"})
            mkdir((root + d).c_str(), 0755);
        write(root + "/nvme0/model", "CT1000P3PSSD8      \n");
        for (const char *d : {"/hwmon0", "/hwmon1", "/hwmon2"})
            write(root + d + "/temp1_input", "40000\n");
        write(root + "/hwmon0/name", "nvme\n");
        write(root + "/hwmon0/temp1_label", "Composite\n");
        write(root + "/hwmon1/name", "nvme\n");
        write(root + "/hwmon2/name", "nct6798\n");
        QVERIFY(symlink((root + "/nvme0").c_str(), (root + "/hwmon0/device").c_str()) == 0);
        QVERIFY(symlink((root + "/nvme1").c_str(), (root + "/hwmon1/device").c_str()) == 0);

        SystemTemps temps(root, "temp.nvme@nvme1.temp1 = Games\n");
        const auto &s = temps.sensors();
        QCOMPARE(s.size(), size_t(3));
        QCOMPARE(s[0].chip, std::string("nvme@nvme0"));
        QCOMPARE(s[0].name, std::string("CT1000P3PSSD8 Composite"));
        QCOMPARE(s[1].chip, std::string("nvme@nvme1"));
        QCOMPARE(s[1].name, std::string("Games"));
        QCOMPARE(s[2].chip, std::string("nct6798"));    // alone: its name
    }
};

QTEST_GUILESS_MAIN(TestSystemFans)
#include "test_systemfans.moc"
