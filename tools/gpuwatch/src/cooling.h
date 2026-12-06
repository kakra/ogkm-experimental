// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "systemfans.h"

// The intake air sensor of the cooling figures (experimental): a board
// temperature that the temperature rises of CPU and GPU are measured
// against, named in gpuwatch-sensors.conf as "<chip>.<channel>":
//
//     cooling.intake = nct6798.temp4
//
// Which input sits in the intake air depends on the board and the case,
// so it is never guessed: without the key the figures are off.
namespace cooling {

extern const char kIntakeKey[];     // "cooling.intake"

// The key's value in the configuration's text, empty without it.
std::string intakeKey(const std::string &config);
// "<chip>.<channel>" of a sensor, as the key names it.
std::string sensorKey(const SystemTemps::Sensor &sensor);
// The index of the sensor the key names, -1 for none.
int findSensor(const std::vector<SystemTemps::Sensor> &sensors, const std::string &key);
// The sensors in the order to offer them: those with a plausible reading
// first (board, then chips, then drives), the others after them; each
// group in the sensors' own order. celsius in the order of sensors.
std::vector<size_t> intakeChoices(const std::vector<SystemTemps::Sensor> &sensors,
                                  const std::vector<double> &celsius);

} // namespace cooling
