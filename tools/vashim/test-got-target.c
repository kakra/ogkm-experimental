/*
 * Target library of test-got.c: sends an RM free through its own GOT slot of ioctl(), as the NVIDIA libraries do,
 * or of syscall(). Built lazily bound, with -z now (slots under RELRO) or with -fno-plt (GLOB_DAT slots).
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#define NV_IOC(nr, size) ((3ul << 30) | ((unsigned long)(size) << 16) | ((unsigned long)'F' << 8) | (nr))

typedef struct { uint32_t hRoot, hObjectParent, hObjectOld, status; } nvos00;

__attribute__((visibility("default"))) int target_free(uint32_t obj)
{
    nvos00 p = { .hRoot = 0xc1d0008bu, .hObjectParent = 0xbeef0003u, .hObjectOld = obj };
    return ioctl(9, NV_IOC(0x29, sizeof p), &p);
}

__attribute__((visibility("default"))) long target_sys_free(uint32_t obj)
{
    nvos00 p = { .hRoot = 0xc1d0008bu, .hObjectParent = 0xbeef0003u, .hObjectOld = obj };
    return syscall(SYS_ioctl, 9, NV_IOC(0x29, sizeof p), &p);
}
