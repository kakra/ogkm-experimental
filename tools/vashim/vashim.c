/*
 * vashim: LD_PRELOAD shim for the "can't update VA space" collisions of the NVIDIA user-space driver.
 *
 * It defines ioctl() and syscall() and passes every call to the kernel unchanged, through the raw syscall
 * instruction, so it never calls libc's versions of the functions it replaces. In the game measured, every RM call of
 * the NVIDIA 620.73.04 user-space driver arrived through ioctl(), from libnvidia-glcore and libcuda through their PLT
 * (diagnostic build below); syscall() is covered too, for code that issues ioctls as syscall(SYS_ioctl, ...). For the
 * RM escapes NV_ESC_RM_MAP_MEMORY_DMA, NV_ESC_RM_UNMAP_MEMORY_DMA and NV_ESC_RM_FREE it also feeds the results to the
 * decision core (vashim-core.c). When the core recognises the measured pattern (an unmap that missed because it used
 * a stale VA, followed by the same thread remapping the same memory into the same VA object), the shim first sends
 * that unmap at the mapping's real VA, then the original map. Nothing else is changed.
 *
 * If a map, unmap or free arrives wrapped in NV_ESC_IOCTL_XFER_CMD, the shim cannot follow it, and it stops fixing
 * for the rest of the process (the calls still pass through).
 * Kernel modules with the ogkm fix dma_unmap_shift_normalized (a line of that name in /proc/driver/nvidia/fix_hits)
 * turn a shifted full unmap into an unmap at the mapping's start; the shim then drops that mapping's entry as well
 * (vs_set_shift_normalized), so the object stays fixable. The START line says whether it found the fix (-1: not read
 * yet, then a SHIFT line says it at the first tracked request).
 * Threads: the core decides under one mutex, but the requests themselves go to the kernel outside it. So that no other
 * thread's map or unmap into the same VA object runs between the decision and the corrective unmap, every map and
 * unmap passes a gate per VA object (hashed): a fix is only sent when no other request of that object is in flight
 * (else it is skipped and counted as fixes_skipped_busy), and while it and the original map are sent, new requests of
 * that object wait.
 * Log: NDX12_VASHIM_LOG=<dir> appends to <dir>/vashim-<pid>.log, readable by its owner only (START with the
 * program name, argv[0], but not its arguments; every FIX; STATS every 8192 tracked calls; END). Times are
 * CLOCK_MONOTONIC ns, the clock bpftrace's nsecs uses.
 * Struct layouts: public nvos.h of 620.73.04 (NVOS00, NVOS46, NVOS47), x86_64; ioctl numbers: _IOWR('F', nr, size).
 * build: cc -std=c11 -O2 -fPIC -shared -fvisibility=hidden -o libvashim.so vashim.c vashim-core.c -lpthread
 * Diagnostic build: add -DVASHIM_SITES to also log which code sends the NVIDIA ioctls ("Call sites" below).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Andrew Kapica
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "vashim-core.h"

#define NV_IOC(nr, size) ((3ul << 30) | ((unsigned long)(size) << 16) | ((unsigned long)'F' << 8) | (nr))
#define ESC_FREE 0x29u
#define ESC_MAP 0x57u
#define ESC_UNMAP 0x58u
#define ESC_XFER 0xd3u

typedef struct {
    uint32_t hRoot, hObjectParent, hObjectOld, status;
} nvos00;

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

typedef struct {
    uint32_t cmd, size;
    uint64_t ptr;
} nv_xfer;

_Static_assert(sizeof(nvos00) == 16 && offsetof(nvos00, status) == 12, "NVOS00 layout");
_Static_assert(sizeof(nvos46) == 64 && offsetof(nvos46, flags) == 32 && offsetof(nvos46, dmaOffset) == 48 &&
                   offsetof(nvos46, status) == 56, "NVOS46 layout");
_Static_assert(sizeof(nvos47) == 48 && offsetof(nvos47, dmaOffset) == 24 && offsetof(nvos47, size) == 32 &&
                   offsetof(nvos47, status) == 40, "NVOS47 layout");
_Static_assert(sizeof(nv_xfer) == 16, "nv_ioctl_xfer_t layout");

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static int log_ready; /* not pthread_once: that needs GLIBC_2.34, the shim keeps to older symbols */
static int log_fd = -1;
static uint64_t tracked;
static int xfer_seen;
static int passive; /* another copy of the shim is active in this process (instance_init); set before any call */
/* Gates per VA object, hashed by (client, hDma): requests in flight, and a corrective unmap in flight. A shared bucket
 * only makes a fix skip or a request wait without need. Guarded by mu. */
#define GATES 4096u
static uint32_t gate_busy[GATES];
static uint8_t gate_fixing[GATES];
static pthread_cond_t gate_cv = PTHREAD_COND_INITIALIZER;
static unsigned long long fixes_skipped_busy;
#ifdef VASHIM_SITES
static _Thread_local unsigned long long t_fixes; /* corrective unmaps sent by this thread (on_map) */
static void say_sites(void);
#endif

/* The kernel call itself. Not libc's syscall(): this library defines syscall(), so calling it would recurse. */
static long raw6(long n, long a1, long a2, long a3, long a4, long a5, long a6)
{
    register long r10 __asm__("r10") = a4;
    register long r8 __asm__("r8") = a5;
    register long r9 __asm__("r9") = a6;
    long ret;
    __asm__ volatile("syscall"
                     : "=a"(ret)
                     : "a"(n), "D"(a1), "S"(a2), "d"(a3), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return ret;
}

/* libc's convention: -4095..-1 from the kernel become -1 with errno set. */
static long sys_result(long ret)
{
    if ((unsigned long)ret > -4096ul) {
        errno = (int)-ret;
        return -1;
    }
    return ret;
}

#ifdef VASHIM_TEST /* test-vashim.c puts a model of RM behind the shim's NVIDIA ioctls */
long vashim_test_raw(int fd, unsigned long req, void *arg);
#endif
static long raw(int fd, unsigned long req, void *arg)
{
#ifdef VASHIM_TEST
    if (((req >> 8) & 0xffu) == 'F')
        return vashim_test_raw(fd, req, arg);
#endif
    return sys_result(raw6(SYS_ioctl, fd, (long)req, (long)arg, 0, 0, 0));
}

static unsigned long long mono_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

static uint32_t tid(void) { return (uint32_t)raw6(SYS_gettid, 0, 0, 0, 0, 0, 0); }

static void say(const char *fmt, ...)
{
    if (log_fd < 0)
        return;
    char b[640];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n <= 0)
        return;
    if ((size_t)n >= sizeof b)
        n = (int)sizeof b - 1;
    ssize_t w = write(log_fd, b, (size_t)n); /* one write per line: O_APPEND keeps lines whole */
    (void)w;
}

/* The value of NAME in the environment the process was started with, i.e. what the launch options set; getenv() is
 * only the fallback. */
static int env_at_exec(const char *name, char *out, size_t cap)
{
    static char buf[1 << 18];
    int fd = open("/proc/self/environ", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    size_t len = 0;
    for (;;) {
        ssize_t n = read(fd, buf + len, sizeof buf - 1 - len);
        if (n <= 0)
            break;
        len += (size_t)n;
        if (len == sizeof buf - 1)
            break;
    }
    close(fd);
    buf[len] = '\0';
    size_t nl = strlen(name);
    for (size_t i = 0; i < len; i += strlen(buf + i) + 1)
        if (strncmp(buf + i, name, nl) == 0 && buf[i + nl] == '=') {
            snprintf(out, cap, "%s", buf + i + nl + 1);
            return out[0] != '\0';
        }
    return 0;
}

/* Whether the kernel module normalizes shifted full unmaps (see the top of this file). Read once. */
static int shift_norm_detect(void)
{
#ifdef VASHIM_TEST /* test-vashim.c names a file in the fix_hits format, or none */
    const char *path = getenv("VASHIM_TEST_FIX_HITS");
    if (!path)
        return 0;
#else
    const char *path = "/proc/driver/nvidia/fix_hits";
#endif
    char b[4096];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0)
        return 0;
    b[n] = '\0';
    return strstr(b, "\ndma_unmap_shift_normalized ") != NULL;
}

static void log_open(int shift_norm)
{
    char dir[400];
    const char *src = "proc_environ";
    const char *d = getenv("NDX12_VASHIM_LOG");
    if (!env_at_exec("NDX12_VASHIM_LOG", dir, sizeof dir)) {
        if (!d || !*d)
            return;
        snprintf(dir, sizeof dir, "%s", d);
        src = "getenv";
    }
    char p[512], argv0[256] = "";
    snprintf(p, sizeof p, "%s/vashim-%d.log", dir, (int)getpid());
    /* Appends: a process that execs keeps its PID and opens the same file again. A file left by an earlier process
     * with this PID keeps its mode unless it is changed here. A symlink in the file's place is refused, so that
     * neither the log lines nor the mode change reach the file it points to. */
    log_fd = open(p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (log_fd >= 0 && fchmod(log_fd, 0600) != 0) {
        int e = errno;
        close(log_fd);
        log_fd = -1;
        errno = e;
    }
    if (log_fd < 0) { /* say why on stderr (Steam's journal), since there is no log to say it in */
        char e[640];
        int k = snprintf(e, sizeof e, "ndx12-vashim: cannot open log %s (from %s): errno %d\n", p, src, errno);
        if (k > 0) {
            ssize_t w = write(2, e, (size_t)k < sizeof e ? (size_t)k : sizeof e - 1);
            (void)w;
        }
    }
    /* argv[0] only, which says which process this is; the arguments can hold anything, e.g. a token. */
    int c = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (c >= 0) {
        ssize_t n = read(c, argv0, sizeof argv0 - 1);
        close(c);
        argv0[n > 0 ? n : 0] = '\0'; /* the string ends at argv[0]'s own NUL */
    }
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    say("START pid %d mono_ns %llu realtime %lld.%09ld log_dir_from %s getenv_now [%.200s] shift_normalized %d "
        "argv0 %s\n",
        (int)getpid(), mono_ns(), (long long)rt.tv_sec, rt.tv_nsec, src, d ? d : "(null)", shift_norm, argv0);
}

static int sn_ready, sn_state = -1; /* -1: not read yet */

static void log_init(void)
{
    if (__atomic_load_n(&log_ready, __ATOMIC_ACQUIRE))
        return;
    pthread_mutex_lock(&mu);
    if (!log_ready) {
        log_open(sn_state);
        __atomic_store_n(&log_ready, 1, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&mu);
}

/* Before the first tracked RM request: whether the kernel module normalizes shifted unmaps. Read then and not when
 * the log opens, which in the layer build happens before the driver may even have loaded the module; START then says
 * shift_normalized -1 and a SHIFT line follows. */
static void rm_init(void)
{
    if (!__atomic_load_n(&sn_ready, __ATOMIC_ACQUIRE)) {
        pthread_mutex_lock(&mu);
        if (!sn_ready) {
            sn_state = shift_norm_detect();
            vs_set_shift_normalized(sn_state);
            __atomic_store_n(&sn_ready, 1, __ATOMIC_RELEASE);
            if (log_ready)
                say("SHIFT pid %d mono_ns %llu shift_normalized %d\n", (int)getpid(), mono_ns(), sn_state);
        }
        pthread_mutex_unlock(&mu);
    }
    log_init();
}

static void say_stats(const char *tag)
{
    vs_stats s;
    pthread_mutex_lock(&mu);
    vs_get_stats(&s);
    int xfer = xfer_seen; /* read with the counters, so that "disabled" and "xfer_untracked" agree */
    unsigned long long skipped = fixes_skipped_busy;
    pthread_mutex_unlock(&mu);
    say("%s pid %d mono_ns %llu maps %llu maps_failed %llu unmaps %llu unmaps_not_found %llu unmaps_other_fail %llu "
        "frees %llu stale_dropped %llu armed %llu fixes %llu fixes_failed %llu live %llu live_max %llu full %d "
        "disabled %d xfer_untracked %d shift_dropped %llu fixes_skipped_busy %llu\n",
        tag, (int)getpid(), mono_ns(), (unsigned long long)s.maps, (unsigned long long)s.maps_failed,
        (unsigned long long)s.unmaps, (unsigned long long)s.unmaps_not_found,
        (unsigned long long)s.unmaps_other_fail, (unsigned long long)s.frees, (unsigned long long)s.stale_dropped,
        (unsigned long long)s.armed, (unsigned long long)s.fixes, (unsigned long long)s.fixes_failed,
        (unsigned long long)s.live, (unsigned long long)s.live_max, s.full, s.disabled, xfer,
        (unsigned long long)s.shift_dropped, skipped);
#ifdef VASHIM_SITES
    say_sites();
#endif
}

static unsigned gate_of(uint32_t client, uint32_t dma)
{
    uint64_t k = (uint64_t)client << 32 | dma;
    return (unsigned)((k * 0x9e3779b97f4a7c15ull) >> 52) & (GATES - 1);
}

#ifdef VASHIM_TEST /* test-vashim.c checks the count of skipped fixes */
__attribute__((visibility("default"))) unsigned long long vashim_test_skipped_busy(void)
{
    pthread_mutex_lock(&mu);
    unsigned long long n = fixes_skipped_busy;
    pthread_mutex_unlock(&mu);
    return n;
}
#endif

/* With mu held: wait while a corrective unmap of this gate is in flight, then count this request in. */
static void gate_enter_locked(unsigned g)
{
    while (gate_fixing[g])
        pthread_cond_wait(&gate_cv, &mu);
    gate_busy[g]++;
}

static void tick(void)
{
    if ((__atomic_add_fetch(&tracked, 1, __ATOMIC_RELAXED) & 8191u) == 0)
        say_stats("STATS");
}

static int on_map(int fd, unsigned long req, nvos46 *p)
{
    rm_init();
    uint32_t t = tid();
    vs_map_req r = { .client = p->hClient, .device = p->hDevice, .dma = p->hDma, .mem = p->hMemory,
                     .flags = p->flags, .offset = p->offset, .length = p->length };
    vs_fix fix;
    unsigned g = gate_of(r.client, r.dma);
    pthread_mutex_lock(&mu);
    gate_enter_locked(g);
    int want = vs_before_map(t, &r, &fix);
    if (want && gate_busy[g] != 1) { /* another request of this object is in flight: the state may be stale */
        want = 0;
        fixes_skipped_busy++;
    }
    if (want)
        gate_fixing[g] = 1;
    pthread_mutex_unlock(&mu);
#ifdef VASHIM_SITES
    if (want)
        t_fixes++;
#endif
    long urc = 0;
    int uerr = 0;
    uint32_t ust = 0;
    unsigned long long t_fix = 0;
    if (want) {
        nvos47 u;
        memset(&u, 0, sizeof u);
        u.hClient = fix.unmap.client;
        u.hDevice = fix.unmap.device;
        u.hDma = fix.unmap.dma;
        u.hMemory = fix.unmap.mem;
        u.flags = fix.unmap.flags;
        u.dmaOffset = fix.unmap.va;
        u.size = fix.unmap.size;
        u.status = 0xffffffffu;
        t_fix = mono_ns();
        urc = raw(fd, NV_IOC(ESC_UNMAP, sizeof u), &u);
        uerr = urc ? errno : 0;
        ust = urc == 0 ? u.status : 0xffffffffu;
        pthread_mutex_lock(&mu);
        vs_fix_done(&fix, ust);
        pthread_mutex_unlock(&mu);
    }
    /* The gate stays closed until the original map returned: a request of the object let in between the corrective
     * unmap and the map could take the VA back or change the state the fix was decided on. */
    long rc = raw(fd, req, p);
    int err = errno;
    pthread_mutex_lock(&mu);
    if (rc == 0)
        vs_after_map(&r, p->dmaOffset, p->status);
    if (want) {
        gate_fixing[g] = 0;
        pthread_cond_broadcast(&gate_cv);
    }
    gate_busy[g]--;
    pthread_mutex_unlock(&mu);
    if (want)
        say("FIX pid %d tid %u mono_ns %llu client %x device %x hDma %x hMemory %x length %llx map_flags %x "
            "unmap_at %llx driver_unmap_was_at %llx unmap_rc %ld errno %d unmap_status %x map_rc %ld map_status %x "
            "map_va %llx\n",
            (int)getpid(), t, t_fix, fix.unmap.client, fix.unmap.device, fix.unmap.dma, p->hMemory,
            (unsigned long long)p->length, p->flags, (unsigned long long)fix.unmap.va,
            (unsigned long long)fix.stale_va, urc, uerr, ust, rc, rc == 0 ? p->status : 0xffffffffu,
            (unsigned long long)(rc == 0 ? p->dmaOffset : 0));
    tick();
    errno = err;
    return (int)rc;
}

static int on_unmap(int fd, unsigned long req, nvos47 *p)
{
    rm_init();
    vs_unmap_req r = { .client = p->hClient, .device = p->hDevice, .dma = p->hDma, .mem = p->hMemory,
                       .flags = p->flags, .va = p->dmaOffset, .size = p->size };
    unsigned g = gate_of(r.client, r.dma);
    pthread_mutex_lock(&mu);
    gate_enter_locked(g);
    pthread_mutex_unlock(&mu);
    long rc = raw(fd, req, p);
    int err = errno;
    uint32_t t = rc == 0 ? tid() : 0;
    pthread_mutex_lock(&mu);
    if (rc == 0)
        vs_after_unmap(t, &r, p->status);
    gate_busy[g]--;
    pthread_mutex_unlock(&mu);
    tick();
    errno = err;
    return (int)rc;
}

static int on_free(int fd, unsigned long req, nvos00 *p)
{
    rm_init();
    uint32_t client = p->hRoot, obj = p->hObjectOld;
    long rc = raw(fd, req, p);
    int err = errno;
    if (rc == 0) {
        pthread_mutex_lock(&mu);
        vs_after_free(client, obj, p->status);
        pthread_mutex_unlock(&mu);
    }
    tick();
    errno = err;
    return (int)rc;
}

static void check_xfer(const nv_xfer *x)
{
    unsigned nr = x->cmd & 0xffu;
    if (nr != ESC_MAP && nr != ESC_UNMAP && nr != ESC_FREE)
        return;
    log_init();
    pthread_mutex_lock(&mu);
    vs_disable();
    int first = !xfer_seen;
    xfer_seen = 1;
    pthread_mutex_unlock(&mu);
    if (first)
        say("XFER_UNTRACKED pid %d tid %u mono_ns %llu inner_nr %x: fixes off for this process\n", (int)getpid(),
            tid(), mono_ns(), nr);
}

static long dispatch_tracked(int fd, unsigned long req, void *arg)
{
    if (req == NV_IOC(ESC_MAP, sizeof(nvos46)))
        return on_map(fd, req, arg);
    if (req == NV_IOC(ESC_UNMAP, sizeof(nvos47)))
        return on_unmap(fd, req, arg);
    if (req == NV_IOC(ESC_FREE, sizeof(nvos00)))
        return on_free(fd, req, arg);
    check_xfer(arg);
    return raw(fd, req, arg);
}

static long dispatch(int fd, unsigned long req, void *arg)
{
    if (!arg || passive ||
        (req != NV_IOC(ESC_MAP, sizeof(nvos46)) && req != NV_IOC(ESC_UNMAP, sizeof(nvos47)) &&
         req != NV_IOC(ESC_FREE, sizeof(nvos00)) && req != NV_IOC(ESC_XFER, sizeof(nv_xfer))))
        return raw(fd, req, arg);
    /* No cancellation while the shim handles the request: pthread_cond_wait() at the gate and write() of a log line
     * are cancellation points, and a thread cancelled there would leave mu locked or a gate counted busy, which blocks
     * every later tracked request of the process. The request itself is a raw syscall, not a cancellation point. */
    int cs, unused;
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
    long r = dispatch_tracked(fd, req, arg);
    int e = errno;
    pthread_setcancelstate(cs, &unused);
    errno = e;
    return r;
}

#ifdef VASHIM_SITES
/*
 * Call sites (diagnostic build, -DVASHIM_SITES): which code sends the NVIDIA ioctls (type 'F'), and whether patching
 * a GOT slot would catch them. Each distinct return address of the shim's ioctl()/syscall() is a call site. When a
 * site is first seen it is resolved to its object and offset (dl_iterate_phdr), and the call instruction before the
 * return address is classified:
 *   plt     call rel32 to a PLT stub that jumps through a slot (jmp *slot(%rip)): the call goes through that slot
 *   mem     call *disp32(%rip): through a slot in memory (a GOT slot built with -fno-plt, or a pointer variable)
 *   direct  call rel32 to code that is not a PLT stub
 *   other   any other form, e.g. a function pointer held in a register (as returned by dlsym)
 * A tail call (a jmp to ioctl()/syscall()) leaves no return address of its own: the site is then the call to the
 * function that made the tail call, and its class describes that call, not the jmp.
 * For plt and mem, the slot's offset in its object and the object its value points into are logged; the offset can
 * be compared with the object's JUMP_SLOT/GLOB_DAT relocations (readelf -rW). Every read of code or of a slot is
 * first checked against the object's readable PT_LOAD segments.
 * Log: SITE_NEW when a site is first seen; after every STATS/END line, one SITE line per site with its counts.
 */
#include <link.h>

#define SITE_CAP 128
#define OBJ_SEGS 16

typedef struct {
    uintptr_t addr, base;
    int found, nseg;
    uintptr_t lo[OBJ_SEGS], hi[OBJ_SEGS]; /* readable PT_LOAD ranges [lo, hi) */
    char name[160];
} obj_info;

typedef struct {
    uintptr_t ra, off, slot_off;
    char via; /* 'i' ioctl(), 's' syscall() */
    const char *how;
    int has_slot, slot_is_shim;
    char obj[160], slot_obj[160];
    unsigned long long maps, fixes, unmaps_ok, unmaps_0x57, unmaps_other, frees, other;
} site;

static site sites[SITE_CAP];
static int nsites, sites_dropped;

/* An object's path as one log field: space, tab, newline and backslash written as \ooo, as in /proc/mounts. */
static void field(char *dst, size_t cap, const char *src)
{
    size_t n = 0;
    for (; *src && n + 5 <= cap; src++) {
        unsigned char c = (unsigned char)*src;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\\')
            n += (size_t)snprintf(dst + n, cap - n, "\\%03o", c);
        else
            dst[n++] = (char)c;
    }
    dst[n] = '\0';
}

static int find_obj(struct dl_phdr_info *info, size_t size, void *data)
{
    obj_info *o = data;
    int hit = 0;
    (void)size;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        uintptr_t lo = (uintptr_t)info->dlpi_addr + (uintptr_t)ph->p_vaddr;
        if (ph->p_type == PT_LOAD && o->addr >= lo && o->addr - lo < (uintptr_t)ph->p_memsz)
            hit = 1;
    }
    if (!hit)
        return 0;
    o->found = 1;
    o->base = (uintptr_t)info->dlpi_addr;
    field(o->name, sizeof o->name, info->dlpi_name && info->dlpi_name[0] ? info->dlpi_name : "(main)");
    for (int i = 0; i < info->dlpi_phnum && o->nseg < OBJ_SEGS; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type == PT_LOAD && (ph->p_flags & PF_R)) {
            o->lo[o->nseg] = o->base + (uintptr_t)ph->p_vaddr;
            o->hi[o->nseg] = o->lo[o->nseg] + (uintptr_t)ph->p_memsz;
            o->nseg++;
        }
    }
    return 1;
}

static void obj_of(uintptr_t a, obj_info *o)
{
    memset(o, 0, sizeof *o);
    o->addr = a;
    dl_iterate_phdr(find_obj, o);
}

static int readable(const obj_info *o, uintptr_t a, size_t n)
{
    for (int i = 0; i < o->nseg; i++)
        if (a >= o->lo[i] && a <= o->hi[i] && n <= o->hi[i] - a)
            return 1;
    return 0;
}

static uintptr_t rel32_at(uintptr_t a)
{
    int32_t v;
    memcpy(&v, (const void *)a, sizeof v);
    return (uintptr_t)(intptr_t)v;
}

static void classify(site *s, const obj_info *o)
{
    const unsigned char *p = (const unsigned char *)s->ra;
    uintptr_t slot = 0;
    s->how = "other";
    if (readable(o, s->ra - 5, 5) && p[-5] == 0xe8) { /* call rel32 */
        uintptr_t t = s->ra + rel32_at(s->ra - 4);
        s->how = "direct";
        if (readable(o, t, 12)) {
            const unsigned char *q = (const unsigned char *)t;
            size_t k = 0;
            if (q[0] == 0xf3 && q[1] == 0x0f && q[2] == 0x1e && q[3] == 0xfa) /* endbr64 */
                k = 4;
            if (q[k] == 0xf2) /* bnd prefix */
                k++;
            if (q[k] == 0xff && q[k + 1] == 0x25) { /* jmp *disp32(%rip) */
                s->how = "plt";
                slot = t + k + 6 + rel32_at(t + k + 2);
            }
        }
    } else if (readable(o, s->ra - 6, 6) && p[-6] == 0xff && p[-5] == 0x15) { /* call *disp32(%rip) */
        s->how = "mem";
        slot = s->ra + rel32_at(s->ra - 4);
    }
    if (!slot || !readable(o, slot, sizeof(uintptr_t)))
        return;
    uintptr_t v;
    memcpy(&v, (const void *)slot, sizeof v);
    obj_info vo, self;
    obj_of(v, &vo);
    obj_of((uintptr_t)&raw6, &self);
    s->has_slot = 1;
    s->slot_off = slot - o->base;
    snprintf(s->slot_obj, sizeof s->slot_obj, "%s", vo.found ? vo.name : "(none)");
    s->slot_is_shim = vo.found && self.found && vo.base == self.base && strcmp(vo.name, self.name) == 0;
}

static site *site_get(uintptr_t ra, char via)
{
    pthread_mutex_lock(&mu);
    for (int i = 0; i < nsites; i++)
        if (sites[i].ra == ra && sites[i].via == via) {
            pthread_mutex_unlock(&mu);
            return &sites[i];
        }
    pthread_mutex_unlock(&mu);
    /* Resolved outside the lock: dl_iterate_phdr takes the loader's lock, and a thread inside the loader (running a
     * library constructor) may be calling ioctl() at the same time. */
    site n;
    memset(&n, 0, sizeof n);
    n.ra = ra;
    n.via = via;
    n.how = "other";
    obj_info o;
    obj_of(ra, &o);
    snprintf(n.obj, sizeof n.obj, "%s", o.found ? o.name : "(none)");
    snprintf(n.slot_obj, sizeof n.slot_obj, "-");
    n.off = o.found ? ra - o.base : ra;
    if (o.found)
        classify(&n, &o);
    site *s = NULL;
    int added = 0;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < nsites && !s; i++)
        if (sites[i].ra == ra && sites[i].via == via)
            s = &sites[i];
    if (!s && nsites < SITE_CAP) {
        sites[nsites] = n;
        s = &sites[nsites++];
        added = 1;
    } else if (!s)
        sites_dropped++;
    pthread_mutex_unlock(&mu);
    if (added)
        say("SITE_NEW pid %d tid %u mono_ns %llu via %s obj %s off %lx how %s slot_off %lx slot_points_to %s "
            "slot_is_shim %d\n",
            (int)getpid(), tid(), mono_ns(), via == 'i' ? "ioctl" : "syscall", n.obj, (unsigned long)n.off, n.how,
            n.has_slot ? (unsigned long)n.slot_off : 0ul, n.slot_obj, n.slot_is_shim);
    return s;
}

static long site_call(int fd, unsigned long req, void *arg, uintptr_t ra, char via)
{
    if (passive || ((req >> 8) & 0xffu) != 'F')
        return dispatch(fd, req, arg);
    log_init();
    site *s = site_get(ra, via);
    unsigned long long f0 = t_fixes;
    long rc = dispatch(fd, req, arg);
    int err = errno;
    if (s) {
        pthread_mutex_lock(&mu);
        if (arg && req == NV_IOC(ESC_MAP, sizeof(nvos46))) {
            s->maps++;
            s->fixes += t_fixes - f0;
        } else if (arg && req == NV_IOC(ESC_UNMAP, sizeof(nvos47))) {
            uint32_t st = rc == 0 ? ((const nvos47 *)arg)->status : 0xffffffffu;
            if (st == 0)
                s->unmaps_ok++;
            else if (st == 0x57)
                s->unmaps_0x57++;
            else
                s->unmaps_other++;
        } else if (arg && req == NV_IOC(ESC_FREE, sizeof(nvos00)))
            s->frees++;
        else
            s->other++;
        pthread_mutex_unlock(&mu);
    }
    errno = err;
    return rc;
}

static void say_sites(void)
{
    for (int i = 0;; i++) {
        site c;
        int have, dropped;
        pthread_mutex_lock(&mu);
        have = i < nsites;
        if (have)
            c = sites[i];
        dropped = sites_dropped;
        pthread_mutex_unlock(&mu);
        if (!have)
            break;
        say("SITE pid %d via %s obj %s off %lx how %s maps %llu fixes %llu unmaps_ok %llu unmaps_0x57 %llu "
            "unmaps_other %llu frees %llu other_F %llu sites_dropped %d\n",
            (int)getpid(), c.via == 'i' ? "ioctl" : "syscall", c.obj, (unsigned long)c.off, c.how, c.maps, c.fixes,
            c.unmaps_ok, c.unmaps_0x57, c.unmaps_other, c.frees, c.other, dropped);
    }
}
#endif

/* The entry points. Built for LD_PRELOAD (without -DVASHIM_LAYER, or with -DVASHIM_PRELOAD as well) the library also
 * exports them as ioctl() and syscall(), which replaces libc's for the whole process; the layer code points the NVIDIA
 * libraries' GOT slots at the hidden names (vashim_got_patch below). The exported names are aliases, so a slot bound
 * to the exported ioctl() already holds the address the layer code would store. */
__attribute__((visibility("hidden"))) int vashim_ioctl(int fd, unsigned long req, ...)
{
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
#ifdef VASHIM_SITES
    return (int)site_call(fd, req, arg, (uintptr_t)__builtin_return_address(0), 'i');
#else
    return (int)dispatch(fd, req, arg);
#endif
}

/* Like glibc's syscall(): always six arguments, the unused ones are whatever the caller left in place. */
__attribute__((visibility("hidden"))) long vashim_syscall(long n, ...)
{
    va_list ap;
    va_start(ap, n);
    long a1 = va_arg(ap, long), a2 = va_arg(ap, long), a3 = va_arg(ap, long);
    long a4 = va_arg(ap, long), a5 = va_arg(ap, long), a6 = va_arg(ap, long);
    va_end(ap);
    if (n == SYS_ioctl)
#ifdef VASHIM_SITES
        return site_call((int)a1, (unsigned long)a2, (void *)a3, (uintptr_t)__builtin_return_address(0), 's');
#else
        return dispatch((int)a1, (unsigned long)a2, (void *)a3);
#endif
    return sys_result(raw6(n, a1, a2, a3, a4, a5, a6));
}

#if !defined(VASHIM_LAYER) || defined(VASHIM_PRELOAD)
int ioctl(int fd, unsigned long req, ...) __attribute__((alias("vashim_ioctl"), visibility("default")));
long syscall(long n, ...) __attribute__((alias("vashim_syscall"), visibility("default")));
#endif

#ifdef VASHIM_LAYER
/*
 * GOT patching (layer build): the NVIDIA libraries that send the RM requests call ioctl() and syscall() through their
 * PLT, i.e. through a JUMP_SLOT (or, built with -fno-plt, a GLOB_DAT) slot in their own GOT. vashim_got_patch() finds
 * those slots in every loaded object whose file name starts with one of the names below and stores the shim's entry
 * points in them; other code of the process keeps calling libc. A slot under RELRO (BIND_NOW libraries) is made
 * writable for the store and read-only again. Each patched slot gets a GOT line in the log; patching again is a no-op.
 * The active copy pins its own library (RTLD_NODELETE) when it is loaded, and no slot is patched unless that worked:
 * the Vulkan loader unloads a layer's library when the last instance is destroyed, and the patched slots would then
 * point into unmapped memory.
 * Libraries loaded after the call stay unpatched until the next call.
 */
#include <elf.h>
#include <sys/mman.h>

static const char *const got_libs[] = { "libnvidia-glcore.so", "libcuda.so", NULL };

typedef struct {
    const char *when;
    int patched, already, failed, lost; /* lost: patched before, found reset, patched again */
} got_ctx;

static int got_wanted(const char *path)
{
    const char *b = strrchr(path, '/');
    b = b ? b + 1 : path;
#ifdef VASHIM_TEST /* test-got.c names its own target library */
    const char *t = getenv("VASHIM_TEST_GOT_LIB");
    if (t && strncmp(b, t, strlen(t)) == 0)
        return 1;
#endif
    for (int i = 0; got_libs[i]; i++)
        if (strncmp(b, got_libs[i], strlen(got_libs[i])) == 0)
            return 1;
    return 0;
}

/* glibc stores most d_ptr values of a loaded object already relocated; other loaders leave them as offsets. */
static uintptr_t dyn_ptr(const struct dl_phdr_info *info, ElfW(Addr) v)
{
    return v < info->dlpi_addr ? info->dlpi_addr + v : v;
}

/* Slots this copy patched, so that a later pass can tell a slot that was reset (e.g. by the lazy resolver of a call
 * that was already resolving when the slot was patched) from one never seen. Guarded by gm. */
#define GOT_SEEN_MAX 256
static uintptr_t got_seen[GOT_SEEN_MAX];
static int got_seen_n;

static int got_seen_has(uintptr_t slot)
{
    for (int i = 0; i < got_seen_n; i++)
        if (got_seen[i] == slot)
            return 1;
    return 0;
}

static void got_store(const struct dl_phdr_info *info, uintptr_t slot, uintptr_t to, const char *sym, got_ctx *c)
{
    uintptr_t *p = (uintptr_t *)slot;
    if (__atomic_load_n(p, __ATOMIC_RELAXED) == to) {
        c->already++;
        return;
    }
    int lost = got_seen_has(slot);
    /* glibc protects RELRO from the page of its start to the page of its end, both rounded down (_dl_protect_relro):
     * a slot on the first page below p_vaddr is read-only, one on the last, partial page is writable. */
    uintptr_t relro_lo = 0, relro_hi = 0;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_GNU_RELRO) {
            uintptr_t start = info->dlpi_addr + info->dlpi_phdr[i].p_vaddr;
            relro_lo = start & ~(uintptr_t)4095u;
            relro_hi = (start + info->dlpi_phdr[i].p_memsz) & ~(uintptr_t)4095u;
        }
    int relro = slot >= relro_lo && slot < relro_hi;
    uintptr_t pg = slot & ~(uintptr_t)4095u;
    if (relro && mprotect((void *)pg, 4096, PROT_READ | PROT_WRITE) != 0) {
        c->failed++;
        say("GOT_FAIL pid %d when %s obj %s sym %s slot_off %lx mprotect errno %d\n", (int)getpid(), c->when,
            info->dlpi_name, sym, (unsigned long)(slot - info->dlpi_addr), errno);
        return;
    }
    __atomic_store_n(p, to, __ATOMIC_RELEASE); /* one aligned store: a concurrent caller sees the old or the new */
    if (relro && mprotect((void *)pg, 4096, PROT_READ) != 0)
        say("GOT_FAIL pid %d when %s obj %s sym %s slot_off %lx relro page left writable, mprotect errno %d\n",
            (int)getpid(), c->when, info->dlpi_name, sym, (unsigned long)(slot - info->dlpi_addr), errno);
    c->patched++;
    if (lost)
        c->lost++;
    else if (got_seen_n < GOT_SEEN_MAX)
        got_seen[got_seen_n++] = slot;
    say("GOT pid %d mono_ns %llu when %s obj %s sym %s slot_off %lx relro %d%s\n", (int)getpid(), mono_ns(), c->when,
        info->dlpi_name, sym, (unsigned long)(slot - info->dlpi_addr), relro, lost ? " was_reset 1" : "");
}

static void got_scan(const struct dl_phdr_info *info, const ElfW(Rela) *r, size_t bytes, const ElfW(Sym) *symtab,
                     const char *strtab, got_ctx *c)
{
    for (size_t k = 0; k < bytes / sizeof *r; k++) {
        unsigned t = (unsigned)ELF64_R_TYPE(r[k].r_info);
        if (t != R_X86_64_JUMP_SLOT && t != R_X86_64_GLOB_DAT)
            continue;
        const char *name = strtab + symtab[ELF64_R_SYM(r[k].r_info)].st_name;
        uintptr_t to;
        if (strcmp(name, "ioctl") == 0)
            to = (uintptr_t)&vashim_ioctl;
        else if (strcmp(name, "syscall") == 0)
            to = (uintptr_t)&vashim_syscall;
        else
            continue;
        got_store(info, info->dlpi_addr + r[k].r_offset, to, name, c);
    }
}

static int got_obj(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    if (!info->dlpi_name || !*info->dlpi_name || !got_wanted(info->dlpi_name))
        return 0;
    const ElfW(Dyn) *dyn = NULL;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC)
            dyn = (const ElfW(Dyn) *)(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
    if (!dyn)
        return 0;
    const ElfW(Sym) *symtab = NULL;
    const char *strtab = NULL;
    const ElfW(Rela) *jmprel = NULL, *rela = NULL;
    size_t jmpsz = 0, relasz = 0;
    int pltrel = 0;
    for (; dyn->d_tag != DT_NULL; dyn++)
        switch (dyn->d_tag) {
        case DT_SYMTAB: symtab = (const ElfW(Sym) *)dyn_ptr(info, dyn->d_un.d_ptr); break;
        case DT_STRTAB: strtab = (const char *)dyn_ptr(info, dyn->d_un.d_ptr); break;
        case DT_JMPREL: jmprel = (const ElfW(Rela) *)dyn_ptr(info, dyn->d_un.d_ptr); break;
        case DT_PLTRELSZ: jmpsz = dyn->d_un.d_val; break;
        case DT_PLTREL: pltrel = dyn->d_un.d_val == DT_RELA; break;
        case DT_RELA: rela = (const ElfW(Rela) *)dyn_ptr(info, dyn->d_un.d_ptr); break;
        case DT_RELASZ: relasz = dyn->d_un.d_val; break;
        }
    if (!symtab || !strtab)
        return 0;
    if (jmprel && pltrel)
        got_scan(info, jmprel, jmpsz, symtab, strtab, data);
    if (rela)
        got_scan(info, rela, relasz, symtab, strtab, data);
    return 0;
}

/* Keeps this library loaded for the rest of the process. 0 if that failed: then nothing may be patched. */
static int pinned;
static int pin_self(void)
{
    if (__atomic_load_n(&pinned, __ATOMIC_ACQUIRE))
        return 1;
    Dl_info di;
    if (!dladdr((void *)&pin_self, &di) || !di.dli_fname)
        return 0;
#ifdef VASHIM_TEST /* linked into the test program, which is never unloaded */
    if (strcmp(di.dli_fname, "") == 0 || !strstr(di.dli_fname, ".so"))
        return __atomic_store_n(&pinned, 1, __ATOMIC_RELEASE), 1;
#endif
    void *h = dlopen(di.dli_fname, RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
    if (!h) {
        say("GOT_FAIL pid %d cannot pin %s: %s\n", (int)getpid(), di.dli_fname, dlerror());
        return 0;
    }
    __atomic_store_n(&pinned, 1, __ATOMIC_RELEASE);
    return 1; /* the handle stays open on purpose */
}

static int got_patch(const char *when);

/* Returns the number of slots changed by this call. Not cancellable, for the reason given at dispatch(). */
__attribute__((visibility("hidden"))) int vashim_got_patch(const char *when)
{
    int cs, unused;
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &cs);
    int n = got_patch(when);
    pthread_setcancelstate(cs, &unused);
    return n;
}

static int got_patch(const char *when)
{
    if (passive)
        return 0;
    log_init();
    got_ctx c = { when, 0, 0, 0, 0 };
    /* Normally pinned by the constructor already. Not under gm: dlopen() takes the loader's lock, which a thread
     * running a library constructor holds, and that constructor may reach a layer entry point and wait for gm. */
    if (!pin_self())
        return 0;
    /* gm serializes the patch passes. dl_iterate_phdr takes only the loader's list lock, which is not held while
     * constructors run. Not mu: an ioctl from inside the loader must not wait for a patch pass. */
    static pthread_mutex_t gm = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&gm);
    dl_iterate_phdr(got_obj, &c);
    pthread_mutex_unlock(&gm);
    if (c.patched || c.failed)
        say("GOT_DONE pid %d mono_ns %llu when %s patched %d already %d failed %d was_reset %d\n", (int)getpid(),
            mono_ns(), when, c.patched, c.already, c.failed, c.lost);
    return c.patched;
}
#endif

/*
 * One shim per process. The dynamic loader maps a library file only once: a second dlopen() of the same file, also
 * under another path or name, returns the object already loaded (glibc compares device and inode). So the preload
 * library loaded again as the Vulkan layer is one instance. A second copy of the shim (another file: another build, a
 * copy in a container) is mapped again and would track the same requests with tables of its own, and its GOT patches
 * would take the NVIDIA libraries' requests away from the first copy. Every copy therefore exports the marker
 * vashim_instance. A copy marks itself active in its constructor unless it finds another loaded object whose marker
 * is already marked active; then it stays passive: it passes every call through untracked, patches nothing, and logs
 * one SKIP line naming the active copy. Constructors run one at a time, under the loader's lock, so of copies loaded
 * together (e.g. two preloaded) the first constructor wins, and only it. Copies from before the active flag carry
 * another magic and are not recognised.
 */
typedef struct {
    char magic[8];
    int active; /* set once, by the constructor of the copy that wins */
} vs_marker;
__attribute__((visibility("default"))) vs_marker vashim_instance = { "vashim2", 0 };
/* This copy's own marker. A reference to the exported name binds to the first definition in the global scope, which
 * in a second copy is the first copy's marker. */
extern vs_marker own_instance __attribute__((alias("vashim_instance"), visibility("hidden")));

#define INST_MAX 512
static char inst_names[INST_MAX][256];
static int inst_n;

static int inst_collect(struct dl_phdr_info *info, size_t size, void *self_base)
{
    (void)size;
    if (info->dlpi_name && info->dlpi_name[0] && (void *)info->dlpi_addr != self_base && inst_n < INST_MAX)
        snprintf(inst_names[inst_n++], sizeof inst_names[0], "%s", info->dlpi_name);
    return 0;
}

__attribute__((constructor)) static void instance_init(void)
{
    Dl_info self;
    if (!dladdr((void *)&own_instance, &self))
        return;
    dl_iterate_phdr(inst_collect, self.dli_fbase); /* names first: dlopen() inside the callback could deadlock */
    for (int i = 0; i < inst_n && !passive; i++) {
        void *h = dlopen(inst_names[i], RTLD_LAZY | RTLD_NOLOAD);
        if (!h)
            continue;
        const vs_marker *m = dlsym(h, "vashim_instance");
        Dl_info o;
        if (m && m != &own_instance && memcmp(m->magic, own_instance.magic, sizeof m->magic) == 0 &&
            __atomic_load_n(&m->active, __ATOMIC_ACQUIRE) && dladdr((const void *)m, &o) &&
            o.dli_fbase != self.dli_fbase) {
            passive = 1;
            log_init();
            say("SKIP pid %d mono_ns %llu self %s active %s: another copy of the shim is loaded, this one passes "
                "every call through\n",
                (int)getpid(), mono_ns(), self.dli_fname, o.dli_fname ? o.dli_fname : "(unknown)");
        }
        dlclose(h);
    }
    if (passive)
        return;
    __atomic_store_n(&own_instance.active, 1, __ATOMIC_RELEASE);
#ifdef VASHIM_LAYER
    /* Pinned here, where the loader's lock is held anyway, so that a patch pass never needs to take it. */
    pin_self();
#endif
}

__attribute__((destructor)) static void fini(void)
{
    /* log_fd is published by log_init()'s release store of log_ready: read it only after the matching acquire. */
    if (!__atomic_load_n(&log_ready, __ATOMIC_ACQUIRE) || log_fd < 0)
        return;
    if (!passive)
        say_stats("END");
    else { /* a passive copy can be unloaded (it is not pinned), and loaded again: each load would open the log again */
        close(log_fd);
        log_fd = -1;
    }
}
