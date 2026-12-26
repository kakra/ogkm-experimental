/*
 * vashim as an implicit Vulkan layer: instead of LD_PRELOAD, the Vulkan loader loads the shim into the processes that
 * create a Vulkan instance, and the shim points the GOT slots of the NVIDIA libraries at its ioctl() and syscall()
 * (vashim_got_patch in vashim.c). The rest of the process keeps calling libc.
 *
 * The loader opens the driver's libraries before it calls the first layer's vkCreateInstance, so the slots are
 * patched there, before the driver sends its first request of the instance, and again after the instance and after
 * every device were created, for libraries loaded meanwhile. The layer changes no Vulkan call: every function except
 * the four below is the next layer's.
 * The manifest enables the layer only with VASHIM_ENABLE=1 in the environment (VASHIM_DISABLE=1 turns it off again).
 *
 * SPDX-License-Identifier: MIT
 */
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#define EXPORT __attribute__((visibility("default")))

int vashim_got_patch(const char *when);

/* The next layer's entry points per instance and device, keyed by the loader's dispatch table pointer, which is the
 * first word of every dispatchable handle. The tables grow as needed: a slot limit would make a successful
 * vkCreateInstance or vkCreateDevice fail. */
typedef struct {
    void *key;
    VkInstance instance; /* instances only; a physical device shares its instance's key */
    PFN_vkGetInstanceProcAddr gipa;
    PFN_vkGetDeviceProcAddr gdpa;
    PFN_vkDestroyInstance destroy_instance;
    PFN_vkDestroyDevice destroy_device;
} link_slot;

typedef struct {
    link_slot *s;
    size_t n;
} link_table;

static link_table inst, dev;
static pthread_mutex_t lm = PTHREAD_MUTEX_INITIALIZER;

static void *key_of(const void *handle) { return *(void *const *)handle; }

static link_slot *find(link_table *t, void *key)
{
    for (size_t i = 0; i < t->n; i++)
        if (t->s[i].key == key)
            return &t->s[i];
    return NULL;
}

/* 0 only if the table could not grow. */
static int put(link_table *t, const link_slot *v)
{
    pthread_mutex_lock(&lm);
    link_slot *s = find(t, NULL);
    if (!s) {
        size_t n = t->n ? 2 * t->n : 16;
        link_slot *g = realloc(t->s, n * sizeof *g);
        if (g) {
            memset(g + t->n, 0, (n - t->n) * sizeof *g);
            s = g + t->n;
            t->s = g;
            t->n = n;
        }
    }
    if (s)
        *s = *v;
    pthread_mutex_unlock(&lm);
    return s != NULL;
}

static link_slot get(link_table *t, void *key, int remove)
{
    link_slot r = { 0 };
    pthread_mutex_lock(&lm);
    link_slot *s = find(t, key);
    if (s) {
        r = *s;
        if (remove)
            memset(s, 0, sizeof *s);
    }
    pthread_mutex_unlock(&lm);
    return r;
}

static const void *chain_info(const void *next, VkStructureType type, int func)
{
    for (const VkBaseInStructure *p = next; p; p = p->pNext)
        if (p->sType == type && ((const VkLayerInstanceCreateInfo *)p)->function == func)
            return p;
    return NULL;
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a,
                                                     VkInstance *out)
{
    VkLayerInstanceCreateInfo *li =
        (VkLayerInstanceCreateInfo *)chain_info(ci->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO,
                                                VK_LAYER_LINK_INFO);
    if (!li || !li->u.pLayerInfo)
        return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr next = li->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    li->u.pLayerInfo = li->u.pLayerInfo->pNext;
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)next(VK_NULL_HANDLE, "vkCreateInstance");
    if (!create)
        return VK_ERROR_INITIALIZATION_FAILED;
    vashim_got_patch("create_instance");
    VkResult r = create(ci, a, out);
    if (r != VK_SUCCESS)
        return r;
    vashim_got_patch("instance_created");
    link_slot s = { .key = key_of(*out), .instance = *out, .gipa = next,
                    .destroy_instance = (PFN_vkDestroyInstance)next(*out, "vkDestroyInstance") };
    if (!put(&inst, &s)) { /* out of memory: the instance cannot be served, so it is not handed out */
        if (s.destroy_instance)
            s.destroy_instance(*out, a);
        *out = VK_NULL_HANDLE;
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyInstance(VkInstance instance, const VkAllocationCallbacks *a)
{
    if (!instance)
        return;
    link_slot s = get(&inst, key_of(instance), 1);
    if (s.destroy_instance)
        s.destroy_instance(instance, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci,
                                                   const VkAllocationCallbacks *a, VkDevice *out)
{
    VkLayerDeviceCreateInfo *li = (VkLayerDeviceCreateInfo *)chain_info(
        ci->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO, VK_LAYER_LINK_INFO);
    if (!li || !li->u.pLayerInfo)
        return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr next_gipa = li->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr next_gdpa = li->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    li->u.pLayerInfo = li->u.pLayerInfo->pNext;
    link_slot is = get(&inst, key_of(pd), 0);
    PFN_vkCreateDevice create = (PFN_vkCreateDevice)next_gipa(is.instance, "vkCreateDevice");
    if (!create)
        return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = create(pd, ci, a, out);
    if (r != VK_SUCCESS)
        return r;
    vashim_got_patch("device_created");
    link_slot s = { .key = key_of(*out), .gdpa = next_gdpa,
                    .destroy_device = (PFN_vkDestroyDevice)next_gdpa(*out, "vkDestroyDevice") };
    if (!put(&dev, &s)) {
        if (s.destroy_device)
            s.destroy_device(*out, a);
        *out = VK_NULL_HANDLE;
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL DestroyDevice(VkDevice device, const VkAllocationCallbacks *a)
{
    if (!device)
        return;
    link_slot s = get(&dev, key_of(device), 1);
    if (s.destroy_device)
        s.destroy_device(device, a);
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vashim_GetDeviceProcAddr(VkDevice device, const char *name)
{
    if (!strcmp(name, "vkGetDeviceProcAddr"))
        return (PFN_vkVoidFunction)vashim_GetDeviceProcAddr;
    if (!strcmp(name, "vkDestroyDevice"))
        return (PFN_vkVoidFunction)DestroyDevice;
    if (!device)
        return NULL;
    link_slot s = get(&dev, key_of(device), 0);
    return s.gdpa ? s.gdpa(device, name) : NULL;
}

EXPORT VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vashim_GetInstanceProcAddr(VkInstance instance, const char *name)
{
    if (!strcmp(name, "vkGetInstanceProcAddr"))
        return (PFN_vkVoidFunction)vashim_GetInstanceProcAddr;
    if (!strcmp(name, "vkCreateInstance"))
        return (PFN_vkVoidFunction)CreateInstance;
    if (!strcmp(name, "vkDestroyInstance"))
        return (PFN_vkVoidFunction)DestroyInstance;
    if (!strcmp(name, "vkCreateDevice"))
        return (PFN_vkVoidFunction)CreateDevice;
    if (!strcmp(name, "vkGetDeviceProcAddr"))
        return (PFN_vkVoidFunction)vashim_GetDeviceProcAddr;
    if (!strcmp(name, "vkDestroyDevice"))
        return (PFN_vkVoidFunction)DestroyDevice;
    if (!instance)
        return NULL;
    link_slot s = get(&inst, key_of(instance), 0);
    return s.gipa ? s.gipa(instance, name) : NULL;
}

EXPORT VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v)
{
    if (!v || v->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT)
        return VK_ERROR_INITIALIZATION_FAILED;
    if (v->loaderLayerInterfaceVersion > 2)
        v->loaderLayerInterfaceVersion = 2;
    if (v->loaderLayerInterfaceVersion >= 2) {
        v->pfnGetInstanceProcAddr = vashim_GetInstanceProcAddr;
        v->pfnGetDeviceProcAddr = vashim_GetDeviceProcAddr;
        v->pfnGetPhysicalDeviceProcAddr = NULL;
    }
    return VK_SUCCESS;
}
