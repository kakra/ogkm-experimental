// SPDX-License-Identifier: MIT
#include "nvml.h"

#include <dlfcn.h>
#include <time.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

namespace {

// The few NVML types and constants used here, as in nvml.h of the driver.
using nvmlReturn_t = int;
using nvmlDevice_t = void *;
constexpr nvmlReturn_t NVML_SUCCESS = 0;
constexpr nvmlReturn_t NVML_ERROR_NOT_FOUND = 6;
constexpr nvmlReturn_t NVML_ERROR_INSUFFICIENT_SIZE = 7;
constexpr int NVML_PCIE_UTIL_TX_BYTES = 0;
constexpr int NVML_PCIE_UTIL_RX_BYTES = 1;
constexpr unsigned NVML_FI_DEV_PCIE_COUNT_TX_BYTES = 197;
constexpr unsigned NVML_FI_DEV_PCIE_COUNT_RX_BYTES = 198;
constexpr int NVML_VALUE_TYPE_UNSIGNED_INT = 1;
constexpr int NVML_PSTATE_UNKNOWN = 32;

union nvmlValue_t
{
    double dVal;
    int siVal;
    unsigned int uiVal;
    unsigned long ulVal;
    unsigned long long ullVal;
    signed long long sllVal;
    unsigned short usVal;
};

struct nvmlFieldValue_t
{
    unsigned int fieldId;
    unsigned int scopeId;
    long long timestamp;
    long long latencyUsec;
    int valueType;
    nvmlReturn_t nvmlReturn;
    nvmlValue_t value;
};

struct nvmlSample_t
{
    unsigned long long timeStamp;   // CPU time, µs
    nvmlValue_t sampleValue;
};

// nvmlSamplingType_t of the video engines, in NvmlEngine bit order.
constexpr int kEngineSamplingTypes[] = {3, 4, 8, 9};   // ENC, DEC, JPG, OFA

struct nvmlProcessUtilizationSample_t
{
    unsigned int pid;
    unsigned long long timeStamp;   // CPU time, µs
    unsigned int smUtil, memUtil, encUtil, decUtil;
};

struct nvmlProcessUtilizationInfo_v1_t
{
    unsigned long long timeStamp;
    unsigned int pid;
    unsigned int smUtil, memUtil, encUtil, decUtil, jpgUtil, ofaUtil;
};

struct nvmlProcessesUtilizationInfo_v1_t
{
    unsigned int version;
    unsigned int processSamplesCount;
    unsigned long long lastSeenTimeStamp;
    nvmlProcessUtilizationInfo_v1_t *procUtilArray;
};

// NVML_STRUCT_VERSION(ProcessesUtilizationInfo, 1)
constexpr unsigned int kProcessesUtilizationInfoV1 = unsigned(sizeof(nvmlProcessesUtilizationInfo_v1_t)) | 1u << 24;

int64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000000 + ts.tv_nsec;
}

} // namespace

struct Nvml::Api
{
    nvmlReturn_t (*init)();
    nvmlReturn_t (*shutdown)();
    const char *(*errorString)(nvmlReturn_t);
    nvmlReturn_t (*handleByPciBusId)(const char *, nvmlDevice_t *);
    nvmlReturn_t (*clocksEventReasons)(nvmlDevice_t, unsigned long long *);
    nvmlReturn_t (*performanceState)(nvmlDevice_t, int *);
    nvmlReturn_t (*pcieThroughput)(nvmlDevice_t, int, unsigned int *);
    nvmlReturn_t (*numFans)(nvmlDevice_t, unsigned int *);
    nvmlReturn_t (*fanSpeed)(nvmlDevice_t, unsigned int, unsigned int *);
    nvmlReturn_t (*pcieReplayCounter)(nvmlDevice_t, unsigned int *);
    nvmlReturn_t (*fieldValues)(nvmlDevice_t, int, nvmlFieldValue_t *);
    nvmlReturn_t (*name)(nvmlDevice_t, char *, unsigned int);
    // The video engines' utilization, each (device, %, sampling period µs).
    nvmlReturn_t (*encoderUtilization)(nvmlDevice_t, unsigned int *, unsigned int *);
    nvmlReturn_t (*decoderUtilization)(nvmlDevice_t, unsigned int *, unsigned int *);
    nvmlReturn_t (*jpgUtilization)(nvmlDevice_t, unsigned int *, unsigned int *);
    nvmlReturn_t (*ofaUtilization)(nvmlDevice_t, unsigned int *, unsigned int *);
    nvmlReturn_t (*processesUtilizationInfo)(nvmlDevice_t, nvmlProcessesUtilizationInfo_v1_t *);
    nvmlReturn_t (*samples)(nvmlDevice_t, int, unsigned long long, int *, unsigned int *, nvmlSample_t *);
    nvmlReturn_t (*processUtilization)(nvmlDevice_t, nvmlProcessUtilizationSample_t *, unsigned int *,
                                       unsigned long long);
};

double counterRate(uint32_t previous, uint32_t current, double dt_s)
{
    if (!(dt_s > 0))
        return std::nan("");
    // Unsigned subtraction counts across one wrap of the 32-bit counter.
    return double(uint32_t(current - previous)) / dt_s;
}

ReasonGroup reasonGroup(uint64_t bit)
{
    switch (bit) {
    case NvmlReason::SwPowerCap:
    case NvmlReason::HwPowerBrake:
    case NvmlReason::BoardLimit:
        return ReasonGroup::Power;
    case NvmlReason::SwThermal:
    case NvmlReason::HwThermal:
        return ReasonGroup::Thermal;
    case NvmlReason::HwSlowdown:
        return ReasonGroup::Hardware;
    default:
        return ReasonGroup::Routine;
    }
}

int reasonRank(uint64_t bit)
{
    static const uint64_t order[] = {
        NvmlReason::GpuIdle,     NvmlReason::ApplicationsClocks, NvmlReason::SyncBoost,
        NvmlReason::DisplayClocks, NvmlReason::Reliability,      NvmlReason::BoardLimit,
        NvmlReason::SwPowerCap,  NvmlReason::HwPowerBrake,       NvmlReason::SwThermal,
        NvmlReason::HwThermal,   NvmlReason::HwSlowdown,
    };
    for (size_t i = 0; i < std::size(order); ++i) {
        if (order[i] == bit)
            return int(i);
    }
    return 0;
}

Nvml::~Nvml()
{
    close();
}

std::string Nvml::text(int result) const
{
    return std::string(m_api && m_api->errorString ? m_api->errorString(result) : "error ")
           + " (" + std::to_string(result) + ")";
}

bool Nvml::load(std::string &error, const char *library)
{
    close();
    m_lib = dlopen(library, RTLD_NOW | RTLD_LOCAL);
    if (!m_lib) {
        const char *e = dlerror();
        error = e ? e : "dlopen failed";
        return false;
    }
    auto sym = [this](const char *name) { return dlsym(m_lib, name); };
    m_api = new Api{};
    m_api->init = reinterpret_cast<decltype(Api::init)>(sym("nvmlInit_v2"));
    m_api->shutdown = reinterpret_cast<decltype(Api::shutdown)>(sym("nvmlShutdown"));
    m_api->errorString = reinterpret_cast<decltype(Api::errorString)>(sym("nvmlErrorString"));
    m_api->handleByPciBusId =
        reinterpret_cast<decltype(Api::handleByPciBusId)>(sym("nvmlDeviceGetHandleByPciBusId_v2"));
    m_api->clocksEventReasons = reinterpret_cast<decltype(Api::clocksEventReasons)>(
        sym("nvmlDeviceGetCurrentClocksEventReasons"));
    if (!m_api->clocksEventReasons)
        m_api->clocksEventReasons = reinterpret_cast<decltype(Api::clocksEventReasons)>(
            sym("nvmlDeviceGetCurrentClocksThrottleReasons"));
    m_api->performanceState =
        reinterpret_cast<decltype(Api::performanceState)>(sym("nvmlDeviceGetPerformanceState"));
    m_api->pcieThroughput =
        reinterpret_cast<decltype(Api::pcieThroughput)>(sym("nvmlDeviceGetPcieThroughput"));
    m_api->numFans = reinterpret_cast<decltype(Api::numFans)>(sym("nvmlDeviceGetNumFans"));
    m_api->fanSpeed = reinterpret_cast<decltype(Api::fanSpeed)>(sym("nvmlDeviceGetFanSpeed_v2"));
    m_api->pcieReplayCounter =
        reinterpret_cast<decltype(Api::pcieReplayCounter)>(sym("nvmlDeviceGetPcieReplayCounter"));
    m_api->fieldValues =
        reinterpret_cast<decltype(Api::fieldValues)>(sym("nvmlDeviceGetFieldValues"));
    m_api->name = reinterpret_cast<decltype(Api::name)>(sym("nvmlDeviceGetName"));
    m_api->encoderUtilization =
        reinterpret_cast<decltype(Api::encoderUtilization)>(sym("nvmlDeviceGetEncoderUtilization"));
    m_api->decoderUtilization =
        reinterpret_cast<decltype(Api::decoderUtilization)>(sym("nvmlDeviceGetDecoderUtilization"));
    m_api->jpgUtilization = reinterpret_cast<decltype(Api::jpgUtilization)>(sym("nvmlDeviceGetJpgUtilization"));
    m_api->ofaUtilization = reinterpret_cast<decltype(Api::ofaUtilization)>(sym("nvmlDeviceGetOfaUtilization"));
    m_api->processesUtilizationInfo = reinterpret_cast<decltype(Api::processesUtilizationInfo)>(
        sym("nvmlDeviceGetProcessesUtilizationInfo"));
    m_api->samples = reinterpret_cast<decltype(Api::samples)>(sym("nvmlDeviceGetSamples"));
    m_api->processUtilization =
        reinterpret_cast<decltype(Api::processUtilization)>(sym("nvmlDeviceGetProcessUtilization"));

    if (!m_api->init || !m_api->shutdown || !m_api->handleByPciBusId) {
        error = "NVML lacks nvmlInit_v2, nvmlShutdown or nvmlDeviceGetHandleByPciBusId_v2";
        close();
        return false;
    }
    if (nvmlReturn_t r = m_api->init(); r != NVML_SUCCESS) {
        error = "nvmlInit: " + text(r);
        close();
        return false;
    }
    m_initialized = true;
    return true;
}

int Nvml::addDevice(const std::string &pciAddress, std::string &error)
{
    if (!m_initialized) {
        error = "NVML is not loaded";
        return -1;
    }
    nvmlDevice_t handle = nullptr;
    if (nvmlReturn_t r = m_api->handleByPciBusId(pciAddress.c_str(), &handle);
        r != NVML_SUCCESS || !handle) {
        error = "no NVML device at " + pciAddress + ": " + text(r);
        return -1;
    }
    Device d;
    d.handle = handle;
    d.pci = pciAddress;
    if (m_api->name) {
        char name[96] = {};     // NVML_DEVICE_NAME_V2_BUFFER_SIZE
        if (m_api->name(handle, name, sizeof(name)) == NVML_SUCCESS)
            d.name = name;
    }

    // Try each query once, so read() only calls what works.
    auto check = [&](const char *what, bool present, nvmlReturn_t r) {
        d.report.push_back(std::string(what) + ": "
                           + (!present ? std::string("missing") : r == NVML_SUCCESS ? "OK" : text(r)));
        return present && r == NVML_SUCCESS;
    };
    unsigned long long reasons = 0;
    d.reasons = check("clock event reasons", m_api->clocksEventReasons != nullptr,
                      m_api->clocksEventReasons ? m_api->clocksEventReasons(handle, &reasons) : 0);
    int pstate = 0;
    d.pstate = check("performance state", m_api->performanceState != nullptr,
                     m_api->performanceState ? m_api->performanceState(handle, &pstate) : 0);
    unsigned int n = 0;
    if (check("fan count", m_api->numFans != nullptr, m_api->numFans ? m_api->numFans(handle, &n) : 0)
        && m_api->fanSpeed) {
        unsigned int speed = 0;
        if (check("fan speed", true, m_api->fanSpeed(handle, 0, &speed)))
            d.fans = int(n);
    }
    unsigned int replay = 0;
    d.replay = check("PCIe replay counter", m_api->pcieReplayCounter != nullptr,
                     m_api->pcieReplayCounter ? m_api->pcieReplayCounter(handle, &replay) : 0);
    if (m_api->fieldValues) {
        nvmlFieldValue_t f[2] = {};
        f[0].fieldId = NVML_FI_DEV_PCIE_COUNT_TX_BYTES;
        f[1].fieldId = NVML_FI_DEV_PCIE_COUNT_RX_BYTES;
        nvmlReturn_t r = m_api->fieldValues(handle, 2, f);
        if (r == NVML_SUCCESS)
            r = f[0].nvmlReturn != NVML_SUCCESS ? f[0].nvmlReturn : f[1].nvmlReturn;
        d.pcieCounters = check("PCIe byte counters", true, r)
                         && f[0].valueType == NVML_VALUE_TYPE_UNSIGNED_INT
                         && f[1].valueType == NVML_VALUE_TYPE_UNSIGNED_INT;
    } else {
        check("PCIe byte counters", false, 0);
    }
    if (!d.pcieCounters && m_api->pcieThroughput) {
        unsigned int kb = 0;
        d.pcieThroughput =
            check("PCIe throughput", true, m_api->pcieThroughput(handle, NVML_PCIE_UTIL_TX_BYTES, &kb));
    }

    // The video engines, each on its own: a GPU may lack NVJPG or the OFA.
    const std::tuple<const char *, decltype(Api::encoderUtilization), unsigned> engines[] = {
        {"encoder utilization", m_api->encoderUtilization, NvmlEngine::Encoder},
        {"decoder utilization", m_api->decoderUtilization, NvmlEngine::Decoder},
        {"JPEG utilization", m_api->jpgUtilization, NvmlEngine::Jpeg},
        {"OFA utilization", m_api->ofaUtilization, NvmlEngine::Ofa},
    };
    for (const auto &[what, query, bit] : engines) {
        unsigned int percent = 0, period = 0;
        if (check(what, query != nullptr, query ? query(handle, &percent, &period) : 0))
            d.engines |= bit;
    }
    // The driver's own samples of the engines, where it keeps them: read
    // from now on, so the first reading has the samples since.
    for (int i = 0; i < 4; ++i) {
        if (!(d.engines & 1u << i) || !m_api->samples)
            continue;
        int type = 0;
        unsigned int count = 0;
        const nvmlReturn_t r = m_api->samples(handle, kEngineSamplingTypes[i], 0, &type, &count, nullptr);
        if (r != NVML_SUCCESS)
            continue;
        d.engineSamples[i] = true;
        if (count == 0)
            continue;
        std::vector<nvmlSample_t> samples(count);
        if (m_api->samples(handle, kEngineSamplingTypes[i], 0, &type, &count, samples.data()) != NVML_SUCCESS)
            continue;
        for (unsigned j = 0; j < std::min<size_t>(count, samples.size()); ++j)
            d.lastEngineSampleUs[i] = std::max(d.lastEngineSampleUs[i], samples[j].timeStamp);
    }
    if (d.engines) {
        const bool any = std::any_of(std::begin(d.engineSamples), std::end(d.engineSamples), [](bool b) { return b; });
        d.report.push_back(std::string("engine samples: ")
                           + (!m_api->samples ? "missing" : any ? "OK" : "none kept, the latest value is read"));
    }
    // The processes: the newer query has NVJPG and the OFA too. Neither
    // finding a sample is no error.
    std::vector<NvmlProcess> processes;
    if (m_api->processesUtilizationInfo) {
        d.processQuery = 2;
        nvmlProcessesUtilizationInfo_v1_t info = {kProcessesUtilizationInfoV1, 0, 0, nullptr};
        const nvmlReturn_t r = m_api->processesUtilizationInfo(handle, &info);
        if (!check("process utilization", true,
                   r == NVML_ERROR_INSUFFICIENT_SIZE || r == NVML_ERROR_NOT_FOUND ? NVML_SUCCESS : r))
            d.processQuery = 0;
    }
    if (d.processQuery == 0 && m_api->processUtilization) {
        d.processQuery = 1;
        unsigned int count = 0;
        const nvmlReturn_t r = m_api->processUtilization(handle, nullptr, &count, 0);
        if (!check("process utilization (old query)", true,
                   r == NVML_ERROR_INSUFFICIENT_SIZE || r == NVML_ERROR_NOT_FOUND ? NVML_SUCCESS : r))
            d.processQuery = 0;
    } else if (d.processQuery == 0 && !m_api->processesUtilizationInfo) {
        check("process utilization", false, 0);
    }
    m_devices.push_back(std::move(d));
    return int(m_devices.size()) - 1;
}

void Nvml::close()
{
    m_devices.clear();
    if (m_initialized)
        m_api->shutdown();
    m_initialized = false;
    delete m_api;
    m_api = nullptr;
    if (m_lib)
        dlclose(m_lib);
    m_lib = nullptr;
}

NvmlSample Nvml::read(int device, bool slow)
{
    NvmlSample s;
    s.t_ns = monotonicNs();
    if (device < 0 || device >= deviceCount())
        return s;
    Device &d = m_devices[size_t(device)];
    s.pci = d.pci;

    if (d.reasons) {
        unsigned long long reasons = 0;
        if (m_api->clocksEventReasons(d.handle, &reasons) == NVML_SUCCESS) {
            s.haveReasons = true;
            s.reasons = reasons;
        }
    }
    if (d.pstate) {
        int p = NVML_PSTATE_UNKNOWN;
        if (m_api->performanceState(d.handle, &p) == NVML_SUCCESS && p >= 0 && p < 16)
            s.pstate = p;
    }

    if (d.pcieCounters) {
        // Cumulative 32-bit byte counters: cheap, and nothing between two
        // readings is lost. They wrap after 4 GiB, so the reader has to
        // come by more often than that at full link speed.
        nvmlFieldValue_t f[2] = {};
        f[0].fieldId = NVML_FI_DEV_PCIE_COUNT_TX_BYTES;
        f[1].fieldId = NVML_FI_DEV_PCIE_COUNT_RX_BYTES;
        const int64_t now = monotonicNs();
        if (m_api->fieldValues(d.handle, 2, f) == NVML_SUCCESS && f[0].nvmlReturn == NVML_SUCCESS
            && f[1].nvmlReturn == NVML_SUCCESS) {
            if (d.haveLastCounters) {
                const double dt = double(now - d.lastCounterNs) / 1e9;
                s.txBytesPerSec = counterRate(d.lastTx, f[0].value.uiVal, dt);
                s.rxBytesPerSec = counterRate(d.lastRx, f[1].value.uiVal, dt);
            }
            d.lastTx = f[0].value.uiVal;
            d.lastRx = f[1].value.uiVal;
            d.lastCounterNs = now;
            d.haveLastCounters = true;
        } else {
            d.haveLastCounters = false;
        }
    } else if (d.pcieThroughput && slow) {
        // Sampled over about 20 ms per direction, in KB/s.
        unsigned int tx = 0, rx = 0;
        if (m_api->pcieThroughput(d.handle, NVML_PCIE_UTIL_TX_BYTES, &tx) == NVML_SUCCESS)
            s.txBytesPerSec = tx * 1024.0;
        if (m_api->pcieThroughput(d.handle, NVML_PCIE_UTIL_RX_BYTES, &rx) == NVML_SUCCESS)
            s.rxBytesPerSec = rx * 1024.0;
    }

    // The engines' utilization: the mean of the driver's samples since the
    // last reading (every 200 ms on the RTX 3080 Ti), so none is lost or
    // counted twice, as happened when only the latest one was read every
    // 250 ms; else that latest one.
    const std::tuple<unsigned, decltype(Api::encoderUtilization), double *> engines[] = {
        {NvmlEngine::Encoder, m_api->encoderUtilization, &s.encoderPercent},
        {NvmlEngine::Decoder, m_api->decoderUtilization, &s.decoderPercent},
        {NvmlEngine::Jpeg, m_api->jpgUtilization, &s.jpegPercent},
        {NvmlEngine::Ofa, m_api->ofaUtilization, &s.ofaPercent},
    };
    for (int i = 0; i < 4; ++i) {
        const auto &[bit, query, out] = engines[i];
        if (!(d.engines & bit))
            continue;
        if (d.engineSamples[i] && readEngineSamples(d, i, *out))
            continue;
        unsigned int percent = 0, period = 0;
        if (query(d.handle, &percent, &period) == NVML_SUCCESS)
            *out = double(percent);
    }

    // The processes every call: NVML gives a process's share over the
    // time since the last reading in whole percent, so over a second a
    // process that uses an engine a little rounds to 0 (Chrome playing a
    // video: 0 in 20 of 20 readings a second apart, 1 in 32 of 79 a
    // quarter second apart).
    if (d.processQuery)
        s.haveProcesses = readProcesses(d, s.processes);

    if (slow) {
        for (int i = 0; i < d.fans; ++i) {
            unsigned int speed = 0;
            s.fanPercent.push_back(m_api->fanSpeed(d.handle, unsigned(i), &speed) == NVML_SUCCESS
                                       ? double(speed)
                                       : std::nan(""));
        }
        if (d.replay) {
            unsigned int replay = 0;
            if (m_api->pcieReplayCounter(d.handle, &replay) == NVML_SUCCESS)
                s.replayCounter = replay;
        }
    }
    return s;
}

bool Nvml::readProcesses(Device &d, std::vector<NvmlProcess> &out)
{
    // The samples since the last reading, one per process that used the
    // GPU in it. The count NVML asks for can be far above what it then
    // writes, so the buffer only grows when it is too small.
    std::vector<NvmlProcess> found;
    unsigned long long latest = d.lastProcessUs;
    nvmlReturn_t r = NVML_ERROR_INSUFFICIENT_SIZE;
    unsigned int size = 64;
    for (int attempt = 0; attempt < 3 && r == NVML_ERROR_INSUFFICIENT_SIZE; ++attempt) {
        found.clear();
        if (d.processQuery == 2) {
            std::vector<nvmlProcessUtilizationInfo_v1_t> samples(size);
            nvmlProcessesUtilizationInfo_v1_t info = {kProcessesUtilizationInfoV1, size, d.lastProcessUs,
                                                      samples.data()};
            r = m_api->processesUtilizationInfo(d.handle, &info);
            if (r == NVML_SUCCESS) {
                for (unsigned i = 0; i < std::min(info.processSamplesCount, size); ++i) {
                    const auto &p = samples[i];
                    found.push_back({p.pid, p.smUtil, p.memUtil, p.encUtil, p.decUtil, p.jpgUtil, p.ofaUtil, {}});
                    latest = std::max(latest, p.timeStamp);
                }
            }
            size = std::max(size * 2, info.processSamplesCount);
        } else {
            std::vector<nvmlProcessUtilizationSample_t> samples(size);
            unsigned int count = size;
            r = m_api->processUtilization(d.handle, samples.data(), &count, d.lastProcessUs);
            if (r == NVML_SUCCESS) {
                for (unsigned i = 0; i < std::min(count, size); ++i) {
                    const auto &p = samples[i];
                    found.push_back({p.pid, p.smUtil, p.memUtil, p.encUtil, p.decUtil, 0, 0, {}});
                    latest = std::max(latest, p.timeStamp);
                }
            }
            size = std::max(size * 2, count);
        }
    }
    if (r == NVML_ERROR_NOT_FOUND) {
        out.clear();    // no process used the GPU since
        return true;
    }
    if (r != NVML_SUCCESS)
        return false;
    d.lastProcessUs = latest;
    // One entry per process, the highest of its samples.
    std::sort(found.begin(), found.end(), [](const NvmlProcess &a, const NvmlProcess &b) { return a.pid < b.pid; });
    out.clear();
    for (const NvmlProcess &p : found) {
        if (!out.empty() && out.back().pid == p.pid) {
            NvmlProcess &q = out.back();
            q.sm = std::max(q.sm, p.sm);
            q.mem = std::max(q.mem, p.mem);
            q.encoder = std::max(q.encoder, p.encoder);
            q.decoder = std::max(q.decoder, p.decoder);
            q.jpeg = std::max(q.jpeg, p.jpeg);
            q.ofa = std::max(q.ofa, p.ofa);
        } else {
            out.push_back(p);
        }
    }
    return true;
}

bool Nvml::readEngineSamples(Device &d, int engine, double &out)
{
    // As many as the driver keeps (about 70 here); a long pause, such as
    // a suspend, only loses the oldest.
    nvmlSample_t samples[128];
    unsigned int count = 128;
    int type = 0;
    const nvmlReturn_t r = m_api->samples(d.handle, kEngineSamplingTypes[engine], d.lastEngineSampleUs[engine], &type,
                                          &count, samples);
    if (r != NVML_SUCCESS && r != NVML_ERROR_NOT_FOUND)
        return false;
    auto &window = d.engineWindow[engine];
    if (r == NVML_SUCCESS && type == NVML_VALUE_TYPE_UNSIGNED_INT) {
        for (unsigned i = 0; i < std::min(count, 128u); ++i) {
            if (samples[i].timeStamp <= d.lastEngineSampleUs[engine])
                continue;
            window.emplace_back(samples[i].timeStamp, samples[i].sampleValue.uiVal);
            d.lastEngineSampleUs[engine] = samples[i].timeStamp;
        }
    }
    // The mean of the last second of samples, a box filter: the driver's
    // samples of a steady load jump (a 4K AV1 video at 25 fps on NVDEC:
    // 4 5 0 4 0 4 4 0 5 …, a 0 in about every third), where 5 frames fall
    // in each of its 200 ms. A reading without a new sample keeps the
    // window; before the first, the latest value is read.
    while (!window.empty() && window.front().first + kEngineWindowUs <= d.lastEngineSampleUs[engine])
        window.pop_front();
    if (window.empty())
        return false;
    double sum = 0;
    for (const auto &sample : window)
        sum += sample.second;
    out = sum / double(window.size());
    return true;
}
