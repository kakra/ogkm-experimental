// SPDX-License-Identifier: MIT
#pragma once

#include <map>
#include <string>
#include <vector>

// The number in the first line of a sysfs file, NaN if it can't be
// read or is empty.
double readSensorValue(const std::string &path);

// The fans of the system that hwmon devices other than the GPU's report
// (Super I/O chips such as nct6798 or it87, laptops' embedded
// controllers). Their channels have no fixed meaning: which header fan2
// is depends on the board, so a fan is named "<chip> fan<N>" or by its
// label, unless the configuration names it.
//
// A fan shows once it turned (more than 0 rpm) during the session and
// stays then, also when it stops; unconnected channels read 0 and never
// show. The configuration names fans, and shows them from the start or
// hides them:
//
//     # ~/.config/ogkm/gpuwatch-sensors.conf
//     fan.nct6798.fan2 = CPU
//     fan.nct6798.fan3 = Front
//     fan.nct6798.fan3.show = always
//     fan.nct6798.fan7.show = hide      (or "fan.nct6798.fan7 = -")
class SystemFans
{
public:
    struct Fan
    {
        std::string chip;       // hwmon name, e.g. "nct6798"
        std::string channel;    // "fan2"
        std::string name;       // shown: configured name, label or "chip channel"
        std::string input;      // path of fanN_input
        std::string label;      // of the driver, if any
        bool configured = false;    // shown from the start (show = always)
        bool hidden = false;        // show = hide, or the name "-"
        bool seen = false;          // turned during the session
        bool visible() const { return !hidden && (configured || seen); }
    };

    // Lines "fan.<chip>.<channel> = <name>" and "….show = always|hide|auto",
    // "temp." the same, "#" comments; the name "-" hides it too.
    static std::map<std::string, std::string> parseConfig(const std::string &text);

    // Fans of the hwmon devices below root, except those named in skip.
    explicit SystemFans(const std::string &root = "/sys/class/hwmon", const std::string &config = std::string(),
                        const std::vector<std::string> &skip = {"nvidia", "amdgpu"});

    const std::vector<Fan> &fans() const { return m_fans; }
    // A changed configuration: names, fans shown from the start and hidden
    // ones anew; a fan seen turning stays seen.
    void applyConfig(const std::string &config);
    // Reads all fans, in rpm (NaN if unreadable); a fan seen turning
    // for the first time makes the result true. Same as readInputs()
    // and then update().
    bool read(std::vector<double> &rpm);
    // The fanN_input files, in the order of fans().
    std::vector<std::string> inputs() const;
    // Readings of inputs(), read elsewhere: marks the fans seen turning,
    // true if one shows for the first time.
    bool update(const std::vector<double> &rpm);

private:
    std::vector<Fan> m_fans;
};

// The temperatures of the same chips (the board's Super I/O, NVMe drives
// optionally), for charts next to the fans. Super I/O chips have inputs
// that nothing is connected to; they read nonsense such as -1 or 6 °C.
// A sensor shows if its first reading lies between kMinPlausible and
// kMaxPlausible °C, or if the configuration shows it ("….show = always");
// "….show = hide" hides it, as for fans.
class SystemTemps
{
public:
    static constexpr double kMinPlausible = 10, kMaxPlausible = 120;
    // Chips (the CPU's PECI reading beside GPU and CPU package), the board
    // (the Super I/O's other inputs) and drives (NVMe, drivetemp); by
    // name and label, "temp.<chip>.<channel>.group = board" overrides.
    enum class Group { Chips, Board, Drives };
    struct Sensor
    {
        std::string chip, channel, name, input;
        bool configured = false, hidden = false;
        bool visible = false;   // decided at the first read
        Group group = Group::Board;
    };
    // Sensors of the hwmon devices below root, except those named in skip
    // (the GPU and the CPU's cores have their own charts).
    explicit SystemTemps(const std::string &root = "/sys/class/hwmon", const std::string &config = std::string(),
                         const std::vector<std::string> &skip = {"nvidia", "amdgpu", "coretemp", "k10temp",
                                                                 "zenpower"});
    const std::vector<Sensor> &sensors() const { return m_sensors; }
    // In °C, NaN if unreadable; the first call decides which show.
    // Same as reading inputs() and then update().
    void read(std::vector<double> &celsius);
    // The tempN_input files, in the order of sensors(); in m°C.
    std::vector<std::string> inputs() const;
    // Readings of inputs() in °C, read elsewhere; the first call decides
    // which show.
    void update(const std::vector<double> &celsius);

private:
    std::vector<Sensor> m_sensors;
    bool m_decided = false;
};
