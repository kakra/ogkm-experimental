// SPDX-License-Identifier: MIT
#include <QTest>

#include <cmath>
#include <string>
#include <vector>

#include "cooling.h"

namespace {

SystemTemps::Sensor sensor(const std::string &chip, const std::string &channel, SystemTemps::Group group)
{
    SystemTemps::Sensor s;
    s.chip = chip;
    s.channel = channel;
    s.group = group;
    return s;
}

} // namespace

class TestCooling : public QObject
{
    Q_OBJECT

private slots:
    void readsTheIntakeKey()
    {
        QCOMPARE(cooling::intakeKey("fan.nct6798.fan2 = CPU\ncooling.intake = nct6798.temp4\n"),
                 std::string("nct6798.temp4"));
        QCOMPARE(cooling::intakeKey("# cooling.intake = nct6798.temp4\n"), std::string());
        QCOMPARE(cooling::intakeKey(std::string()), std::string());
    }

    void findsTheSensorByChipAndChannel()
    {
        using G = SystemTemps::Group;
        const std::vector<SystemTemps::Sensor> sensors = {sensor("nct6798", "temp1", G::Board),
                                                          sensor("nct6798", "temp4", G::Board),
                                                          sensor("nvme@nvme0", "temp1", G::Drives)};
        QCOMPARE(cooling::findSensor(sensors, "nct6798.temp4"), 1);
        QCOMPARE(cooling::findSensor(sensors, "nvme@nvme0.temp1"), 2);
        QCOMPARE(cooling::findSensor(sensors, "nct6798.temp9"), -1);
        QCOMPARE(cooling::findSensor(sensors, std::string()), -1);
        QCOMPARE(cooling::sensorKey(sensors[1]), std::string("nct6798.temp4"));
    }

    void offersPlausibleBoardSensorsFirst()
    {
        using G = SystemTemps::Group;
        const std::vector<SystemTemps::Sensor> sensors = {
            sensor("nvme", "temp1", G::Drives),     // 0: plausible drive
            sensor("nct6798", "temp1", G::Board),   // 1: unconnected, -1 °C
            sensor("nct6798", "temp2", G::Chips),   // 2: plausible chip
            sensor("nct6798", "temp3", G::Board),   // 3: plausible board
            sensor("nct6798", "temp4", G::Board),   // 4: unreadable
            sensor("nct6798", "temp5", G::Board),   // 5: plausible board
        };
        const std::vector<double> celsius = {38, -1, 45, 29, NAN, 31};
        QCOMPARE(cooling::intakeChoices(sensors, celsius), (std::vector<size_t>{3, 5, 2, 0, 1, 4}));
    }
};

QTEST_GUILESS_MAIN(TestCooling)
#include "test_cooling.moc"
