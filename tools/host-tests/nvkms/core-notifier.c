/*
 * The wait for an EVO core notifier (EvoCheckNotifier() in nvkms-dma.c), cut
 * out of the driver, on a simulated clock: nvkms_yield() lets 1 ms pass, the
 * core channel's GET follows a script, and the notifier is set done at a
 * given time or never.
 *
 * The wait ends when the notifier is done, when GET has reached PUT for the
 * short timeout (lost notification, upstream), or when the channel made no
 * progress for the stuck timeout (gave up). Checked:
 *
 *  - GET stopped below PUT: the wait gives up after the stuck timeout;
 *  - GET moves slowly and the notifier comes late: no give up;
 *  - GET switches between two values without getting closer to PUT: the
 *    wait must give up within a bounded time too, not restart its timeout
 *    on every change.
 *
 * usage: core-notifier   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
//@ covers "nvkms: stop waiting for a core notifier when the core channel stops"
//@ covers "nvkms: only give up on a core notifier when GET stops moving"
//@ covers "nvkms: bound the whole wait for a core notifier"
//@ extract notifier src/nvidia-modeset/src/nvkms-dma.c macro:NV_EVO_NOTIFIER_SHORT_TIMEOUT_USEC macro:NV_EVO_NOTIFIER_STUCK_TIMEOUT_USEC EvoWriteNotifier EvoCheckNotifier
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvtypes.h"
#include "nvmisc.h"

#ifndef TRUE
#define TRUE  NV_TRUE
#define FALSE NV_FALSE
#endif
#define nvAssert(x) do { if (!(x)) { fprintf(stderr, "FAIL: assertion %s\n", #x); exit(1); } } while (0)

enum { EVO_LOG_WARN, EVO_LOG_ERROR };

typedef struct { NvU32 put_offset; } NVDmaBufferEvoRec, *NVDmaBufferEvoPtr;
typedef struct { NVDmaBufferEvoRec pb; struct { void *cpuAddress; } notifierDma; } NVEvoChannelRec;
typedef struct { NVEvoChannelRec *core; } NVDevEvoRec, *NVDevEvoPtr;
typedef struct { NvU32 displayOwner; NVDevEvoPtr pDevEvo; } NVDispEvoRec;

/* The simulated world */
static NvU64 now_us;
static NvU64 done_at_us;           /* the notifier is set done then (0: never) */
static NvU32 (*get_script)(NvU64 us);
static volatile NvU32 notifier[4];
static unsigned warn_logs, error_logs;
static unsigned long yields;
static jmp_buf endless;

static NvU32 EvoCoreReadGet(NVDmaBufferEvoPtr p)
{
    (void)p;
    return get_script(now_us);
}

static NvBool
nvExceedsTimeoutUSec(const NVDevEvoRec *pDevEvo, NvU64 *pStartTime, NvU64 timeout)
{
    (void)pDevEvo;
    if (*pStartTime == 0)
    {
        *pStartTime = now_us;
        return NV_FALSE;
    }
    return now_us - *pStartTime > timeout;
}

static void
nvEvoLogDisp(const NVDispEvoRec *pDispEvo, int level, const char *fmt, ...)
{
    (void)pDispEvo; (void)fmt;
    if (level == EVO_LOG_ERROR)
        error_logs++;
    else
        warn_logs++;
}

static void
nvkms_yield(void)
{
    now_us += 1000;
    yields++;
    if (done_at_us != 0 && now_us >= done_at_us)
        notifier[0] = 1;
    /* A wait that never ends: stop the test */
    if (yields > 3600000ul)
        longjmp(endless, 1);
}

#include "notifier.inc"

#define PUT 0x1000

static NvU32 get_stopped(NvU64 us) { (void)us; return 0x200; }
static NvU32 get_slow(NvU64 us) { return (NvU32)(0x100 + (us / 2000000) * 4); }
static NvU32 get_toggling(NvU64 us) { return (us / 1000) % 2 ? 0x200 : 0x208; }
static NvU32 get_toggling_slow(NvU64 us) { return (us / 5000000) % 2 ? 0x200 : 0x208; }

static unsigned long failures;

static void
run(const char *what, NvU32 (*script)(NvU64), NvU64 doneAtUs, NvU64 maxUs, int wantGiveUp)
{
    static NVDmaBufferEvoRec dummy;
    static NVEvoChannelRec core;
    static NVDevEvoRec dev;
    static NVDispEvoRec disp;
    NvBool ret;

    (void)dummy;
    memset((void *)notifier, 0, sizeof(notifier));
    core.pb.put_offset = PUT;
    core.notifierDma.cpuAddress = (void *)notifier;
    dev.core = &core;
    disp.pDevEvo = &dev;
    now_us = 1;
    yields = 0;
    warn_logs = error_logs = 0;
    get_script = script;
    done_at_us = doneAtUs;

    if (setjmp(endless))
    {
        fprintf(stderr, "FAIL %s: still waiting after %llu s\n", what,
                (unsigned long long)(now_us / 1000000));
        failures++;
        return;
    }
    ret = EvoCheckNotifier(&disp, 0, 0, 0, 1, NV_TRUE);
    if (!ret || now_us > maxUs || (int)(error_logs != 0) != wantGiveUp)
    {
        fprintf(stderr, "FAIL %s: returned %d after %llu ms, gave up %u time(s), expected %s "
                "within %llu ms\n", what, ret, (unsigned long long)(now_us / 1000), error_logs,
                wantGiveUp ? "to give up" : "not to give up", (unsigned long long)(maxUs / 1000));
        failures++;
    }
}

int
main(void)
{
    /* Stuck timeout 10 s, one yield 1 ms */
    run("GET stopped", get_stopped, 0, 11000000, 1);
    run("GET slow, notifier at 30 s", get_slow, 30000000, 31000000, 0);
    run("GET toggling every 1 ms", get_toggling, 0, 60000000, 1);
    run("GET toggling every 5 s", get_toggling_slow, 0, 60000000, 1);

    printf("core notifier: 4 waits checked\n");
    if (failures)
    {
        fprintf(stderr, "%lu failure(s)\n", failures);
        return 1;
    }
    return 0;
}
