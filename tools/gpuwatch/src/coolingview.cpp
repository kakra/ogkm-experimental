// SPDX-License-Identifier: MIT
// The cooling figures (experimental) on the Temperature page: the
// temperature rise over the intake air and the thermal resistance of the
// GPU and the CPU package, as reference charts and a table of their own,
// shown while an intake sensor is chosen.
#include "gpuview.h"

#include "chartwidget.h"
#include "detailview.h"
#include "sensorcard.h"

int GpuView::coolingGpu() const
{
    const auto &gpus = m_recorder->gpus();
    for (size_t i = 0; i < gpus.size(); ++i) {
        if (gpus[i].get() == m_channel)
            return int(i);
    }
    return -1;
}

std::vector<DetailView::Series> GpuView::coolingSeries() const
{
    // GPU first, as on the Temperature card.
    const int gpu = hasGpu(GpuQuantity::Temp) ? coolingGpu() : -1;
    const bool cpu = m_recorder->cpu().sensors().hasTemperature();
    const auto &c = m_recorder->cooling();
    const QString group = coolingGroup();
    std::vector<DetailView::Series> rows;
    auto add = [&](const QString &name, const SeriesStore *store, const QString &unit, int decimals) {
        rows.push_back({name, store, unit, decimals, false, 1.0, group, trend::Direction::LowerBetter});
    };
    if (gpu >= 0)
        add(tr("GPU ΔT"), c.gpuRise(size_t(gpu)), tr("K"), 1);
    if (cpu)
        add(tr("CPU ΔT"), c.cpuRise(), tr("K"), 1);
    if (gpu >= 0)
        add(tr("GPU thermal resistance"), c.gpuResistance(size_t(gpu)), tr("K/W"), 3);
    if (cpu)
        add(tr("CPU thermal resistance"), c.cpuResistance(), tr("K/W"), 3);
    return rows;
}

void GpuView::addCoolingReferences(DetailView *temperature)
{
    const std::vector<DetailView::Series> rows = coolingSeries();
    if (!temperature || rows.empty())
        return;
    // Rows come as ΔT of each part, then R of each part.
    const size_t parts = rows.size() / 2;
    const bool gpu = rows.front().name == tr("GPU ΔT");
    auto ref = [&](const QString &label, size_t first, const QString &unit, const QString &tip) {
        auto *card = new SensorCard(label, QString(), gpu ? Category::GpuTemp : Category::CpuTemp, this);
        card->hide();
        for (size_t i = 0; i < parts; ++i) {
            const Category color = gpu && i == 0 ? Category::GpuTemp : Category::CpuTemp;
            card->chart()->addSeries({rows[first + i].store, color, ChartSeries::Kind::Gauge, false});
        }
        // From zero: below it only where a value is, then with a line at 0.
        card->chart()->setRange(0, 0, unit, true);
        m_coolingCards.push_back(card);
        temperature->addReference(label, card, {}, rows[first], tip, true);
    };
    ref(tr("ΔT"), 0, tr("K"),
        tr("The temperature over the intake air, T − T_intake, of the GPU and the CPU package. It needs no "
           "load; without one it shows the idle floor. A value below zero points to a wrong intake sensor."));
    ref(tr("Thermal resistance"), parts, tr("K/W"),
        tr("R = mean(ΔT) / mean(P) over the last 60 s, in K/W; lower cools better. Shown once the mean power "
           "of that minute reaches 20 % of its limit (CPU: PL1, GPU: power cap) and kept until it falls "
           "below 15 %, else a gap; none without a known limit. Fan curves and the heat capacity of cooler and loop shift it: it compares "
           "a setup with itself under similar load, not one cooler with another."));
    updateCoolingShown();
}

void GpuView::updateCoolingShown()
{
    const bool on = m_recorder->cooling().intake() >= 0;
    for (DetailView *d : m_details) {
        if (d->card()->title() != tr("Temperature"))
            continue;
        d->setReferenceShown(tr("ΔT"), on);
        d->setReferenceShown(tr("Thermal resistance"), on);
        d->setGroupShown(coolingGroup(), on);
    }
}

QString GpuView::coolingGroup() const
{
    return tr("Cooling");
}
