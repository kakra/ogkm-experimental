/*
 * CPU test of the vashim shim (vashim.c built with -DVASHIM_TEST) against a small model of RM's DMA mapping rules:
 * one VA per VA object (its base), a map into a VA object that already holds a mapping is refused with
 * NV_ERR_INVALID_ARGUMENT (0x1f), an unmap at a VA with no mapping fails with NV_ERR_OBJECT_NOT_FOUND (0x57), a free
 * drops the mappings of the freed object. The calls are those of the first collision traced in the game (handles and
 * VAs as recorded), sent through the shim's ioctl().
 *   case 1 (positive)  the driver's unmap uses the temporary VA: the shim must unmap at the real VA, the map succeeds
 *   case 2 (negative)  the driver's unmap uses the real VA: no fix
 *   case 3 (negative)  the stale unmap comes from another thread than the map: no fix, the map is refused as in stock
 *   case 4 (negative)  the remap is of other memory: no fix, refused as in stock
 *   case 5             any other ioctl passes to the kernel unchanged (EBADF on fd -1)
 *   case 6 (positive)  case 1 with every call made as syscall(SYS_ioctl, ...) instead of ioctl()
 *   case 7             other syscalls pass unchanged: getpid matches, close(-1) gives -1/EBADF, an ioctl on fd -1
 *                      through syscall() gives -1/EBADF
 *   case 8            only with -DVASHIM_SITES, the shim built as a shared library and this program linked to it:
 *                      the call sites are found in this program, called the way EXPECT_HOW says ("plt" by default,
 *                      "mem" when this program is built with -fno-plt) through a slot that holds the shim's function,
 *                      and the fixes of cases 1, 11, 13 and 14 are counted at the ioctl() site, case 6 at the syscall()
 *                      site
 *   case 9             the shim's log can be read by its owner only (mode 0600), also when a file of that name was
 *                      left with mode 0644 by an earlier process with this PID, and its START line names the program
 *                      by argv[0] alone, without this program's argument
 *   case 10            a symlink in the log's place (in a child process, so with another PID) is refused: the file
 *                      it points to gets no log lines and keeps its mode
 *   case 11 (positive) the kernel normalizes a shifted full unmap (ogkm fix dma_unmap_shift_normalized, announced in
 *                      the fix_hits file the test names): the shim drops that mapping too, so after a remap the
 *                      object still counts one mapping and the stale-unmap pattern of case 1 is fixed
 *   case 12 (negative) case 1's pattern while another thread's unmap of R is still in the kernel (held in the model):
 *                      the shim's state of R may be stale, so no fix (counted as skipped); the map is refused as in
 *                      stock and does not wait
 *   case 13 (positive) case 1 in a thread whose corrective unmap, and then its remap, are held in the model: another
 *                      thread's unmap of R waits until the remap returned, then passes; the fix and the remap succeed
 *   case 14            case 13, but the waiting thread is cancelled while it waits at the gate: the fixing thread still
 *                      finishes (a thread cancelled inside the shim left its lock held)
 * usage: test-vashim LOGDIR   (exit 0 = all cases pass)
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Andrew Kapica
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

unsigned long long vashim_test_skipped_busy(void); /* vashim.c, built with -DVASHIM_TEST */

#define NV_IOC(nr, size) ((3ul << 30) | ((unsigned long)(size) << 16) | ((unsigned long)'F' << 8) | (nr))

typedef struct { uint32_t hRoot, hObjectParent, hObjectOld, status; } nvos00;
typedef struct {
    uint32_t hClient, hDevice, hDma, hMemory;
    uint64_t offset, length;
    uint32_t flags, flags2, kindOverride;
    uint64_t dmaOffset;
    uint32_t status;
} nvos46;
typedef struct {
    uint32_t hClient, hDevice, hDma, hMemory, flags;
    uint64_t dmaOffset, size;
    uint32_t status;
} nvos47;

#define CL 0xc1d0008bu
#define DEV 0xbeef0003u
#define R 0xcaf005c1u  /* the real VA object */
#define TMP 0xcaf005c5u /* the temporary VA object */
#define VA_R 0x224000000ull
#define VA_T 0x2275c0000ull
#define LEN 0x24e0000ull

/* ---- model of RM ---- */
static struct { uint32_t dma, mem; uint64_t va; int used; } m[16];
/* volatile: main() reads and sets these around ioctl()/syscall() calls, which glibc declares leaf (__THROW), so the
 * compiler may assume those calls never reach vashim_test_raw() in this file and keep the values in registers. */
static volatile int unmaps_at_real; /* successful unmaps at VA_R in R */
static volatile int normalize;      /* 1: an unmap of the full length up to 64 KiB above a mapping's start unmaps it
                                     * (case 11) */
static pthread_mutex_t mm = PTHREAD_MUTEX_INITIALIZER; /* the model is called from several threads (cases 12, 13) */

/* Cases 12 and 13 hold one request in the model, before it takes mm, until the test releases it. */
#define VA_Q (VA_T + 0x200000ull) /* case 12: an unmap at this VA is held */
#define VA_P (VA_T + 0x100000ull) /* case 13: the probe unmap's VA */
static pthread_mutex_t hm = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t hc = PTHREAD_COND_INITIALIZER;
static int hold_q, hold_fix, hold_remap, held, released, probe_seen;

/* Holds the calling request until release() raised `released` to its stage: stage 1 for the first held request,
 * stage 2 for case 13's remap. */
static void hold(int stage)
{
    pthread_mutex_lock(&hm);
    held = stage;
    pthread_cond_broadcast(&hc);
    while (released < stage)
        pthread_cond_wait(&hc, &hm);
    pthread_mutex_unlock(&hm);
}

static long model(int fd, unsigned long req, void *arg);

static uint64_t base_of(uint32_t dma) { return dma == R ? VA_R : VA_T; }

long vashim_test_raw(int fd, unsigned long req, void *arg)
{
    pthread_mutex_lock(&hm);
    int h = 0;
    if (req == NV_IOC(0x58, sizeof(nvos47)) && hold_q && ((nvos47 *)arg)->dmaOffset == VA_Q)
        h = 1;
    if (req == NV_IOC(0x58, sizeof(nvos47)) && hold_fix && ((nvos47 *)arg)->hDma == R &&
        ((nvos47 *)arg)->dmaOffset == VA_R)
        h = 1;
    if (req == NV_IOC(0x57, sizeof(nvos46)) && hold_remap && ((nvos46 *)arg)->hDma == R) {
        h = 2;
        hold_remap = 0;
    }
    if (req == NV_IOC(0x58, sizeof(nvos47)) && ((nvos47 *)arg)->dmaOffset == VA_P)
        probe_seen++;
    pthread_mutex_unlock(&hm);
    if (h)
        hold(h);
    pthread_mutex_lock(&mm);
    long r = model(fd, req, arg);
    int e = errno;
    pthread_mutex_unlock(&mm);
    errno = e;
    return r;
}

static long model(int fd, unsigned long req, void *arg)
{
    if (req == NV_IOC(0x57, sizeof(nvos46))) {
        nvos46 *p = arg;
        for (int i = 0; i < 16; i++)
            if (m[i].used && m[i].dma == p->hDma) {
                p->status = 0x1f;
                return 0;
            }
        for (int i = 0; i < 16; i++)
            if (!m[i].used) {
                m[i].used = 1;
                m[i].dma = p->hDma;
                m[i].mem = p->hMemory;
                m[i].va = base_of(p->hDma);
                p->dmaOffset = m[i].va;
                p->status = 0;
                return 0;
            }
        p->status = 0x51; /* model full */
        return 0;
    }
    if (req == NV_IOC(0x58, sizeof(nvos47))) {
        nvos47 *p = arg;
        for (int i = 0; i < 16; i++)
            if (m[i].used && m[i].dma == p->hDma &&
                (m[i].va == p->dmaOffset || (normalize && p->size == LEN && p->dmaOffset > m[i].va &&
                                             p->dmaOffset - m[i].va < 0x10000))) {
                m[i].used = 0;
                p->status = 0;
                if (p->hDma == R && p->dmaOffset == VA_R)
                    unmaps_at_real++;
                return 0;
            }
        p->status = 0x57;
        return 0;
    }
    if (req == NV_IOC(0x29, sizeof(nvos00))) {
        nvos00 *p = arg;
        for (int i = 0; i < 16; i++)
            if (m[i].used && (m[i].dma == p->hObjectOld || m[i].mem == p->hObjectOld))
                m[i].used = 0;
        p->status = 0;
        return 0;
    }
    (void)fd;
    errno = ENOTTY; /* the model knows no other NVIDIA escape */
    return -1;
}

/* ---- driver-side calls, as in the trace ---- */
static int use_syscall; /* 1: send them as syscall(SYS_ioctl, ...), the shim's other entry */

/* Case 8 expects one ioctl() and one syscall() call site for all calls: not inlined, and no tail call (a jmp to
 * syscall() would leave the return address in each caller of nv_call()). */
__attribute__((noinline)) static long nv_call(unsigned long cmd, void *p)
{
    long r = use_syscall ? syscall(SYS_ioctl, 9, cmd, p) : ioctl(9, cmd, p);
    __asm__ volatile("" : "+r"(r));
    return r;
}

static uint32_t map(uint32_t dma, uint32_t mem, uint32_t flags, uint64_t *va)
{
    nvos46 p = { .hClient = CL, .hDevice = DEV, .hDma = dma, .hMemory = mem, .offset = 0, .length = LEN,
                 .flags = flags };
    if (nv_call(NV_IOC(0x57, sizeof p), &p) != 0)
        return 0xdead;
    if (va)
        *va = p.dmaOffset;
    return p.status;
}

static uint32_t unmap_sz(uint32_t dma, uint64_t va, uint64_t size)
{
    nvos47 p = { .hClient = CL, .hDevice = DEV, .hDma = dma, .dmaOffset = va, .size = size };
    return nv_call(NV_IOC(0x58, sizeof p), &p) != 0 ? 0xdead : p.status;
}

static uint32_t unmap(uint32_t dma, uint64_t va) { return unmap_sz(dma, va, 0); }

static uint32_t free_obj(uint32_t obj)
{
    nvos00 p = { .hRoot = CL, .hObjectParent = DEV, .hObjectOld = obj };
    return nv_call(NV_IOC(0x29, sizeof p), &p) != 0 ? 0xdead : p.status;
}

/* GameThread's relocation: memory MEM goes through the temporary object into R at VA_R. */
static void relocate(uint32_t mem)
{
    map(R, 0x2de, 0x200, NULL);
    map(TMP, mem, 0x208, NULL);
    unmap(R, VA_R);
    unmap(TMP, VA_T);
    free_obj(TMP);
    map(R, mem, 0, NULL);
    unmap(TMP, VA_R); /* the redundant unmap seen in 17/88 collisions: fails, harmless */
}

static void *stale_unmap_thread(void *a)
{
    (void)a;
    unmap(R, VA_T);
    return NULL;
}

static void *held_unmap_thread(void *a) /* case 12 (a map would disarm R before the gate is checked) */
{
    (void)a;
    unmap(R, VA_Q);
    return NULL;
}

static uint32_t fix_st;
static uint64_t fix_va;
static void *fixing_thread(void *a) /* case 13: case 1's stale unmap and remap, from one thread */
{
    (void)a;
    unmap(R, VA_T);
    fix_st = map(R, 0x2a5, 0x40000208, &fix_va);
    return NULL;
}

static void *probe_thread(void *a) /* case 13 */
{
    (void)a;
    unmap(R, VA_P);
    return NULL;
}

static void wait_held(int stage)
{
    pthread_mutex_lock(&hm);
    while (held < stage)
        pthread_cond_wait(&hc, &hm);
    pthread_mutex_unlock(&hm);
}

static void release(int stage)
{
    pthread_mutex_lock(&hm);
    released = stage;
    pthread_cond_broadcast(&hc);
    pthread_mutex_unlock(&hm);
}

static void hold_reset(void)
{
    pthread_mutex_lock(&hm);
    hold_q = hold_fix = hold_remap = held = released = probe_seen = 0;
    pthread_mutex_unlock(&hm);
}

static void reset(void)
{
    memset(m, 0, sizeof m);
    unmaps_at_real = 0;
    free_obj(R); /* clears the shim's records of R as well */
}

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        fails++;
}

#ifdef VASHIM_SITES
#ifndef EXPECT_HOW
#define EXPECT_HOW "plt"
#endif
/* case 8: every NVIDIA ioctl of this program goes through nv_call(), so there must be exactly two sites: its ioctl()
 * call and its syscall() call. */
static void check_sites(const char *dir)
{
    for (uint32_t i = 0; i < 8200; i++) /* tracked calls, so that a STATS line and the SITE lines get written */
        free_obj(0x5e000000u + i);
    char path[512], line[1024];
    snprintf(path, sizeof path, "%s/vashim-%d.log", dir, (int)getpid());
    FILE *f = fopen(path, "r");
    int new_i = 0, new_s = 0, new_other = 0, x57_i = 0, x57_s = 0;
    long long fix_i = -1, fix_s = -1;
    while (f && fgets(line, sizeof line, f)) {
        char via[16], obj[200], how[16], sobj[200];
        unsigned long off, soff;
        unsigned long long fixes, u57;
        int shim;
        if (sscanf(line,
                   "SITE_NEW pid %*s tid %*s mono_ns %*s via %15s obj %199s off %lx how %15s slot_off %lx "
                   "slot_points_to %199s slot_is_shim %d",
                   via, obj, &off, how, &soff, sobj, &shim) == 7) {
            int ok = strcmp(obj, "(main)") == 0 && strcmp(how, EXPECT_HOW) == 0 && shim == 1 && soff != 0;
            if (ok && strcmp(via, "ioctl") == 0)
                new_i++;
            else if (ok && strcmp(via, "syscall") == 0)
                new_s++;
            else
                new_other++;
        } else if (sscanf(line,
                          "SITE pid %*s via %15s obj %199s off %lx how %15s maps %*s fixes %llu unmaps_ok %*s "
                          "unmaps_0x57 %llu",
                          via, obj, &off, how, &fixes, &u57) == 6) {
            if (strcmp(via, "ioctl") == 0) {
                fix_i = (long long)fixes;
                x57_i = u57 > 0;
            } else if (strcmp(via, "syscall") == 0) {
                fix_s = (long long)fixes;
                x57_s = u57 > 0;
            }
        }
    }
    if (f)
        fclose(f);
    check(new_i == 1 && new_s == 1 && new_other == 0,
          "case 8: two sites, both in this program, called via " EXPECT_HOW " through a slot holding the shim");
    check(fix_i == 4 && fix_s == 1,
          "case 8: the fixes of cases 1, 11, 13 and 14 counted at the ioctl() site, case 6 at syscall()");
    check(x57_i && x57_s, "case 8: the stale unmaps (0x57) counted at both sites");
}
#endif

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s LOGDIR\n", argv[0]);
        return 2;
    }
    setenv("NDX12_VASHIM_LOG", argv[1], 1);
    /* case 11 needs the shim to see the kernel fix; read once, at the first tracked call */
    char fixhits[512];
    snprintf(fixhits, sizeof fixhits, "%s/fix_hits", argv[1]);
    FILE *fh = fopen(fixhits, "w");
    if (fh) {
        fputs("# fix count bytes last_ns now_ns=1\ndma_unmap_shift_normalized 0 0 0\n", fh);
        fclose(fh);
    }
    setenv("VASHIM_TEST_FIX_HITS", fixhits, 1);
    uint64_t va = 0;
    uint32_t st;
    char path[512], target[512];
    snprintf(path, sizeof path, "%s/vashim-%d.log", argv[1], (int)getpid());

    /* case 10, started before the shim has opened any log: the child's log name is a symlink to a 0644 file */
    char rel[64]; /* the symlink's content: resolved from the link's directory, so the target's name alone */
    snprintf(rel, sizeof rel, "symlink-target-%d", (int)getpid());
    snprintf(target, sizeof target, "%s/%s", argv[1], rel);
    int tf = open(target, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (tf >= 0) {
        if (fchmod(tf, 0644) != 0)
            perror(target);
        close(tf);
    }
    pid_t child = fork();
    if (child == 0) {
        char link[512];
        snprintf(link, sizeof link, "%s/vashim-%d.log", argv[1], (int)getpid());
        struct stat a, b;
        int ok = symlink(rel, link) == 0 && stat(link, &a) == 0 && stat(target, &b) == 0 && a.st_dev == b.st_dev &&
                 a.st_ino == b.st_ino;                     /* the link leads to the target */
        _exit(ok && free_obj(0x5f000000u) == 0 ? 0 : 1); /* a tracked call opens the log */
    }

    /* case 9, part: a log file of this name left with mode 0644 by an earlier process */
    tf = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (tf >= 0) {
        if (fchmod(tf, 0644) != 0)
            perror(path);
        close(tf);
    }

    /* case 1: positive */
    reset();
    relocate(0x2a5);
    check(unmap(R, VA_T) == 0x57, "case 1: the driver's unmap at the temporary VA fails (0x57) as in the trace");
    st = map(R, 0x2a5, 0x40000208, &va);
    check(unmaps_at_real == 2, "case 1: the shim unmapped R at its real VA (second unmap at VA_R)");
    check(st == 0 && va == VA_R, "case 1: the remap succeeds at the real VA");

    /* case 2: the driver unmaps correctly */
    reset();
    relocate(0x2a5);
    check(unmap(R, VA_R) == 0, "case 2: the driver's unmap at the real VA succeeds");
    st = map(R, 0x2a5, 0x40000208, &va);
    check(unmaps_at_real == 2 && st == 0, "case 2: no extra unmap, the remap succeeds by itself");

    /* case 3: stale unmap from another thread */
    reset();
    relocate(0x2a5);
    pthread_t th;
    pthread_create(&th, NULL, stale_unmap_thread, NULL);
    pthread_join(th, NULL);
    st = map(R, 0x2a5, 0x40000208, &va);
    check(unmaps_at_real == 1 && st == 0x1f, "case 3: other thread: no fix, the map is refused (0x1f) as in stock");

    /* case 4: remap of other memory */
    reset();
    relocate(0x2a5);
    unmap(R, VA_T);
    st = map(R, 0x777, 0x40000208, &va);
    check(unmaps_at_real == 1 && st == 0x1f, "case 4: other memory: no fix, the map is refused (0x1f) as in stock");

    /* case 5: pass-through */
    struct winsize ws;
    errno = 0;
    int rc = ioctl(-1, TIOCGWINSZ, &ws);
    check(rc == -1 && errno == EBADF, "case 5: other ioctls reach the kernel unchanged (EBADF on fd -1)");

    /* case 6: case 1 through syscall() */
    use_syscall = 1;
    reset();
    relocate(0x2a5);
    check(unmap(R, VA_T) == 0x57, "case 6: syscall(): the driver's unmap at the temporary VA fails (0x57)");
    st = map(R, 0x2a5, 0x40000208, &va);
    check(unmaps_at_real == 2 && st == 0 && va == VA_R, "case 6: syscall(): unmapped at the real VA, remap succeeds");
    use_syscall = 0;

    /* case 7: other syscalls */
    check(syscall(SYS_getpid) == (long)getpid(), "case 7: syscall(SYS_getpid) equals getpid()");
    errno = 0;
    long r7 = syscall(SYS_close, -1);
    check(r7 == -1 && errno == EBADF, "case 7: syscall(SYS_close, -1) gives -1 with errno EBADF");
    errno = 0;
    r7 = syscall(SYS_ioctl, -1, TIOCGWINSZ, &ws);
    check(r7 == -1 && errno == EBADF, "case 7: syscall(SYS_ioctl) on fd -1 gives -1 with errno EBADF");

    /* case 11: a normalized shifted full unmap, then case 1's pattern on the same object */
    reset();
    normalize = 1;
    check(map(R, 0x2de, 0x200, &va) == 0 && va == VA_R, "case 11: R mapped at its real VA");
    check(unmap_sz(R, VA_R + 0x1000, LEN) == 0, "case 11: the shifted full unmap succeeds (normalized by the kernel)");
    map(TMP, 0x2a5, 0x208, NULL);
    unmap(TMP, VA_T);
    free_obj(TMP);
    check(map(R, 0x2a5, 0, &va) == 0 && va == VA_R, "case 11: the remap into R succeeds");
    check(unmap(R, VA_T) == 0x57, "case 11: the driver's unmap at the temporary VA fails (0x57)");
    int before = unmaps_at_real;
    st = map(R, 0x2a5, 0x40000208, &va);
    check(unmaps_at_real == before + 1 && st == 0 && va == VA_R,
          "case 11: the shim still tracks R as one mapping: unmapped at the real VA, the remap succeeds");
    normalize = 0;

    /* case 12: another thread's unmap of R is in flight while the armed map arrives */
    reset();
    relocate(0x2a5);
    check(unmap(R, VA_T) == 0x57, "case 12: the driver's unmap at the temporary VA fails (0x57)");
    hold_reset();
    hold_q = 1;
    pthread_t tb;
    pthread_create(&tb, NULL, held_unmap_thread, NULL);
    wait_held(1);
    before = unmaps_at_real;
    unsigned long long skipped = vashim_test_skipped_busy();
    st = map(R, 0x2a5, 0x40000208, &va);
    check(unmaps_at_real == before && st == 0x1f,
          "case 12: a request of R in flight: no fix, the map is refused (0x1f) as in stock, without waiting");
    check(vashim_test_skipped_busy() == skipped + 1, "case 12: the skipped fix is counted (fixes_skipped_busy)");
    release(1);
    pthread_join(tb, NULL);
    hold_reset();

    /* case 13: a request of R arriving while the corrective unmap is in flight waits for it */
    reset();
    relocate(0x2a5);
    hold_reset();
    hold_fix = 1;
    hold_remap = 1;
    pthread_t ta, tc;
    pthread_create(&ta, NULL, fixing_thread, NULL);
    wait_held(1); /* the corrective unmap is in the model */
    pthread_create(&tc, NULL, probe_thread, NULL);
    struct timespec ns = { 0, 200 * 1000 * 1000 };
    nanosleep(&ns, NULL);
    pthread_mutex_lock(&hm);
    int seen = probe_seen;
    pthread_mutex_unlock(&hm);
    check(seen == 0, "case 13: the other thread's unmap of R waits while the corrective unmap is in flight");
    release(1);
    wait_held(2); /* the remap is in the model */
    nanosleep(&ns, NULL);
    pthread_mutex_lock(&hm);
    seen = probe_seen;
    pthread_mutex_unlock(&hm);
    check(seen == 0, "case 13: it still waits while the remap is in flight");
    release(2);
    pthread_join(ta, NULL);
    pthread_join(tc, NULL);
    pthread_mutex_lock(&hm);
    seen = probe_seen;
    pthread_mutex_unlock(&hm);
    check(seen == 1, "case 13: it passes once the remap returned");
    check(unmaps_at_real == 2 && fix_st == 0 && fix_va == VA_R,
          "case 13: unmapped at the real VA, the remap succeeds");
    hold_reset();

    /* case 14: a thread cancelled while it waits at the gate */
    reset();
    relocate(0x2a5);
    hold_reset();
    hold_fix = 1;
    pthread_create(&ta, NULL, fixing_thread, NULL);
    wait_held(1);
    pthread_create(&tc, NULL, probe_thread, NULL);
    nanosleep(&ns, NULL); /* the probe waits at the gate */
    pthread_cancel(tc);
    nanosleep(&ns, NULL);
    release(1);
    struct timespec dl;
    clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += 3;
    int jr = pthread_timedjoin_np(ta, NULL, &dl);
    check(jr == 0 && fix_st == 0 && fix_va == VA_R,
          "case 14: a thread cancelled at the gate does not block the fixing thread, the remap succeeds");
    if (jr != 0) { /* the shim's lock is lost for this process: the later cases would hang */
        printf("TEST_FAIL case 14 deadlocked\n");
        fflush(stdout);
        _exit(1);
    }
    pthread_join(tc, NULL);
    hold_reset();

    /* case 9: the log file */
    char line[1024] = "", want[600];
    struct stat sb;
    check(stat(path, &sb) == 0 && (sb.st_mode & 07777) == 0600,
          "case 9: the log is readable by its owner only (0600), though left with 0644 before");
    FILE *lf = fopen(path, "r");
    if (!lf || !fgets(line, sizeof line, lf))
        line[0] = '\0';
    if (lf)
        fclose(lf);
    snprintf(want, sizeof want, " argv0 %s\n", argv[0]);
    size_t ll = strlen(line), wl = strlen(want);
    check(strncmp(line, "START ", 6) == 0 && ll > wl && strcmp(line + ll - wl, want) == 0,
          "case 9: START ends with argv[0] alone, not the argument");

    /* case 10: the child's symlinked log */
    int cs = -1;
    struct stat ts;
    check(child > 0 && waitpid(child, &cs, 0) == child && WIFEXITED(cs) && WEXITSTATUS(cs) == 0,
          "case 10: the child made the symlink and its tracked call passed");
    check(stat(target, &ts) == 0 && ts.st_size == 0 && (ts.st_mode & 07777) == 0644,
          "case 10: the symlink's target got no log lines and kept its mode (0644)");
#ifdef VASHIM_SITES
    check_sites(argv[1]);
#endif

    printf("%s %d failed\n", fails ? "TEST_FAIL" : "TEST_PASS", fails);
    return fails ? 1 : 0;
}
