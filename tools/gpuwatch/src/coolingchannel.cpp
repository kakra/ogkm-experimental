// SPDX-License-Identifier: MIT
#include "coolingchannel.h"

#include "cpuchannel.h"
#include "fanchannel.h"
#include "gpuchannel.h"
#include "seriesstore.h"

CoolingChannel::Part::Part()
    : rise(std::make_unique<SeriesStore>())
    , resistance(std::make_unique<SeriesStore>())
{
}

CoolingChannel::Part::~Part() = default;

void CoolingChannel::Part::add(int64_t now, int64_t interval, double temp, double intake, double power,
                               double limit)
{
    const ThermalResistance::Result r = calc.add(now, temp, intake, power, limit);
    rise->add(now, r.rise, interval);
    resistance->add(now, r.resistance, interval);
}

CoolingChannel::CoolingChannel() = default;
CoolingChannel::~CoolingChannel() = default;

void CoolingChannel::setIntake(int sensor)
{
    if (sensor == m_intake)
        return;
    m_intake = sensor;
    m_cpu.calc.reset();
    for (auto &g : m_gpus)
        g->calc.reset();
}

void CoolingChannel::addGpu()
{
    m_gpus.push_back(std::make_unique<Part>());
}

void CoolingChannel::sample(int64_t now, int64_t interval, const CpuChannel &cpu, const FanChannel &fans,
                            const std::vector<std::unique_ptr<GpuChannel>> &gpus)
{
    const auto &celsius = fans.celsius();
    const double intake = m_intake >= 0 && size_t(m_intake) < celsius.size() ? celsius[size_t(m_intake)] : NAN;
    m_cpu.add(now, interval, cpu.last().packageTemp, intake, cpu.last().power, cpu.sensors().longTermLimit());
    for (size_t i = 0; i < m_gpus.size() && i < gpus.size(); ++i) {
        const GpuChannel &g = *gpus[i];
        m_gpus[i]->add(now, interval, g.value(GpuQuantity::Temp), intake, g.value(GpuQuantity::Power),
                       g.value(GpuQuantity::PowerCap));
    }
}
