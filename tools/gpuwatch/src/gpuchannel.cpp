// SPDX-License-Identifier: MIT
#include "gpuchannel.h"

#include "amdgpu.h"
#include "intelgpu.h"
#include "seriesstore.h"

#include <algorithm>
#include <cmath>
#include <fstream>

#include <unistd.h>

namespace {

// A number in a sysfs file, NaN if unreadable.
double readNumber(const std::string &path)
{
    std::ifstream f(path);
    double v = NAN;
    if (!(f >> v))
        return NAN;
    return v;
}

int reasonIndex(uint64_t bit)
{
    for (int i = 0; i < kNvmlReasons; ++i) {
        if (bit == uint64_t(1) << i)
            return i;
    }
    return -1;
}

// The slot of an NvmlEngine bit in the channel's engine stores.
int engineIndex(unsigned engine)
{
    for (int i = 0; i < 4; ++i) {
        if (engine == 1u << i)
            return i;
    }
    return -1;
}

} // namespace

GpuChannel::GpuChannel(const GpuDevice &device, const std::string &sys, const std::string &proc)
    : m_device(device)
    , m_proc(proc)
{
    std::string error;
    if (m_device.driver == "i915" || m_device.driver == "xe") {
        auto intel = std::make_unique<IntelGpu>();
        if (intel->open(m_device.card, m_device.driver, sys, m_device.integrated, error, m_device.pci, proc)) {
            m_powerProblem = intel->powerProblem();
            m_sensors = std::move(intel);
        }
    } else if (m_device.driver == "amdgpu") {
        auto amd = std::make_unique<AmdGpu>();
        if (m_device.hwmon.empty())
            error = "no hwmon device of amdgpu";
        else if (amd->open(m_device.hwmon, m_device.pciDir, error, m_device.pci, proc))
            m_sensors = std::move(amd);
        // The fans' duty, pwm1 of 255, as NVML gives it in %.
        for (int n = 1; n <= 8 && m_sensors; ++n) {
            const std::string pwm = m_device.hwmon + "/pwm" + std::to_string(n);
            if (access(pwm.c_str(), R_OK) != 0)
                continue;
            Pwm p{pwm};
            if (const double max = readNumber(pwm + "_max"); max > 0)
                p.max = max;
            m_pwms.push_back(p);
            m_fanStores.push_back(std::make_unique<SeriesStore>());
        }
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
    // The driver's reasons, where NVML does not give them.
    if (m_nvmlStatus != NvmlStatus::Ok && m_sensors->reasonMask()) {
        uint64_t bits = 0;
        const bool have = m_sensors->reasons(bits);
        addReasons(now_ns, have, bits, interval_ns);
    }
    if (!m_pwms.empty()) {
        m_fanPercent.resize(m_pwms.size());
        for (size_t i = 0; i < m_pwms.size(); ++i) {
            m_fanPercent[i] = 100.0 * readNumber(m_pwms[i].path) / m_pwms[i].max;
            m_fanStores[i]->add(now_ns, m_fanPercent[i], interval_ns);
        }
    }
}

void GpuChannel::setNvml(NvmlStatus status, const std::string &info, int fans, unsigned engines)
{
    m_nvmlStatus = status;
    m_nvmlInfo = info;
    if (status != NvmlStatus::Ok || m_rxStore)
        return;
    m_rxStore = std::make_unique<SeriesStore>();
    m_txStore = std::make_unique<SeriesStore>();
    for (int i = 0; i < fans; ++i)
        m_fanStores.push_back(std::make_unique<SeriesStore>());
    m_nvmlEngines = engines;
    for (int i = 0; i < 4; ++i) {
        if (engines & 1u << i)
            m_engineStores[i] = std::make_unique<SeriesStore>();
    }
}

SeriesStore *GpuChannel::engineStore(unsigned engine) const
{
    const int i = engineIndex(engine);
    return i >= 0 ? m_engineStores[i].get() : nullptr;
}

void GpuChannel::addNvml(const NvmlSample &s, int64_t interval_ns)
{
    m_nvml = s;
    if (m_rxStore) {
        m_rxStore->add(s.t_ns, s.rxBytesPerSec / 1e6, interval_ns);
        m_txStore->add(s.t_ns, s.txBytesPerSec / 1e6, interval_ns);
    }
    if (!s.fanPercent.empty() && s.fanPercent.size() == m_fanStores.size()) {
        m_fanPercent = s.fanPercent;
        for (size_t i = 0; i < m_fanStores.size(); ++i)
            m_fanStores[i]->add(s.t_ns, s.fanPercent[i], 4 * interval_ns);
    }
    addReasons(s.t_ns, s.haveReasons, s.reasons, interval_ns);
    m_pstateStore->add(s.t_ns, s.pstate >= 0 ? double(s.pstate) : NAN, interval_ns);
    const double engines[] = {s.encoderPercent, s.decoderPercent, s.jpegPercent, s.ofaPercent};
    for (int i = 0; i < 4; ++i) {
        if (m_engineStores[i])
            m_engineStores[i]->add(s.t_ns, engines[i], interval_ns);
    }
    if (s.haveProcesses)
        rankVideoProcesses(s.processes, s.t_ns);
    // Smoothed at the rate of the engines' series.
    m_videoRanking.advance(s.t_ns);
}

void GpuChannel::rankVideoProcesses(std::vector<NvmlProcess> processes, int64_t now_ns)
{
    // The names of those the ranking may take; a listed process whose
    // comm is gone has ended.
    const auto &rows = m_videoRanking.rows();
    for (NvmlProcess &p : processes) {
        const bool listed = std::any_of(rows.begin(), rows.end(), [&](const auto &r) { return r.pid == p.pid; });
        if (listed || p.decoder || p.encoder || p.jpeg || p.ofa) {
            std::ifstream f(m_proc + '/' + std::to_string(p.pid) + "/comm");
            std::getline(f, p.name);
        }
    }
    m_videoRanking.update(now_ns, processes);
    std::vector<unsigned> ended;
    for (const auto &r : m_videoRanking.rows()) {
        if (access((m_proc + '/' + std::to_string(r.pid)).c_str(), F_OK) != 0)
            ended.push_back(r.pid);
    }
    for (unsigned pid : ended)
        m_videoRanking.drop(pid);
}

double GpuChannel::clockShare() const
{
    const double max = value(GpuQuantity::ClockMax);
    return max > 0 ? value(GpuQuantity::Clock) / max : NAN;
}

bool GpuChannel::clockLimited() const
{
    using namespace NvmlReason;
    return (m_reasonsNow & (SwPowerCap | HwSlowdown | SwThermal | HwThermal | HwPowerBrake | BoardLimit | Reliability))
           != 0;
}

bool GpuChannel::clockLimitedBy(ReasonGroup group) const
{
    for (int i = 0; i < kNvmlReasons; ++i) {
        const uint64_t bit = uint64_t(1) << i;
        if ((m_reasonsNow & bit) && reasonGroup(bit) == group)
            return true;
    }
    return false;
}

void GpuChannel::addReasons(int64_t t_ns, bool have, uint64_t bits, int64_t interval_ns)
{
    m_reasonsNow = have ? bits : 0;
    for (int i = 0; i < kNvmlReasons; ++i) {
        const bool on = have && (bits & (uint64_t(1) << i)) != 0;
        if (have)
            m_reasonActivity[i].add(t_ns, on, interval_ns);
        m_reasonStores[i]->add(t_ns, have ? double(on) : NAN, interval_ns);
    }
}

uint64_t GpuChannel::reasonMask() const
{
    if (m_nvmlStatus == NvmlStatus::Ok)
        return (uint64_t(1) << kNvmlReasons) - 1;
    return m_sensors ? m_sensors->reasonMask() : 0;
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

void GpuChannel::openVidmem(const std::string &procDir)
{
    if (!m_device.pci.empty())
        m_vidmem.open(procDir + "/gpus/" + m_device.pci);
}

void GpuChannel::sampleLink(int64_t now_ns, int64_t interval_ns)
{
    if (m_device.pciDir.empty())
        return;
    m_link = PciLink();
    m_hasLink = readPciLink(m_device.pciDir, m_link);
    m_linkStore->add(now_ns, m_hasLink ? m_link.gen * 100.0 + m_link.width : NAN, interval_ns);
}
