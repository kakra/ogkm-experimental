// SPDX-License-Identifier: MIT
#include "cooling.h"

#include <algorithm>
#include <cmath>

#include "configlines.h"

namespace cooling {

const char kIntakeKey[] = "cooling.intake";

std::string intakeKey(const std::string &config)
{
    return ConfigLines(config).value(kIntakeKey);
}

std::string sensorKey(const SystemTemps::Sensor &sensor)
{
    return sensor.chip + "." + sensor.channel;
}

int findSensor(const std::vector<SystemTemps::Sensor> &sensors, const std::string &key)
{
    for (size_t i = 0; i < sensors.size(); ++i) {
        if (!key.empty() && sensorKey(sensors[i]) == key)
            return int(i);
    }
    return -1;
}

std::vector<size_t> intakeChoices(const std::vector<SystemTemps::Sensor> &sensors, const std::vector<double> &celsius)
{
    auto rank = [&](size_t i) {
        const double c = i < celsius.size() ? celsius[i] : NAN;
        const bool plausible = c >= SystemTemps::kMinPlausible && c <= SystemTemps::kMaxPlausible;
        const SystemTemps::Group g = sensors[i].group;
        const int group = g == SystemTemps::Group::Board ? 0 : g == SystemTemps::Group::Chips ? 1 : 2;
        return plausible ? group : 3;
    };
    std::vector<size_t> order(sensors.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return rank(a) < rank(b); });
    return order;
}

} // namespace cooling
