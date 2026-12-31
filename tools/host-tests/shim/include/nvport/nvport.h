/*
 * Host stand-in for the NvPort library of the RM: memory, locks, atomics and
 * bit utilities, enough for the driver files the host tests compile.
 *
 * The locks are not real locks. The tests are single threaded; a lock records
 * whether it is held, so that a test can check the lock discipline (a second
 * acquire or a release without acquire fails at once), and a spinlock release
 * can call a hook that runs other operations in between, to replay races at
 * the points where the driver drops a lock.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_NVPORT_H
#define HOST_TESTS_NVPORT_H

#include <stddef.h>
#include <string.h>

#include "nvtypes.h"
#include "nvstatus.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_ATOMIC volatile
#define PORT_UNREFERENCED_VARIABLE(x) ((void)(x))

/* Memory */
void *portMemAllocNonPaged(NvLength size);
void portMemFree(void *p);
/* While set and returning nonzero, portMemAllocNonPaged() fails. */
extern int (*host_nonpaged_alloc_fail)(NvLength size);
#define portMemSet(p, v, n) memset((p), (v), (n))
#define portMemCopy(dst, dstSize, src, srcSize) memcpy((dst), (src), (srcSize))
#define portMemCmp(a, b, n) memcmp((a), (b), (n))
#define portMemInitialize() ((void)0)

/*
 * Allocator objects: every allocation goes through host_port_alloc(), which
 * fails while host_port_alloc_fail says so. A test sets it to inject
 * allocation failures at chosen points.
 */
typedef struct PORT_MEM_ALLOCATOR PORT_MEM_ALLOCATOR;
struct PORT_MEM_ALLOCATOR
{
    unsigned long live;     /* allocations not yet freed */
};
extern int (*host_port_alloc_fail)(PORT_MEM_ALLOCATOR *pAlloc, NvLength length);
void *host_port_alloc(PORT_MEM_ALLOCATOR *pAlloc, NvLength length);
void host_port_free(PORT_MEM_ALLOCATOR *pAlloc, void *p);
#define PORT_ALLOC(pAlloc, length) host_port_alloc((pAlloc), (length))
#define PORT_FREE(pAlloc, pMem) host_port_free((pAlloc), (pMem))

/* The containers keep their consistency checks of checked builds. */
#ifndef PORT_IS_CHECKED_BUILD
#define PORT_IS_CHECKED_BUILD 1
#endif
void host_breakpoint(const char *file, int line);
#define PORT_BREAKPOINT() host_breakpoint(__FILE__, __LINE__)
#define PORT_BREAKPOINT_CHECKED() PORT_BREAKPOINT()
#define PORT_DUMP_STACK() ((void)0)

/* Locks */
typedef struct PORT_SPINLOCK
{
    int held;
    const char *name;
} PORT_SPINLOCK;

typedef struct PORT_MUTEX
{
    int held;
    const char *name;
} PORT_MUTEX;

typedef struct PORT_RWLOCK
{
    int readers;
    int writer;
} PORT_RWLOCK;

#define portSyncSpinlockSize sizeof(PORT_SPINLOCK)
#define portSyncMutexSize    sizeof(PORT_MUTEX)
#define portSyncRwLockSize   sizeof(PORT_RWLOCK)

NV_STATUS portSyncSpinlockInitialize(PORT_SPINLOCK *l);
void portSyncSpinlockDestroy(PORT_SPINLOCK *l);
void portSyncSpinlockAcquire(PORT_SPINLOCK *l);
void portSyncSpinlockRelease(PORT_SPINLOCK *l);

NV_STATUS portSyncMutexInitialize(PORT_MUTEX *m);
void portSyncMutexDestroy(PORT_MUTEX *m);
void portSyncMutexAcquire(PORT_MUTEX *m);
void portSyncMutexRelease(PORT_MUTEX *m);

NV_STATUS portSyncRwLockInitialize(PORT_RWLOCK *l);
void portSyncRwLockDestroy(PORT_RWLOCK *l);
void portSyncRwLockAcquireRead(PORT_RWLOCK *l);
void portSyncRwLockReleaseRead(PORT_RWLOCK *l);
void portSyncRwLockAcquireWrite(PORT_RWLOCK *l);
void portSyncRwLockReleaseWrite(PORT_RWLOCK *l);

/*
 * Called after every spinlock release, with the lock already free. NULL by
 * default. A hook must not release a lock it did not take.
 */
extern void (*host_spinlock_release_hook)(PORT_SPINLOCK *l);

/* Atomics, single threaded */
static inline NvSPtr portAtomicGetSize(volatile NvSPtr *p) { return *p; }
static inline void portAtomicSetSize(volatile NvSPtr *p, NvSPtr v) { *p = v; }
static inline NvBool portAtomicCompareAndSwapSize(volatile NvSPtr *p, NvSPtr newv, NvSPtr oldv)
{
    if (*p != oldv)
        return NV_FALSE;
    *p = newv;
    return NV_TRUE;
}
static inline NvU32 portAtomicIncrementU32(volatile NvU32 *p) { return ++*p; }
static inline NvU32 portAtomicDecrementU32(volatile NvU32 *p) { return --*p; }
static inline NvU64 portAtomicExIncrementU64(volatile NvU64 *p) { return ++*p; }
static inline NvU64 portAtomicExGetU64(volatile NvU64 *p) { return *p; }

/* Safe arithmetic */
static inline NvBool portSafeAddU64(NvU64 a, NvU64 b, NvU64 *pRes)
{
    return !__builtin_add_overflow(a, b, pRes);
}
static inline NvBool portSafeMulU64(NvU64 a, NvU64 b, NvU64 *pRes)
{
    return !__builtin_mul_overflow(a, b, pRes);
}

/* Utilities */
static inline NvBool portUtilIsPowerOfTwo(NvU64 x) { return x != 0 && (x & (x - 1)) == 0; }
static inline NvU32 portUtilCountLeadingZeros64(NvU64 x) { return x ? (NvU32)__builtin_clzll(x) : 64; }
static inline NvU32 portUtilCountTrailingZeros64(NvU64 x) { return x ? (NvU32)__builtin_ctzll(x) : 64; }

#ifdef __cplusplus
}
#endif

#endif
