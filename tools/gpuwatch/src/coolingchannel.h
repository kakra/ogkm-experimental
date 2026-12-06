// SPDX-License-Identifier: MIT
#pragma once

#include "thermalresistance.h"

#include <cstdint>
#include <memory>
#include <vector>

class CpuChannel;
class FanChannel;
class GpuChannel;
class SeriesStore;

// The cooling figures (experimental) as gpuwatch records them: the
// temperature rise over the intake air and the thermal resistance (see
// ThermalResistance) of the CPU package and of each GPU, in K and K/W.
// Without an intake sensor every sample is a gap.
class CoolingChannel
{
public:
    CoolingChannel();
    ~CoolingChannel();
    CoolingChannel(const CoolingChannel &) = delete;
    CoolingChannel &operator=(const CoolingChannel &) = delete;

    // The intake sensor, an index into the FanChannel's temperatures; -1
    // turns the figures off. Another one starts the windows anew.
    void setIntake(int sensor);
    int intake() const { return m_intake; }
    // A GPU recorded from now on, after those before it.
    void addGpu();

    // Called after the CPU, the fans and the GPUs sampled at now_ns, the
    // GPUs in the order they were added; interval_ns as for
    // SeriesStore::add().
    void sample(int64_t now_ns, int64_t interval_ns, const CpuChannel &cpu, const FanChannel &fans,
                const std::vector<std::unique_ptr<GpuChannel>> &gpus);

    SeriesStore *cpuRise() const { return m_cpu.rise.get(); }
    SeriesStore *cpuResistance() const { return m_cpu.resistance.get(); }
    SeriesStore *gpuRise(size_t gpu) const { return m_gpus[gpu]->rise.get(); }
    SeriesStore *gpuResistance(size_t gpu) const { return m_gpus[gpu]->resistance.get(); }

private:
    struct Part
    {
        Part();
        ~Part();
        ThermalResistance calc;
        std::unique_ptr<SeriesStore> rise, resistance;
        void add(int64_t now, int64_t interval, double temp, double intake, double power, double limit);
    };
    int m_intake = -1;
    Part m_cpu;
    std::vector<std::unique_ptr<Part>> m_gpus;
};
