/*
 * Run each case of a test in a child process, so that one failing case
 * (an assertion, a sanitizer report, a crash) does not hide the others.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_HOST_CASE_H
#define HOST_TESTS_HOST_CASE_H

/* Run fn(arg) in a child; returns 0 if it exited with 0, else 1. */
int host_case(const char *name, void (*fn)(void *), void *arg);

#endif
