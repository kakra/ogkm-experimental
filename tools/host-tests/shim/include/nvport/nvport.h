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
#define portMemSet(p, v, n) memset((p), (v), (n))
#define portMemCopy(dst, dstSize, src, srcSize) memcpy((dst), (src), (srcSize))
#define portMemCmp(a, b, n) memcmp((a), (b), (n))
#define portMemInitialize() ((void)0)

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

/* Utilities */
static inline NvBool portUtilIsPowerOfTwo(NvU64 x) { return x != 0 && (x & (x - 1)) == 0; }
static inline NvU32 portUtilCountLeadingZeros64(NvU64 x) { return x ? (NvU32)__builtin_clzll(x) : 64; }
static inline NvU32 portUtilCountTrailingZeros64(NvU64 x) { return x ? (NvU32)__builtin_ctzll(x) : 64; }

#ifdef __cplusplus
}
#endif

#endif
