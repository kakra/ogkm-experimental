/*
 * Host stand-in for the RM printing. Nothing is printed; the arguments are
 * still type-checked against the format and count as used.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_NVPRINTF_H
#define HOST_TESTS_NVPRINTF_H

#include <stdio.h>

#define LEVEL_SILENT   0
#define LEVEL_INFO     1
#define LEVEL_NOTICE   2
#define LEVEL_WARNING  3
#define LEVEL_ERROR    4
#define LEVEL_FATAL    5

#define NV_PRINTF_MODULE 0

#define NV_PRINTF(level, ...) \
    do { if (0) printf(__VA_ARGS__); } while (0)
#define NV_PRINTF_EX(module, level, ...) \
    do { if (0) printf(__VA_ARGS__); } while (0)
#define DBG_PRINTF(x) ((void)0)
#define DBG_RMMSG_CHECK(level) 0

#endif
