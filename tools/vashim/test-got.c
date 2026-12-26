/*
 * CPU test of the layer build's GOT patching (vashim.c with -DVASHIM_LAYER -DVASHIM_TEST). TARGET is test-got-target.c
 * built as a shared library: lazily bound, with -z now (its GOT then lies under RELRO) or with -fno-plt (GLOB_DAT
 * slots). This program dlopen()s it (lazily bound: RTLD_LAZY, so its slots are still unresolved when patched):
 *   1  (not for MODE lazy) before vashim_got_patch(), its RM frees through ioctl() and syscall() reach libc: the shim
 *      counts nothing, the calls fail (fd 9 is not open)
 *   2  vashim_got_patch() patches the target's ioctl() and syscall() slots and reports two changed slots; a second
 *      call changes none
 *   3  after it, the target's RM frees through both reach the shim, which sends them to the model below and counts them
 *   4  an RM free through this program's own ioctl() still goes to libc
 *   5  the ioctl() slot set back to libc's, as a lazy resolver that finished after the patch would: the next pass
 *      patches it again and logs it as reset
 *   6  a fix_hits file that names the kernel fix only after the log was opened (the layer opens it before the driver
 *      may have loaded the module) is still read, at the first tracked request: a SHIFT line says shift_normalized 1
 * usage: test-got TARGET MODE LOGDIR   (MODE: lazy, now or noplt; exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "vashim-core.h"

int vashim_got_patch(const char *when);
int vashim_ioctl(int fd, unsigned long req, ...);

/* Case 5: the target's slot that holds the shim's ioctl(), found in its writable segments. */
static uintptr_t *found_slot;
static const char *target_name;
static int find_slot(struct dl_phdr_info *info, size_t size, void *data)
{
    (void)size;
    (void)data;
    if (!info->dlpi_name || !strstr(info->dlpi_name, target_name))
        return 0;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        const ElfW(Phdr) *ph = &info->dlpi_phdr[i];
        if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_W))
            continue;
        uintptr_t *w = (uintptr_t *)((info->dlpi_addr + ph->p_vaddr + 7) & ~(uintptr_t)7);
        uintptr_t *end = (uintptr_t *)(info->dlpi_addr + ph->p_vaddr + ph->p_memsz);
        for (; w + 1 <= end; w++)
            if (*w == (uintptr_t)&vashim_ioctl)
                found_slot = w;
    }
    return 0;
}

static int log_has(const char *dir, const char *what)
{
    char p[512], b[1024];
    snprintf(p, sizeof p, "%s/vashim-%d.log", dir, (int)getpid());
    FILE *f = fopen(p, "r");
    int n = 0;
    while (f && fgets(b, sizeof b, f))
        n += strstr(b, what) != NULL;
    if (f)
        fclose(f);
    return n;
}

/* The model of RM: every request succeeds. */
long vashim_test_raw(int fd, unsigned long req, void *arg)
{
    (void)fd;
    (void)req;
    ((uint32_t *)arg)[3] = 0; /* NVOS00 status */
    return 0;
}

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        fails++;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s TARGET MODE LOGDIR\n", argv[0]);
        return 2;
    }
    int lazy = strcmp(argv[2], "lazy") == 0;
    setenv("NDX12_VASHIM_LOG", argv[3], 1);
    const char *b = strrchr(argv[1], '/');
    setenv("VASHIM_TEST_GOT_LIB", b ? b + 1 : argv[1], 1);
    void *h = dlopen(argv[1], (lazy ? RTLD_LAZY : RTLD_NOW) | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    int (*target_free)(uint32_t) = (int (*)(uint32_t))dlsym(h, "target_free");
    long (*target_sys_free)(uint32_t) = (long (*)(uint32_t))dlsym(h, "target_sys_free");
    vs_stats s;
    int rc;

    if (!lazy) { /* a call would resolve the lazy slots */
        errno = 0;
        rc = target_free(0x5e000001u);
        int e1 = errno;
        errno = 0;
        long rs = target_sys_free(0x5e000001u);
        vs_get_stats(&s);
        check(rc == -1 && e1 == EBADF && rs == -1 && errno == EBADF && s.frees == 0,
              "1: unpatched, the target's ioctl() and syscall() are libc's");
    }

    check(vashim_got_patch("test") == 2, "2: two slots patched (ioctl, syscall)");
    char fixhits[512]; /* case 6: appears after the log was opened by the patch */
    snprintf(fixhits, sizeof fixhits, "%s/fix_hits-%d", argv[3], (int)getpid());
    FILE *fh = fopen(fixhits, "w");
    if (fh) {
        fputs("# fix count bytes last_ns now_ns=1\ndma_unmap_shift_normalized 0 0 0\n", fh);
        fclose(fh);
    }
    setenv("VASHIM_TEST_FIX_HITS", fixhits, 1);
    check(vashim_got_patch("test") == 0, "2: patching again changes nothing");

    rc = target_free(0x5e000002u);
    vs_get_stats(&s);
    check(rc == 0 && s.frees == 1, "3: patched, the target's RM free through ioctl() reaches the shim");
    long rs = target_sys_free(0x5e000003u);
    vs_get_stats(&s);
    check(rs == 0 && s.frees == 2, "3: patched, the target's RM free through syscall() reaches the shim");

    uint32_t own[4] = { 0xc1d0008bu, 0xbeef0003u, 0x5e000004u, 0 };
    errno = 0;
    rc = ioctl(9, (3ul << 30) | (sizeof own << 16) | ('F' << 8) | 0x29u, own);
    vs_get_stats(&s);
    check(rc == -1 && errno == EBADF && s.frees == 2, "4: this program's own RM free still goes to libc");

    {
        target_name = b ? b + 1 : argv[1];
        dl_iterate_phdr(find_slot, NULL);
        void *libc_ioctl = dlsym(RTLD_NEXT, "ioctl");
        if (found_slot && libc_ioctl) { /* the slot may lie under RELRO (-z now, and GLOB_DAT slots) */
            void *pg = (void *)((uintptr_t)found_slot & ~(uintptr_t)4095u);
            mprotect(pg, 4096, PROT_READ | PROT_WRITE);
            *found_slot = (uintptr_t)libc_ioctl; /* the page stays writable: harmless here */
        }
        check(found_slot && libc_ioctl && vashim_got_patch("test") == 1 && log_has(argv[3], "was_reset 1") >= 1,
              "5: a slot set back to libc's is patched again and logged as reset");
        rc = target_free(0x5e000005u);
        vs_get_stats(&s);
        check(rc == 0 && s.frees == 3, "5: the target's RM free reaches the shim again");
    }

    check(log_has(argv[3], "shift_normalized -1 ") == 1 && log_has(argv[3], "SHIFT pid") == 1 &&
              log_has(argv[3], "shift_normalized 1\n") == 1,
          "6: START says shift_normalized -1, the SHIFT line at the first request says 1");
    unlink(fixhits);

    printf("%s %d failed\n", fails ? "TEST_FAIL" : "TEST_PASS", fails);
    return fails ? 1 : 0;
}
