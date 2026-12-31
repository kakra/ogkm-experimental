/*
 * Host implementation of the stand-ins in shim/include: memory from malloc,
 * locks that only record their state, and the assertion handler.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>

#include "nvport/nvport.h"
#include "utils/nvassert.h"

void (*host_spinlock_release_hook)(PORT_SPINLOCK *l);

static void
host_fail(const char *what, const void *lock)
{
    fprintf(stderr, "FAIL: %s (lock %p)\n", what, lock);
    abort();
}

void
host_assert_failed(const char *expr, const char *file, int line)
{
    fprintf(stderr, "FAIL: driver assertion %s at %s:%d\n", expr, file, line);
    abort();
}

void *
portMemAllocNonPaged(NvLength size)
{
    return malloc(size ? size : 1);
}

void
portMemFree(void *p)
{
    free(p);
}

NV_STATUS
portSyncSpinlockInitialize(PORT_SPINLOCK *l)
{
    l->held = 0;
    l->name = NULL;
    return NV_OK;
}

void
portSyncSpinlockDestroy(PORT_SPINLOCK *l)
{
    if (l->held)
        host_fail("spinlock destroyed while held", l);
}

void
portSyncSpinlockAcquire(PORT_SPINLOCK *l)
{
    if (l->held)
        host_fail("spinlock acquired twice", l);
    l->held = 1;
}

void
portSyncSpinlockRelease(PORT_SPINLOCK *l)
{
    if (!l->held)
        host_fail("spinlock released without acquire", l);
    l->held = 0;
    if (host_spinlock_release_hook != NULL)
        host_spinlock_release_hook(l);
}

NV_STATUS
portSyncMutexInitialize(PORT_MUTEX *m)
{
    m->held = 0;
    m->name = NULL;
    return NV_OK;
}

void
portSyncMutexDestroy(PORT_MUTEX *m)
{
    if (m->held)
        host_fail("mutex destroyed while held", m);
}

void
portSyncMutexAcquire(PORT_MUTEX *m)
{
    if (m->held)
        host_fail("mutex acquired twice (single threaded: deadlock)", m);
    m->held = 1;
}

void
portSyncMutexRelease(PORT_MUTEX *m)
{
    if (!m->held)
        host_fail("mutex released without acquire", m);
    m->held = 0;
}

NV_STATUS
portSyncRwLockInitialize(PORT_RWLOCK *l)
{
    l->readers = 0;
    l->writer = 0;
    return NV_OK;
}

void
portSyncRwLockDestroy(PORT_RWLOCK *l)
{
    if (l->readers || l->writer)
        host_fail("rwlock destroyed while held", l);
}

void
portSyncRwLockAcquireRead(PORT_RWLOCK *l)
{
    if (l->writer)
        host_fail("rwlock read while written (single threaded: deadlock)", l);
    l->readers++;
}

void
portSyncRwLockReleaseRead(PORT_RWLOCK *l)
{
    if (l->readers <= 0)
        host_fail("rwlock read release without acquire", l);
    l->readers--;
}

void
portSyncRwLockAcquireWrite(PORT_RWLOCK *l)
{
    if (l->writer || l->readers)
        host_fail("rwlock written while held (single threaded: deadlock)", l);
    l->writer = 1;
}

void
portSyncRwLockReleaseWrite(PORT_RWLOCK *l)
{
    if (!l->writer)
        host_fail("rwlock write release without acquire", l);
    l->writer = 0;
}

#include <sys/wait.h>
#include <unistd.h>

#include "host_case.h"

int
host_case(const char *name, void (*fn)(void *), void *arg)
{
    pid_t pid;
    int status;

    fflush(NULL);
    pid = fork();
    if (pid < 0)
    {
        perror("fork");
        return 1;
    }
    if (pid == 0)
    {
        fn(arg);
        fflush(NULL);
        _exit(0);
    }
    if (waitpid(pid, &status, 0) < 0)
    {
        perror("waitpid");
        return 1;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        return 0;
    if (WIFSIGNALED(status))
        fprintf(stderr, "case %s: killed by signal %d\n", name, WTERMSIG(status));
    else
        fprintf(stderr, "case %s: exit %d\n", name, WEXITSTATUS(status));
    return 1;
}
