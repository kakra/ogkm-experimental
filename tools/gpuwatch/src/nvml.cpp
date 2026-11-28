// SPDX-License-Identifier: MIT
#include "nvml.h"

#include <dlfcn.h>
#include <time.h>

#include <cmath>

namespace {

// The few NVML types and constants used here, as in nvml.h of the driver.
using nvmlReturn_t = int;
using nvmlDevice_t = void *;
constexpr nvmlReturn_t NVML_SUCCESS = 0;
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
};

double counterRate(uint32_t previous, uint32_t current, double dt_s)
{
    if (!(dt_s > 0))
        return std::nan("");
    // Unsigned subtraction counts across one wrap of the 32-bit counter.
    return double(uint32_t(current - previous)) / dt_s;
}

Nvml::~Nvml()
{
    close();
}

bool Nvml::open(const std::string &pciAddress, std::string &error, const char *library)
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

    if (!m_api->init || !m_api->shutdown || !m_api->handleByPciBusId) {
        error = "NVML lacks nvmlInit_v2, nvmlShutdown or nvmlDeviceGetHandleByPciBusId_v2";
        close();
        return false;
    }
    auto text = [this](nvmlReturn_t r) {
        return std::string(m_api->errorString ? m_api->errorString(r) : "error ")
               + " (" + std::to_string(r) + ")";
    };
    if (nvmlReturn_t r = m_api->init(); r != NVML_SUCCESS) {
        error = "nvmlInit: " + text(r);
        close();
        return false;
    }
    m_initialized = true;
    nvmlDevice_t device = nullptr;
    if (nvmlReturn_t r = m_api->handleByPciBusId(pciAddress.c_str(), &device);
        r != NVML_SUCCESS || !device) {
        error = "no NVML device at " + pciAddress + ": " + text(r);
        close();
        return false;
    }
    m_device = device;
    if (m_api->name) {
        char name[96] = {};     // NVML_DEVICE_NAME_V2_BUFFER_SIZE
        if (m_api->name(m_device, name, sizeof(name)) == NVML_SUCCESS)
            m_name = name;
    }

    // Try each query once, so read() only calls what works.
    auto check = [&](const char *what, bool present, nvmlReturn_t r) {
        m_report.push_back(std::string(what) + ": "
                           + (!present ? std::string("missing") : r == NVML_SUCCESS ? "OK" : text(r)));
        return present && r == NVML_SUCCESS;
    };
    unsigned long long reasons = 0;
    if (!check("clock event reasons", m_api->clocksEventReasons != nullptr,
               m_api->clocksEventReasons ? m_api->clocksEventReasons(m_device, &reasons) : 0))
        m_api->clocksEventReasons = nullptr;
    int pstate = 0;
    if (!check("performance state", m_api->performanceState != nullptr,
               m_api->performanceState ? m_api->performanceState(m_device, &pstate) : 0))
        m_api->performanceState = nullptr;
    unsigned int n = 0;
    if (check("fan count", m_api->numFans != nullptr,
              m_api->numFans ? m_api->numFans(m_device, &n) : 0)
        && m_api->fanSpeed) {
        unsigned int speed = 0;
        if (check("fan speed", true, m_api->fanSpeed(m_device, 0, &speed)))
            m_fans = int(n);
    }
    unsigned int replay = 0;
    if (!check("PCIe replay counter", m_api->pcieReplayCounter != nullptr,
               m_api->pcieReplayCounter ? m_api->pcieReplayCounter(m_device, &replay) : 0))
        m_api->pcieReplayCounter = nullptr;
    if (m_api->fieldValues) {
        nvmlFieldValue_t f[2] = {};
        f[0].fieldId = NVML_FI_DEV_PCIE_COUNT_TX_BYTES;
        f[1].fieldId = NVML_FI_DEV_PCIE_COUNT_RX_BYTES;
        nvmlReturn_t r = m_api->fieldValues(m_device, 2, f);
        if (r == NVML_SUCCESS)
            r = f[0].nvmlReturn != NVML_SUCCESS ? f[0].nvmlReturn : f[1].nvmlReturn;
        m_pcieCounters = check("PCIe byte counters", true, r)
                         && f[0].valueType == NVML_VALUE_TYPE_UNSIGNED_INT
                         && f[1].valueType == NVML_VALUE_TYPE_UNSIGNED_INT;
    } else {
        check("PCIe byte counters", false, 0);
    }
    if (!m_pcieCounters && m_api->pcieThroughput) {
        unsigned int kb = 0;
        if (!check("PCIe throughput", true, m_api->pcieThroughput(m_device, NVML_PCIE_UTIL_TX_BYTES, &kb)))
            m_api->pcieThroughput = nullptr;
    }
    return true;
}

void Nvml::close()
{
    if (m_initialized)
        m_api->shutdown();
    m_initialized = false;
    delete m_api;
    m_api = nullptr;
    if (m_lib)
        dlclose(m_lib);
    m_lib = nullptr;
    m_device = nullptr;
    m_fans = 0;
    m_name.clear();
    m_pcieCounters = false;
    m_haveLastCounters = false;
    m_report.clear();
}

NvmlSample Nvml::read(bool slow)
{
    NvmlSample s;
    s.t_ns = monotonicNs();
    if (!isOpen())
        return s;

    if (m_api->clocksEventReasons) {
        unsigned long long reasons = 0;
        if (m_api->clocksEventReasons(m_device, &reasons) == NVML_SUCCESS) {
            s.haveReasons = true;
            s.reasons = reasons;
        }
    }
    if (m_api->performanceState) {
        int p = NVML_PSTATE_UNKNOWN;
        if (m_api->performanceState(m_device, &p) == NVML_SUCCESS && p >= 0 && p < 16)
            s.pstate = p;
    }

    if (m_pcieCounters) {
        // Cumulative 32-bit byte counters: cheap, and nothing between two
        // readings is lost. They wrap after 4 GiB, so the reader has to
        // come by more often than that at full link speed.
        nvmlFieldValue_t f[2] = {};
        f[0].fieldId = NVML_FI_DEV_PCIE_COUNT_TX_BYTES;
        f[1].fieldId = NVML_FI_DEV_PCIE_COUNT_RX_BYTES;
        const int64_t now = monotonicNs();
        if (m_api->fieldValues(m_device, 2, f) == NVML_SUCCESS && f[0].nvmlReturn == NVML_SUCCESS
            && f[1].nvmlReturn == NVML_SUCCESS) {
            if (m_haveLastCounters) {
                const double dt = double(now - m_lastCounterNs) / 1e9;
                s.txBytesPerSec = counterRate(m_lastTx, f[0].value.uiVal, dt);
                s.rxBytesPerSec = counterRate(m_lastRx, f[1].value.uiVal, dt);
            }
            m_lastTx = f[0].value.uiVal;
            m_lastRx = f[1].value.uiVal;
            m_lastCounterNs = now;
            m_haveLastCounters = true;
        } else {
            m_haveLastCounters = false;
        }
    } else if (m_api->pcieThroughput && slow) {
        // Sampled over about 20 ms per direction, in KB/s.
        unsigned int tx = 0, rx = 0;
        if (m_api->pcieThroughput(m_device, NVML_PCIE_UTIL_TX_BYTES, &tx) == NVML_SUCCESS)
            s.txBytesPerSec = tx * 1024.0;
        if (m_api->pcieThroughput(m_device, NVML_PCIE_UTIL_RX_BYTES, &rx) == NVML_SUCCESS)
            s.rxBytesPerSec = rx * 1024.0;
    }

    if (slow) {
        for (int i = 0; i < m_fans; ++i) {
            unsigned int speed = 0;
            s.fanPercent.push_back(m_api->fanSpeed(m_device, unsigned(i), &speed) == NVML_SUCCESS
                                       ? double(speed)
                                       : std::nan(""));
        }
        if (m_api->pcieReplayCounter) {
            unsigned int replay = 0;
            if (m_api->pcieReplayCounter(m_device, &replay) == NVML_SUCCESS)
                s.replayCounter = replay;
        }
    }
    return s;
}
