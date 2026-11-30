// SPDX-License-Identifier: MIT
// A stand-in for libnvidia-ml with two GPUs, loaded by test_nvml with
// dlopen like the real one. Only the functions gpuwatch looks up exist,
// with the types of nvml.h reduced to what they need.
#include <cstring>

namespace {

constexpr int kSuccess = 0;
constexpr int kNotSupported = 3;
constexpr int kNotFound = 6;
constexpr int kUninitialized = 1;

struct FakeGpu
{
    const char *pci;
    const char *name;
    unsigned fans;              // 0: the fan count is not supported
    unsigned long long reasons;
    int pstate;
    unsigned txBytes, rxBytes;  // the PCIe counters, advanced on each read
};

FakeGpu gpus[] = {
    {"0000:01:00.0", "NVIDIA GeForce RTX Fake", 2, 0x4, 2, 0xFFFFFF00u, 1000},
    {"0000:02:00.0", "NVIDIA Fake Headless", 0, 0x1, 8, 0, 0},
};

int inits = 0, shutdowns = 0;

struct FieldValue
{
    unsigned int fieldId;
    unsigned int scopeId;
    long long timestamp;
    long long latencyUsec;
    int valueType;
    int nvmlReturn;
    unsigned long long value;
};

FakeGpu *gpu(void *device)
{
    return static_cast<FakeGpu *>(device);
}

} // namespace

extern "C" {

// For the test: how often NVML was initialized and shut down.
__attribute__((visibility("default"))) int fakeNvmlInits() { return inits; }
__attribute__((visibility("default"))) int fakeNvmlShutdowns() { return shutdowns; }

__attribute__((visibility("default"))) int nvmlInit_v2()
{
    ++inits;
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlShutdown()
{
    ++shutdowns;
    return kSuccess;
}

__attribute__((visibility("default"))) const char *nvmlErrorString(int r)
{
    return r == kNotFound ? "Not Found" : r == kNotSupported ? "Not Supported" : "Unknown Error";
}

__attribute__((visibility("default"))) int nvmlDeviceGetHandleByPciBusId_v2(const char *pci, void **device)
{
    if (inits == shutdowns)
        return kUninitialized;
    for (auto &g : gpus) {
        if (std::strcmp(g.pci, pci) == 0) {
            *device = &g;
            return kSuccess;
        }
    }
    return kNotFound;
}

__attribute__((visibility("default"))) int nvmlDeviceGetName(void *device, char *name, unsigned length)
{
    std::strncpy(name, gpu(device)->name, length - 1);
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlDeviceGetCurrentClocksEventReasons(void *device,
                                                                                  unsigned long long *reasons)
{
    *reasons = gpu(device)->reasons;
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlDeviceGetPerformanceState(void *device, int *pstate)
{
    *pstate = gpu(device)->pstate;
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlDeviceGetNumFans(void *device, unsigned *fans)
{
    if (gpu(device)->fans == 0)
        return kNotSupported;
    *fans = gpu(device)->fans;
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlDeviceGetFanSpeed_v2(void *device, unsigned fan, unsigned *speed)
{
    if (fan >= gpu(device)->fans)
        return kNotSupported;
    *speed = 30 + fan * 10;
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlDeviceGetPcieReplayCounter(void *device, unsigned *replay)
{
    *replay = gpu(device) == &gpus[0] ? 7 : 0;
    return kSuccess;
}

// The first GPU has the byte counters, the second neither them nor the
// throughput query.
__attribute__((visibility("default"))) int nvmlDeviceGetFieldValues(void *device, int count, FieldValue *values)
{
    FakeGpu *g = gpu(device);
    for (int i = 0; i < count; ++i) {
        FieldValue &f = values[i];
        if (g != &gpus[0]) {
            f.nvmlReturn = kNotSupported;
            continue;
        }
        f.nvmlReturn = kSuccess;
        f.valueType = 1;    // unsigned int
        if (f.fieldId == 197) {
            f.value = g->txBytes;
            g->txBytes += 0x200;
        } else {
            f.value = g->rxBytes;
            g->rxBytes += 0x100;
        }
    }
    return kSuccess;
}

__attribute__((visibility("default"))) int nvmlDeviceGetPcieThroughput(void *, int, unsigned *)
{
    return kNotSupported;
}

} // extern "C"
