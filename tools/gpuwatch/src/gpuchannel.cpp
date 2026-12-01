// SPDX-License-Identifier: MIT
#include "gpuchannel.h"

#include "amdgpu.h"
#include "intelgpu.h"
#include "seriesstore.h"

#include <cmath>

namespace {

int reasonIndex(uint64_t bit)
{
    for (int i = 0; i < kNvmlReasons; ++i) {
        if (bit == uint64_t(1) << i)
            return i;
    }
    return -1;
}

} // namespace

GpuChannel::GpuChannel(const GpuDevice &device, const std::string &sys)
    : m_device(device)
{
    std::string error;
    if (m_device.driver == "i915" || m_device.driver == "xe") {
        auto intel = std::make_unique<IntelGpu>();
        if (intel->open(m_device.card, m_device.driver, sys, m_device.integrated, error)) {
            m_powerProblem = intel->powerProblem();
            m_sensors = std::move(intel);
        }
    } else if (m_device.driver == "amdgpu") {
        auto amd = std::make_unique<AmdGpu>();
        if (m_device.hwmon.empty())
            error = "no hwmon device of amdgpu";
        else if (amd->open(m_device.hwmon, m_device.pciDir, error))
            m_sensors = std::move(amd);
    } else if (!m_device.hwmon.empty()) {
        auto hwmon = std::make_unique<HwmonGpu>();
        if (hwmon->open(m_device.hwmon, error))
            m_sensors = std::move(hwmon);
    } else {
        error = "no hwmon device of the ogkm series";
    }
    if (!m_sensors)
        m_problem = error;
    bind();
    m_pstateStore = std::make_unique<SeriesStore>();
    for (auto &store : m_reasonStores)
        store = std::make_unique<SeriesStore>();
    m_linkStore = std::make_unique<SeriesStore>();
}

GpuChannel::~GpuChannel() = default;

void GpuChannel::bind()
{
    static const std::vector<HwmonSensor> none;
    const auto &sensors = m_sensors ? m_sensors->sensors() : none;
    for (int q = 0; q < kGpuQuantities; ++q) {
        m_sensor[q] = findGpuSensor(sensors, GpuQuantity(q));
        m_value[q] = NAN;
        if (m_sensor[q] >= 0)
            m_stores[q] = std::make_unique<SeriesStore>();
    }
}

void GpuChannel::sample(int64_t now_ns, int64_t interval_ns)
{
    if (!m_sensors)
        return;
    m_sensors->read(m_raw);
    for (int q = 0; q < kGpuQuantities; ++q) {
        const int s = m_sensor[q];
        if (s < 0)
            continue;
        const double raw = size_t(s) < m_raw.size() ? m_raw[size_t(s)] : NAN;
        m_value[q] = raw * gpuQuantityInfo(GpuQuantity(q)).scale;
        m_stores[q]->add(now_ns, m_value[q], interval_ns);
    }
}

void GpuChannel::setNvml(NvmlStatus status, const std::string &info, int fans)
{
    m_nvmlStatus = status;
    m_nvmlInfo = info;
    if (status != NvmlStatus::Ok || m_rxStore)
        return;
    m_rxStore = std::make_unique<SeriesStore>();
    m_txStore = std::make_unique<SeriesStore>();
    for (int i = 0; i < fans; ++i)
        m_fanStores.push_back(std::make_unique<SeriesStore>());
}

void GpuChannel::addNvml(const NvmlSample &s, int64_t interval_ns)
{
    m_nvml = s;
    if (m_rxStore) {
        m_rxStore->add(s.t_ns, s.rxBytesPerSec / 1e6, interval_ns);
        m_txStore->add(s.t_ns, s.txBytesPerSec / 1e6, interval_ns);
    }
    if (!s.fanPercent.empty() && s.fanPercent.size() == m_fanStores.size()) {
        for (size_t i = 0; i < m_fanStores.size(); ++i)
            m_fanStores[i]->add(s.t_ns, s.fanPercent[i], 4 * interval_ns);
    }
    for (int i = 0; i < kNvmlReasons; ++i) {
        const bool on = s.haveReasons && (s.reasons & (uint64_t(1) << i)) != 0;
        if (s.haveReasons)
            m_reasonActivity[i].add(s.t_ns, on, interval_ns);
        m_reasonStores[i]->add(s.t_ns, s.haveReasons ? double(on) : NAN, interval_ns);
    }
    m_pstateStore->add(s.t_ns, s.pstate >= 0 ? double(s.pstate) : NAN, interval_ns);
}

SeriesStore *GpuChannel::reasonStore(uint64_t bit) const
{
    const int i = reasonIndex(bit);
    return i >= 0 ? m_reasonStores[i].get() : nullptr;
}

const Activity &GpuChannel::reasonActivity(uint64_t bit) const
{
    static const Activity none;
    const int i = reasonIndex(bit);
    return i >= 0 ? m_reasonActivity[i] : none;
}

void GpuChannel::sampleLink(int64_t now_ns, int64_t interval_ns)
{
    if (m_device.pciDir.empty())
        return;
    m_link = PciLink();
    m_hasLink = readPciLink(m_device.pciDir, m_link);
    m_linkStore->add(now_ns, m_hasLink ? m_link.gen * 100.0 + m_link.width : NAN, interval_ns);
}
