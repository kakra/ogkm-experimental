// SPDX-License-Identifier: MIT
//
// VK_LAYER_OGKM_gpuwatch: an implicit Vulkan layer that records when an
// application presents, for gpuwatch. Per swapchain it writes one record
// per vkQueuePresentKHR into a ring in /dev/shm (see gpuwatch_shm.h).
//
// The present path costs two clock reads and a record store: no
// allocation, no lock, no system call. Acquires and waits of the thread
// that presents are timed as well, so the time between presents can be
// split into blocked and working time. Instances, devices and swapchains
// live in fixed tables whose slots are published with an atomic key, so
// the present path finds them without locking; they change under a mutex
// only when objects are created or destroyed, and Vulkan forbids using an
// object while it is destroyed.

#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <type_traits>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "blacklist.h"
#include "gpuwatch_shm.h"
#include "gputiming.h"

#define GPUWATCH_EXPORT extern "C" __attribute__((visibility("default")))

namespace {

constexpr int kMaxInstances = 16;
constexpr int kMaxDevices = 16;
constexpr int kMaxSwapchains = 64;
// A file only for swapchains that live a while: launchers and splash
// screens come and go.
constexpr uint64_t kCreateAfterNs = 2'000'000'000ULL;
constexpr uint64_t kCreateAfterPresents = 120;
// How often a swapchain checks that its file is still there.
constexpr uint64_t kCheckFileNs = 2'000'000'000ULL;

uint64_t monotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return uint64_t(ts.tv_sec) * 1'000'000'000ULL + uint64_t(ts.tv_nsec);
}

void *dispatchKey(const void *handle)
{
    return *static_cast<void *const *>(handle);
}

uint32_t clampNs(uint64_t ns)
{
    return ns > UINT32_MAX ? UINT32_MAX : uint32_t(ns);
}

void copyString(char *to, size_t size, const char *from)
{
    if (!from)
        from = "";
    std::snprintf(to, size, "%s", from);
}

// --- process ---------------------------------------------------------------

struct Process
{
    char comm[16] = {};
    char exe[64] = {};
    uint64_t startTime = 0;
    bool blacklisted = false;
};

std::once_flag g_processOnce;
Process g_process;
std::atomic<bool> g_forked{false};
std::atomic<uint32_t> g_swapchainSeq{0};

std::string readFile(const char *path)
{
    std::string data;
    FILE *f = std::fopen(path, "re");
    if (!f)
        return data;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        data.append(buf, n);
    std::fclose(f);
    return data;
}

// The names to leave out, after the configuration.
std::vector<std::string> blacklist()
{
    std::string path;
    if (const char *config = std::getenv("XDG_CONFIG_HOME"); config && *config)
        path = std::string(config) + "/ogkm/gpuwatch-layer.conf";
    else if (const char *home = std::getenv("HOME"); home && *home)
        path = std::string(home) + "/.config/ogkm/gpuwatch-layer.conf";
    return gpuwatch_layer::blacklistFrom(path.empty() ? std::string() : readFile(path.c_str()));
}

void initProcess()
{
    std::string comm = readFile("/proc/self/comm");
    while (!comm.empty() && (comm.back() == '\n' || comm.back() == '\0'))
        comm.pop_back();
    copyString(g_process.comm, sizeof(g_process.comm), comm.c_str());

    // argv[0]: under Wine the path of the .exe, with / or \.
    const std::string cmdline = readFile("/proc/self/cmdline");
    std::string argv0 = cmdline.substr(0, cmdline.find('\0'));
    if (const size_t slash = argv0.find_last_of("/\\"); slash != std::string::npos)
        argv0.erase(0, slash + 1);
    copyString(g_process.exe, sizeof(g_process.exe), argv0.c_str());

    // Field 22 of /proc/self/stat, counted after the ")" of the comm.
    const std::string stat = readFile("/proc/self/stat");
    if (const size_t paren = stat.rfind(')'); paren != std::string::npos) {
        const char *p = stat.c_str() + paren + 1;
        for (int field = 3; field < 22 && *p; ++field) {
            while (*p == ' ')
                ++p;
            while (*p && *p != ' ')
                ++p;
        }
        g_process.startTime = std::strtoull(p, nullptr, 10);
    }

    g_process.blacklisted = gpuwatch_layer::leftOut(blacklist(), g_process.comm, g_process.exe)
                            && !gpuwatch_layer::allowedBy(std::getenv("GPUWATCH_ALLOW"), g_process.comm,
                                                          g_process.exe);

    // A child of fork() inherits the mappings but must not write into them.
    pthread_atfork(nullptr, nullptr, [] { g_forked.store(true, std::memory_order_relaxed); });
}

// --- tables ------------------------------------------------------------------

std::mutex g_lock;  // creating and destroying objects

struct InstanceData
{
    std::atomic<void *> key{nullptr};
    VkInstance instance = VK_NULL_HANDLE;
    PFN_vkGetInstanceProcAddr getProcAddr = nullptr;
    PFN_vkDestroyInstance destroyInstance = nullptr;
    PFN_vkCreateDevice createDevice = nullptr;
    PFN_vkGetPhysicalDeviceProperties getProperties = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties getQueueFamilies = nullptr;
    // Null unless the instance has it (Vulkan 1.1, or the KHR extension).
    PFN_vkGetPhysicalDeviceProperties2 getProperties2 = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties enumerateExtensions = nullptr;
    char appName[64] = {};
    char engineName[64] = {};
    uint32_t appVersion = 0, engineVersion = 0, apiVersion = 0;
};

struct DeviceData
{
    std::atomic<void *> key{nullptr};
    VkDevice device = VK_NULL_HANDLE;
    InstanceData *instance = nullptr;
    PFN_vkGetDeviceProcAddr getProcAddr = nullptr;
    PFN_vkDestroyDevice destroyDevice = nullptr;
    PFN_vkCreateSwapchainKHR createSwapchain = nullptr;
    PFN_vkDestroySwapchainKHR destroySwapchain = nullptr;
    PFN_vkQueuePresentKHR queuePresent = nullptr;
    PFN_vkAcquireNextImageKHR acquireNextImage = nullptr;
    PFN_vkAcquireNextImage2KHR acquireNextImage2 = nullptr;
    PFN_vkWaitForFences waitForFences = nullptr;
    PFN_vkWaitSemaphores waitSemaphores = nullptr;
    PFN_vkWaitSemaphoresKHR waitSemaphoresKHR = nullptr;
    PFN_vkQueueWaitIdle queueWaitIdle = nullptr;
    PFN_vkDeviceWaitIdle deviceWaitIdle = nullptr;
    // The thread that presented last; only its waits count, as other
    // threads (submission, fence waiters) block all the time.
    std::atomic<uintptr_t> presenter{0};
    std::atomic<uint64_t> waitNs{0};
    // GPU time per frame; null where it cannot be measured.
    PFN_vkGetDeviceQueue getDeviceQueue = nullptr;
    PFN_vkGetDeviceQueue2 getDeviceQueue2 = nullptr;
    PFN_vkQueueSubmit queueSubmit = nullptr;
    PFN_vkQueueSubmit2 queueSubmit2 = nullptr;
    PFN_vkQueueSubmit2KHR queueSubmit2KHR = nullptr;
    std::unique_ptr<GpuTiming> gpu;
    // The physical device, for the files (GPUWATCH_SHM_FLAG_*).
    uint32_t shmFlags = 0;
    uint32_t vendorId = 0, deviceId = 0;
    uint32_t pciDomain = 0, pciBus = 0, pciDevice = 0, pciFunction = 0;
};

struct SwapchainData
{
    std::atomic<uint64_t> handle{0};
    DeviceData *device = nullptr;
    enum class State { Waiting, Recording, Off } state = State::Off;
    uint64_t createdNs = 0;
    uint64_t presents = 0;
    uint64_t lastReturnNs = 0;
    uint64_t checkedNs = 0;
    std::atomic<uint64_t> acquireNs{0};
    uint32_t seq = 0;
    uint32_t width = 0, height = 0, format = 0, presentMode = 0, imageCount = 0, colorSpace = 0;
    gpuwatch_shm_header *shm = nullptr;
    char path[64] = {};
};

InstanceData g_instances[kMaxInstances];
DeviceData g_devices[kMaxDevices];
SwapchainData g_swapchains[kMaxSwapchains];

InstanceData *findInstance(void *key)
{
    for (auto &i : g_instances) {
        if (i.key.load(std::memory_order_acquire) == key)
            return &i;
    }
    return nullptr;
}

DeviceData *findDevice(void *key)
{
    for (auto &d : g_devices) {
        if (d.key.load(std::memory_order_acquire) == key)
            return &d;
    }
    return nullptr;
}

SwapchainData *findSwapchain(const DeviceData *device, VkSwapchainKHR swapchain)
{
    const uint64_t handle = uint64_t(swapchain);
    for (auto &s : g_swapchains) {
        if (s.handle.load(std::memory_order_acquire) == handle && s.device == device)
            return &s;
    }
    return nullptr;
}

// Unmaps and removes the file of a swapchain; only the process that
// created it removes it.
void closeShm(SwapchainData &s)
{
    if (!s.shm)
        return;
    if (!g_forked.load(std::memory_order_relaxed) && s.shm->pid == getpid())
        unlink(s.path);
    munmap(s.shm, GPUWATCH_SHM_FILE_SIZE);
    s.shm = nullptr;
}

// Which GPU the device runs on: its IDs, and its PCI address where the
// driver reports it, so gpuwatch can tell the GPU that renders from others.
void readPhysicalDevice(DeviceData &d, const InstanceData *inst, VkPhysicalDevice physicalDevice)
{
    d.shmFlags = 0;
    if (!inst || !inst->getProperties)
        return;
    VkPhysicalDeviceProperties props;
    inst->getProperties(physicalDevice, &props);
    d.vendorId = props.vendorID;
    d.deviceId = props.deviceID;
    d.shmFlags |= GPUWATCH_SHM_FLAG_DEVICE;
    if (!inst->getProperties2 || !inst->enumerateExtensions)
        return;
    uint32_t n = 0;
    if (inst->enumerateExtensions(physicalDevice, nullptr, &n, nullptr) != VK_SUCCESS)
        return;
    std::vector<VkExtensionProperties> extensions(n);
    if (inst->enumerateExtensions(physicalDevice, nullptr, &n, extensions.data()) < 0)
        return;
    bool pci = false;
    for (uint32_t k = 0; k < n; ++k)
        pci = pci || std::strcmp(extensions[k].extensionName, VK_EXT_PCI_BUS_INFO_EXTENSION_NAME) == 0;
    if (!pci)
        return;
    VkPhysicalDevicePCIBusInfoPropertiesEXT bus = {};
    bus.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PCI_BUS_INFO_PROPERTIES_EXT;
    VkPhysicalDeviceProperties2 props2 = {};
    props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props2.pNext = &bus;
    inst->getProperties2(physicalDevice, &props2);
    d.pciDomain = bus.pciDomain;
    d.pciBus = bus.pciBus;
    d.pciDevice = bus.pciDevice;
    d.pciFunction = bus.pciFunction;
    d.shmFlags |= GPUWATCH_SHM_FLAG_PCI;
}

// Creates the file of a swapchain. On any error the swapchain is left
// without one, quietly.
void openShm(SwapchainData &s)
{
    s.state = SwapchainData::State::Off;
    std::snprintf(s.path, sizeof(s.path), "/dev/shm/" GPUWATCH_SHM_PREFIX "%d-%u", int(getpid()),
                  s.seq);
    const int fd = open(s.path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        return;
    void *map = MAP_FAILED;
    if (ftruncate(fd, GPUWATCH_SHM_FILE_SIZE) == 0)
        map = mmap(nullptr, GPUWATCH_SHM_FILE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (map == MAP_FAILED) {
        unlink(s.path);
        return;
    }
    // The present path writes the rings in turn, each record about once a
    // minute at 60 fps: a page swapped out meanwhile would fault back in
    // on the presenting thread. Locked, some 260 KiB per file against
    // RLIMIT_MEMLOCK; munmap unlocks. Beyond the limit it goes on
    // unlocked, and the flags tell gpuwatch.
    const bool locked = mlock(map, GPUWATCH_SHM_FILE_SIZE) == 0;
    auto *h = static_cast<gpuwatch_shm_header *>(map);
    h->version = GPUWATCH_SHM_VERSION;
    h->header_size = GPUWATCH_SHM_HEADER_SIZE;
    h->record_size = sizeof(gpuwatch_shm_record);
    h->record_count = GPUWATCH_SHM_RECORDS;
    h->gpu_offset = GPUWATCH_SHM_GPU_OFFSET;
    h->gpu_record_size = sizeof(gpuwatch_shm_gpu_record);
    h->gpu_record_count = GPUWATCH_SHM_GPU_RECORDS;
    h->pid = int32_t(getpid());
    h->start_time = g_process.startTime;
    h->created_ns = s.createdNs;
    std::memcpy(h->comm, g_process.comm, sizeof(h->comm));
    std::memcpy(h->exe, g_process.exe, sizeof(h->exe));
    const InstanceData *inst = s.device->instance;
    if (inst) {
        std::memcpy(h->app_name, inst->appName, sizeof(h->app_name));
        std::memcpy(h->engine_name, inst->engineName, sizeof(h->engine_name));
        h->app_version = inst->appVersion;
        h->engine_version = inst->engineVersion;
        h->api_version = inst->apiVersion;
    }
    h->swapchain_seq = s.seq;
    h->width = s.width;
    h->height = s.height;
    h->format = s.format;
    h->present_mode = s.presentMode;
    h->image_count = s.imageCount;
    h->color_space = s.colorSpace;
    if (const DeviceData *d = s.device) {
        h->vendor_id = d->vendorId;
        h->device_id = d->deviceId;
        h->pci_domain = d->pciDomain;
        h->pci_bus = d->pciBus;
        h->pci_device = d->pciDevice;
        h->pci_function = d->pciFunction;
        h->flags = d->shmFlags;
    }
    if (!locked)
        h->flags |= GPUWATCH_SHM_FLAG_UNLOCKED;
    // The magic last: a reader that sees it sees the rest.
    __atomic_store_n(&h->magic, GPUWATCH_SHM_MAGIC, __ATOMIC_RELEASE);
    s.shm = h;
    s.state = SwapchainData::State::Recording;
}

__attribute__((destructor)) void removeFiles()
{
    for (auto &s : g_swapchains)
        closeShm(s);
}

// --- hooks ---------------------------------------------------------------------

template<typename T>
T *chainInfo(const void *next, VkStructureType type)
{
    auto *info = static_cast<T *>(const_cast<void *>(next));
    while (info && !(info->sType == type && info->function == VK_LAYER_LINK_INFO))
        info = static_cast<T *>(const_cast<void *>(info->pNext));
    return info;
}

VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *pCreateInfo,
                                              const VkAllocationCallbacks *pAllocator,
                                              VkInstance *pInstance)
{
    std::call_once(g_processOnce, initProcess);
    auto *link = chainInfo<VkLayerInstanceCreateInfo>(pCreateInfo->pNext,
                                                      VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo)
        return VK_ERROR_INITIALIZATION_FAILED;
    const PFN_vkGetInstanceProcAddr next = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    auto create = reinterpret_cast<PFN_vkCreateInstance>(next(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!create)
        return VK_ERROR_INITIALIZATION_FAILED;
    const VkResult result = create(pCreateInfo, pAllocator, pInstance);
    if (result != VK_SUCCESS)
        return result;

    std::lock_guard<std::mutex> guard(g_lock);
    for (auto &i : g_instances) {
        if (i.key.load(std::memory_order_relaxed))
            continue;
        i.instance = *pInstance;
        i.getProcAddr = next;
        i.destroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(next(*pInstance, "vkDestroyInstance"));
        i.createDevice = reinterpret_cast<PFN_vkCreateDevice>(next(*pInstance, "vkCreateDevice"));
        i.getProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
            next(*pInstance, "vkGetPhysicalDeviceProperties"));
        i.getQueueFamilies = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
            next(*pInstance, "vkGetPhysicalDeviceQueueFamilyProperties"));
        const VkApplicationInfo *app = pCreateInfo->pApplicationInfo;
        // vkGetPhysicalDeviceProperties2 is core from Vulkan 1.1, else the
        // application has to enable VK_KHR_get_physical_device_properties2.
        bool khr = false;
        for (uint32_t k = 0; k < pCreateInfo->enabledExtensionCount; ++k)
            khr = khr || std::strcmp(pCreateInfo->ppEnabledExtensionNames[k],
                                     VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME) == 0;
        i.getProperties2 = nullptr;
        if (app && app->apiVersion >= VK_API_VERSION_1_1)
            i.getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
                next(*pInstance, "vkGetPhysicalDeviceProperties2"));
        else if (khr)
            i.getProperties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(
                next(*pInstance, "vkGetPhysicalDeviceProperties2KHR"));
        i.enumerateExtensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
            next(*pInstance, "vkEnumerateDeviceExtensionProperties"));
        copyString(i.appName, sizeof(i.appName), app ? app->pApplicationName : nullptr);
        copyString(i.engineName, sizeof(i.engineName), app ? app->pEngineName : nullptr);
        i.appVersion = app ? app->applicationVersion : 0;
        i.engineVersion = app ? app->engineVersion : 0;
        i.apiVersion = app ? app->apiVersion : 0;
        i.key.store(dispatchKey(*pInstance), std::memory_order_release);
        return result;
    }
    // No slot left: the instance works, unrecorded. vkCreateDevice then
    // finds no instance and passes the chain on as it came.
    return result;
}

VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance instance, const VkAllocationCallbacks *pAllocator)
{
    PFN_vkDestroyInstance destroy = nullptr;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        if (InstanceData *i = findInstance(dispatchKey(instance))) {
            destroy = i->destroyInstance;
            i->key.store(nullptr, std::memory_order_release);
        }
    }
    if (destroy)
        destroy(instance, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice physicalDevice,
                                            const VkDeviceCreateInfo *pCreateInfo,
                                            const VkAllocationCallbacks *pAllocator, VkDevice *pDevice)
{
    auto *link = chainInfo<VkLayerDeviceCreateInfo>(pCreateInfo->pNext,
                                                    VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!link || !link->u.pLayerInfo)
        return VK_ERROR_INITIALIZATION_FAILED;
    const PFN_vkGetInstanceProcAddr nextInstance = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    const PFN_vkGetDeviceProcAddr nextDevice = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    link->u.pLayerInfo = link->u.pLayerInfo->pNext;
    // The loader's callback for dispatchable objects the layer creates.
    PFN_vkSetDeviceLoaderData setLoaderData = nullptr;
    for (auto *info = static_cast<const VkLayerDeviceCreateInfo *>(pCreateInfo->pNext); info;
         info = static_cast<const VkLayerDeviceCreateInfo *>(info->pNext)) {
        if (info->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO
            && info->function == VK_LOADER_DATA_CALLBACK)
            setLoaderData = info->u.pfnSetDeviceLoaderData;
    }

    InstanceData *inst = findInstance(dispatchKey(physicalDevice));
    auto create = reinterpret_cast<PFN_vkCreateDevice>(
        nextInstance(inst ? inst->instance : VK_NULL_HANDLE, "vkCreateDevice"));
    if (!create)
        return VK_ERROR_INITIALIZATION_FAILED;
    const VkResult result = create(physicalDevice, pCreateInfo, pAllocator, pDevice);
    if (result != VK_SUCCESS)
        return result;

    std::lock_guard<std::mutex> guard(g_lock);
    for (auto &d : g_devices) {
        if (d.key.load(std::memory_order_relaxed))
            continue;
        const VkDevice device = *pDevice;
        d.device = device;
        d.instance = inst;
        d.getProcAddr = nextDevice;
        d.destroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(nextDevice(device, "vkDestroyDevice"));
        d.createSwapchain = reinterpret_cast<PFN_vkCreateSwapchainKHR>(
            nextDevice(device, "vkCreateSwapchainKHR"));
        d.destroySwapchain = reinterpret_cast<PFN_vkDestroySwapchainKHR>(
            nextDevice(device, "vkDestroySwapchainKHR"));
        d.queuePresent = reinterpret_cast<PFN_vkQueuePresentKHR>(nextDevice(device, "vkQueuePresentKHR"));
        d.acquireNextImage = reinterpret_cast<PFN_vkAcquireNextImageKHR>(
            nextDevice(device, "vkAcquireNextImageKHR"));
        d.acquireNextImage2 = reinterpret_cast<PFN_vkAcquireNextImage2KHR>(
            nextDevice(device, "vkAcquireNextImage2KHR"));
        d.waitForFences = reinterpret_cast<PFN_vkWaitForFences>(nextDevice(device, "vkWaitForFences"));
        d.waitSemaphores = reinterpret_cast<PFN_vkWaitSemaphores>(nextDevice(device, "vkWaitSemaphores"));
        d.waitSemaphoresKHR = reinterpret_cast<PFN_vkWaitSemaphoresKHR>(
            nextDevice(device, "vkWaitSemaphoresKHR"));
        d.queueWaitIdle = reinterpret_cast<PFN_vkQueueWaitIdle>(nextDevice(device, "vkQueueWaitIdle"));
        d.deviceWaitIdle = reinterpret_cast<PFN_vkDeviceWaitIdle>(nextDevice(device, "vkDeviceWaitIdle"));
        d.presenter.store(0, std::memory_order_relaxed);
        d.waitNs.store(0, std::memory_order_relaxed);
        d.getDeviceQueue = reinterpret_cast<PFN_vkGetDeviceQueue>(nextDevice(device, "vkGetDeviceQueue"));
        d.getDeviceQueue2 = reinterpret_cast<PFN_vkGetDeviceQueue2>(nextDevice(device, "vkGetDeviceQueue2"));
        d.queueSubmit = reinterpret_cast<PFN_vkQueueSubmit>(nextDevice(device, "vkQueueSubmit"));
        d.queueSubmit2 = reinterpret_cast<PFN_vkQueueSubmit2>(nextDevice(device, "vkQueueSubmit2"));
        d.queueSubmit2KHR = reinterpret_cast<PFN_vkQueueSubmit2KHR>(nextDevice(device, "vkQueueSubmit2KHR"));
        d.gpu.reset();
        readPhysicalDevice(d, inst, physicalDevice);
        if (inst && inst->getProperties && inst->getQueueFamilies && !g_process.blacklisted) {
            VkPhysicalDeviceProperties props;
            inst->getProperties(physicalDevice, &props);
            uint32_t n = 0;
            inst->getQueueFamilies(physicalDevice, &n, nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            inst->getQueueFamilies(physicalDevice, &n, families.data());
            std::vector<GpuTiming::Family> timing;
            for (const auto &f : families)
                timing.push_back({f.queueFlags, f.timestampValidBits});
            GpuTiming::Functions fn;
            auto get = [&](auto &to, const char *name) {
                to = reinterpret_cast<std::remove_reference_t<decltype(to)>>(nextDevice(device, name));
            };
            fn.setLoaderData = setLoaderData;
            get(fn.createCommandPool, "vkCreateCommandPool");
            get(fn.destroyCommandPool, "vkDestroyCommandPool");
            get(fn.allocateCommandBuffers, "vkAllocateCommandBuffers");
            get(fn.beginCommandBuffer, "vkBeginCommandBuffer");
            get(fn.endCommandBuffer, "vkEndCommandBuffer");
            get(fn.cmdWriteTimestamp, "vkCmdWriteTimestamp");
            get(fn.cmdResetQueryPool, "vkCmdResetQueryPool");
            get(fn.createQueryPool, "vkCreateQueryPool");
            get(fn.destroyQueryPool, "vkDestroyQueryPool");
            get(fn.getQueryPoolResults, "vkGetQueryPoolResults");
            fn.queueSubmit = d.queueSubmit;
            d.gpu = std::make_unique<GpuTiming>(device, fn, double(props.limits.timestampPeriod),
                                                std::move(timing));
            if (!d.gpu->lockInMemory())
                d.shmFlags |= GPUWATCH_SHM_FLAG_UNLOCKED;
        }
        d.key.store(dispatchKey(device), std::memory_order_release);
        break;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice device, const VkAllocationCallbacks *pAllocator)
{
    PFN_vkDestroyDevice destroy = nullptr;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        if (DeviceData *d = findDevice(dispatchKey(device))) {
            destroy = d->destroyDevice;
            // Swapchains the application left behind.
            for (auto &s : g_swapchains) {
                if (s.handle.load(std::memory_order_relaxed) && s.device == d) {
                    s.handle.store(0, std::memory_order_release);
                    closeShm(s);
                }
            }
            d->gpu.reset();
            d->key.store(nullptr, std::memory_order_release);
        }
    }
    if (destroy)
        destroy(device, pAllocator);
}

VKAPI_ATTR VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR *pCreateInfo,
                                                  const VkAllocationCallbacks *pAllocator,
                                                  VkSwapchainKHR *pSwapchain)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->createSwapchain)
        return VK_ERROR_INITIALIZATION_FAILED;
    const VkResult result = d->createSwapchain(device, pCreateInfo, pAllocator, pSwapchain);
    if (result != VK_SUCCESS)
        return result;

    std::lock_guard<std::mutex> guard(g_lock);
    // A swapchain recreated from one with a file (a resize, a new present
    // mode) gets its file at once: the application is known, and waiting
    // would leave a gap in its frames.
    const SwapchainData *old = pCreateInfo->oldSwapchain != VK_NULL_HANDLE
                                   ? findSwapchain(d, pCreateInfo->oldSwapchain)
                                   : nullptr;
    const bool recording = old && old->state == SwapchainData::State::Recording;
    for (auto &s : g_swapchains) {
        if (s.handle.load(std::memory_order_relaxed))
            continue;
        s.device = d;
        s.state = g_process.blacklisted ? SwapchainData::State::Off : SwapchainData::State::Waiting;
        s.createdNs = monotonicNs();
        s.presents = 0;
        s.lastReturnNs = 0;
        s.acquireNs.store(0, std::memory_order_relaxed);
        s.seq = g_swapchainSeq.fetch_add(1, std::memory_order_relaxed);
        s.width = pCreateInfo->imageExtent.width;
        s.height = pCreateInfo->imageExtent.height;
        s.format = uint32_t(pCreateInfo->imageFormat);
        s.presentMode = uint32_t(pCreateInfo->presentMode);
        s.imageCount = pCreateInfo->minImageCount;
        s.colorSpace = uint32_t(pCreateInfo->imageColorSpace);
        s.shm = nullptr;
        if (recording && s.state == SwapchainData::State::Waiting && !g_forked.load(std::memory_order_relaxed))
            openShm(s);
        s.handle.store(uint64_t(*pSwapchain), std::memory_order_release);
        break;
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL DestroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain,
                                               const VkAllocationCallbacks *pAllocator)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d)
        return;
    if (swapchain != VK_NULL_HANDLE) {
        std::lock_guard<std::mutex> guard(g_lock);
        if (SwapchainData *s = findSwapchain(d, swapchain)) {
            s->handle.store(0, std::memory_order_release);
            if (d->gpu)
                d->gpu->forget(s);
            closeShm(*s);
        }
    }
    if (d->destroySwapchain)
        d->destroySwapchain(device, swapchain, pAllocator);
}

bool isPresenter(const DeviceData *d)
{
    return d->presenter.load(std::memory_order_relaxed) == uintptr_t(pthread_self());
}

// Times a blocking call of the presenting thread into counter.
template<typename F>
VkResult timed(const DeviceData *d, std::atomic<uint64_t> *counter, F call)
{
    if (!isPresenter(d))
        return call();
    const uint64_t start = monotonicNs();
    const VkResult result = call();
    counter->fetch_add(monotonicNs() - start, std::memory_order_relaxed);
    return result;
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice device, VkSwapchainKHR swapchain,
                                                   uint64_t timeout, VkSemaphore semaphore, VkFence fence,
                                                   uint32_t *pImageIndex)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->acquireNextImage)
        return VK_ERROR_DEVICE_LOST;
    auto call = [&] { return d->acquireNextImage(device, swapchain, timeout, semaphore, fence, pImageIndex); };
    SwapchainData *s = findSwapchain(d, swapchain);
    return s ? timed(d, &s->acquireNs, call) : call();
}

VKAPI_ATTR VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice device, const VkAcquireNextImageInfoKHR *pAcquireInfo,
                                                    uint32_t *pImageIndex)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->acquireNextImage2)
        return VK_ERROR_DEVICE_LOST;
    auto call = [&] { return d->acquireNextImage2(device, pAcquireInfo, pImageIndex); };
    SwapchainData *s = findSwapchain(d, pAcquireInfo->swapchain);
    return s ? timed(d, &s->acquireNs, call) : call();
}

VKAPI_ATTR VkResult VKAPI_CALL WaitForFences(VkDevice device, uint32_t fenceCount, const VkFence *pFences,
                                             VkBool32 waitAll, uint64_t timeout)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->waitForFences)
        return VK_ERROR_DEVICE_LOST;
    return timed(d, &d->waitNs, [&] { return d->waitForFences(device, fenceCount, pFences, waitAll, timeout); });
}

VKAPI_ATTR VkResult VKAPI_CALL WaitSemaphores(VkDevice device, const VkSemaphoreWaitInfo *pWaitInfo,
                                              uint64_t timeout)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->waitSemaphores)
        return VK_ERROR_DEVICE_LOST;
    return timed(d, &d->waitNs, [&] { return d->waitSemaphores(device, pWaitInfo, timeout); });
}

VKAPI_ATTR VkResult VKAPI_CALL WaitSemaphoresKHR(VkDevice device, const VkSemaphoreWaitInfo *pWaitInfo,
                                                 uint64_t timeout)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->waitSemaphoresKHR)
        return VK_ERROR_DEVICE_LOST;
    return timed(d, &d->waitNs, [&] { return d->waitSemaphoresKHR(device, pWaitInfo, timeout); });
}

VKAPI_ATTR VkResult VKAPI_CALL QueueWaitIdle(VkQueue queue)
{
    DeviceData *d = findDevice(dispatchKey(queue));
    if (!d || !d->queueWaitIdle)
        return VK_ERROR_DEVICE_LOST;
    return timed(d, &d->waitNs, [&] { return d->queueWaitIdle(queue); });
}

VKAPI_ATTR VkResult VKAPI_CALL DeviceWaitIdle(VkDevice device)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->deviceWaitIdle)
        return VK_ERROR_DEVICE_LOST;
    return timed(d, &d->waitNs, [&] { return d->deviceWaitIdle(device); });
}

VKAPI_ATTR VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR *pPresentInfo)
{
    DeviceData *d = findDevice(dispatchKey(queue));
    if (!d || !d->queuePresent)
        return VK_ERROR_DEVICE_LOST;
    const uint64_t entry = monotonicNs();
    const VkResult result = d->queuePresent(queue, pPresentInfo);
    const uint64_t done = monotonicNs();
    // Waits since the previous present of this thread; a new presenting
    // thread starts from zero.
    const uintptr_t self = uintptr_t(pthread_self());
    uint64_t wait = d->waitNs.exchange(0, std::memory_order_relaxed);
    if (d->presenter.exchange(self, std::memory_order_relaxed) != self)
        wait = 0;

    GpuTiming::Target targets[4];
    int targetCount = 0;
    bool readerActive = false;
    for (uint32_t i = 0; i < pPresentInfo->swapchainCount; ++i) {
        SwapchainData *s = findSwapchain(d, pPresentInfo->pSwapchains[i]);
        if (!s)
            continue;
        const uint64_t acquire = s->acquireNs.exchange(0, std::memory_order_relaxed);
        if (s->state == SwapchainData::State::Off)
            continue;
        const VkResult r = pPresentInfo->pResults ? pPresentInfo->pResults[i] : result;
        if (r >= 0) {
            ++s->presents;
            if (s->state == SwapchainData::State::Waiting) {
                if (entry - s->createdNs >= kCreateAfterNs && s->presents >= kCreateAfterPresents
                    && !g_forked.load(std::memory_order_relaxed))
                    openShm(*s);
            } else if (!g_forked.load(std::memory_order_relaxed)) {
                // A file removed while the application runs (by hand, a
                // cleaner): a new one, so a reader started later finds the
                // application. One stat() every 2 s.
                if (entry - s->checkedNs >= kCheckFileNs) {
                    s->checkedNs = entry;
                    if (access(s->path, F_OK) != 0) {
                        munmap(s->shm, GPUWATCH_SHM_FILE_SIZE);
                        s->shm = nullptr;
                        s->seq = g_swapchainSeq.fetch_add(1, std::memory_order_relaxed);
                        openShm(*s);
                        if (!s->shm) {
                            s->lastReturnNs = done;
                            continue;
                        }
                    }
                }
                const uint64_t app = s->lastReturnNs ? entry - s->lastReturnNs : 0;
                const uint64_t index = __atomic_load_n(&s->shm->write_index, __ATOMIC_RELAXED);
                // The presenting thread, once per thread: forked children
                // write nothing, so a copied value is never used.
                static thread_local uint32_t tid = 0;
                if (!tid)
                    tid = uint32_t(gettid());
                gpuwatch_shm_write(s->shm, entry, clampNs(app), clampNs(done - entry),
                                   clampNs(std::min(acquire, app)), clampNs(std::min(wait, app)), tid);
                const uint64_t heartbeat = __atomic_load_n(&s->shm->reader_heartbeat_ns, __ATOMIC_RELAXED);
                if (heartbeat && done - heartbeat < GPUWATCH_SHM_READER_TIMEOUT_NS)
                    readerActive = true;
                if (targetCount < 4)
                    targets[targetCount++] = {s, index, entry};
            }
        }
        s->lastReturnNs = done;
    }
    // The submissions since the previous present were this frame's.
    if (d->gpu) {
        d->gpu->present(targets, targetCount, readerActive && !g_forked.load(std::memory_order_relaxed),
                        [](const GpuTiming::Target &t, uint32_t busy, uint32_t span, uint32_t n) {
                            const auto *s = static_cast<const SwapchainData *>(t.key);
                            if (s->shm)
                                gpuwatch_shm_gpu_write(s->shm, t.presentNs, t.recordIndex, busy, span, n);
                        });
        // How the timing goes, for gpuwatch's diagnosis.
        const GpuTiming::Stats st = d->gpu->stats();
        for (int i = 0; i < targetCount; ++i) {
            gpuwatch_shm_header *h = static_cast<const SwapchainData *>(targets[i].key)->shm;
            if (!h)
                continue;
            __atomic_store_n(&h->gpu_frames, st.frames, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_frames_incomplete, st.framesIncomplete, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_submissions, st.submissions, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_submissions_copy, st.copy, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_submissions_full, st.full, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_submissions_other, st.other, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_busy_ns, st.busyNs, __ATOMIC_RELAXED);
            __atomic_store_n(&h->gpu_overlap_ns, st.overlapNs, __ATOMIC_RELAXED);
        }
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue(VkDevice device, uint32_t family, uint32_t index, VkQueue *pQueue)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->getDeviceQueue)
        return;
    d->getDeviceQueue(device, family, index, pQueue);
    if (d->gpu && *pQueue)
        d->gpu->addQueue(*pQueue, family, false);
}

VKAPI_ATTR void VKAPI_CALL GetDeviceQueue2(VkDevice device, const VkDeviceQueueInfo2 *pQueueInfo, VkQueue *pQueue)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d || !d->getDeviceQueue2)
        return;
    d->getDeviceQueue2(device, pQueueInfo, pQueue);
    if (d->gpu && *pQueue)
        d->gpu->addQueue(*pQueue, pQueueInfo->queueFamilyIndex,
                         pQueueInfo->flags & VK_DEVICE_QUEUE_CREATE_PROTECTED_BIT);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit(VkQueue queue, uint32_t submitCount, const VkSubmitInfo *pSubmits,
                                           VkFence fence)
{
    DeviceData *d = findDevice(dispatchKey(queue));
    if (!d || !d->queueSubmit)
        return VK_ERROR_DEVICE_LOST;
    if (d->gpu && d->gpu->active())
        return d->gpu->submit(queue, submitCount, pSubmits, fence);
    return d->queueSubmit(queue, submitCount, pSubmits, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit2(VkQueue queue, uint32_t submitCount, const VkSubmitInfo2 *pSubmits,
                                            VkFence fence)
{
    DeviceData *d = findDevice(dispatchKey(queue));
    if (!d || !d->queueSubmit2)
        return VK_ERROR_DEVICE_LOST;
    if (d->gpu && d->gpu->active())
        return d->gpu->submit2(d->queueSubmit2, queue, submitCount, pSubmits, fence);
    return d->queueSubmit2(queue, submitCount, pSubmits, fence);
}

VKAPI_ATTR VkResult VKAPI_CALL QueueSubmit2KHR(VkQueue queue, uint32_t submitCount,
                                               const VkSubmitInfo2 *pSubmits, VkFence fence)
{
    DeviceData *d = findDevice(dispatchKey(queue));
    if (!d || !d->queueSubmit2KHR)
        return VK_ERROR_DEVICE_LOST;
    if (d->gpu && d->gpu->active())
        return d->gpu->submit2(d->queueSubmit2KHR, queue, submitCount, pSubmits, fence);
    return d->queueSubmit2KHR(queue, submitCount, pSubmits, fence);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char *pName);

// Device functions this layer hooks, also handed out by
// vkGetInstanceProcAddr.
PFN_vkVoidFunction deviceHook(const char *name)
{
    struct Hook
    {
        const char *name;
        PFN_vkVoidFunction function;
    };
    static const Hook hooks[] = {
        {"vkGetDeviceProcAddr", reinterpret_cast<PFN_vkVoidFunction>(&GetDeviceProcAddr)},
        {"vkDestroyDevice", reinterpret_cast<PFN_vkVoidFunction>(&DestroyDevice)},
        {"vkCreateSwapchainKHR", reinterpret_cast<PFN_vkVoidFunction>(&CreateSwapchainKHR)},
        {"vkDestroySwapchainKHR", reinterpret_cast<PFN_vkVoidFunction>(&DestroySwapchainKHR)},
        {"vkQueuePresentKHR", reinterpret_cast<PFN_vkVoidFunction>(&QueuePresentKHR)},
        {"vkAcquireNextImageKHR", reinterpret_cast<PFN_vkVoidFunction>(&AcquireNextImageKHR)},
        {"vkAcquireNextImage2KHR", reinterpret_cast<PFN_vkVoidFunction>(&AcquireNextImage2KHR)},
        {"vkWaitForFences", reinterpret_cast<PFN_vkVoidFunction>(&WaitForFences)},
        {"vkWaitSemaphores", reinterpret_cast<PFN_vkVoidFunction>(&WaitSemaphores)},
        {"vkWaitSemaphoresKHR", reinterpret_cast<PFN_vkVoidFunction>(&WaitSemaphoresKHR)},
        {"vkQueueWaitIdle", reinterpret_cast<PFN_vkVoidFunction>(&QueueWaitIdle)},
        {"vkDeviceWaitIdle", reinterpret_cast<PFN_vkVoidFunction>(&DeviceWaitIdle)},
        {"vkGetDeviceQueue", reinterpret_cast<PFN_vkVoidFunction>(&GetDeviceQueue)},
        {"vkGetDeviceQueue2", reinterpret_cast<PFN_vkVoidFunction>(&GetDeviceQueue2)},
        {"vkQueueSubmit", reinterpret_cast<PFN_vkVoidFunction>(&QueueSubmit)},
        {"vkQueueSubmit2", reinterpret_cast<PFN_vkVoidFunction>(&QueueSubmit2)},
        {"vkQueueSubmit2KHR", reinterpret_cast<PFN_vkVoidFunction>(&QueueSubmit2KHR)},
    };
    for (const Hook &h : hooks) {
        if (std::strcmp(name, h.name) == 0)
            return h.function;
    }
    return nullptr;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice device, const char *pName)
{
    DeviceData *d = findDevice(dispatchKey(device));
    if (!d)
        return nullptr;
    const PFN_vkVoidFunction next = d->getProcAddr(device, pName);
    // Only what the device has, e.g. no swapchain hooks without
    // VK_KHR_swapchain.
    if (!next)
        return nullptr;
    if (PFN_vkVoidFunction hook = deviceHook(pName))
        return hook;
    return next;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance instance, const char *pName)
{
    if (std::strcmp(pName, "vkGetInstanceProcAddr") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(&GetInstanceProcAddr);
    if (std::strcmp(pName, "vkCreateInstance") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(&CreateInstance);
    // Older layers above us ask for vkCreateDevice with a null instance.
    // CreateDevice finds its instance through the physical device, so
    // hand it out before the instance check.
    if (std::strcmp(pName, "vkCreateDevice") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(&CreateDevice);
    if (instance == VK_NULL_HANDLE)
        return nullptr;
    InstanceData *i = findInstance(dispatchKey(instance));
    if (!i)
        return nullptr;
    const PFN_vkVoidFunction next = i->getProcAddr(instance, pName);
    if (std::strcmp(pName, "vkDestroyInstance") == 0)
        return reinterpret_cast<PFN_vkVoidFunction>(&DestroyInstance);
    if (next) {
        if (PFN_vkVoidFunction hook = deviceHook(pName))
            return hook;
    }
    return next;
}

} // namespace

GPUWATCH_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
ogkm_gpuwatch_GetInstanceProcAddr(VkInstance instance, const char *pName)
{
    return GetInstanceProcAddr(instance, pName);
}

GPUWATCH_EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
ogkm_gpuwatch_GetDeviceProcAddr(VkDevice device, const char *pName)
{
    return GetDeviceProcAddr(device, pName);
}

GPUWATCH_EXPORT VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *pVersionStruct)
{
    if (!pVersionStruct || pVersionStruct->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (pVersionStruct->loaderLayerInterfaceVersion > 2)
        pVersionStruct->loaderLayerInterfaceVersion = 2;
    if (pVersionStruct->loaderLayerInterfaceVersion >= 2) {
        pVersionStruct->pfnGetInstanceProcAddr = &GetInstanceProcAddr;
        pVersionStruct->pfnGetDeviceProcAddr = &GetDeviceProcAddr;
        pVersionStruct->pfnGetPhysicalDeviceProcAddr = nullptr;
    }
    return VK_SUCCESS;
}
