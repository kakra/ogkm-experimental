/*
 * Host stand-in for the RM assertions. A failed NV_ASSERT is a test failure:
 * the driver code under test states an invariant that the test broke or that
 * the driver itself broke. The control flow of the *_OR_* variants stays as
 * in the driver, after the failure is recorded.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef HOST_TESTS_NVASSERT_H
#define HOST_TESTS_NVASSERT_H

#include "nvtypes.h"

#ifdef __cplusplus
extern "C" {
#endif

void host_assert_failed(const char *expr, const char *file, int line);
/*
 * Assertions a test expects, e.g. the one after an injected allocation
 * failure: while host_assert_expected is set, a failed assertion is counted
 * in host_asserts_expected instead of failing the test.
 */
extern int host_assert_expected;
extern unsigned long host_asserts_expected;

#define NV_ASSERT(c) \
    do { if (!(c)) host_assert_failed(#c, __FILE__, __LINE__); } while (0)
#define NV_ASSERT_CHECKED(c) NV_ASSERT(c)
#define NV_ASSERT_PRECOMP(c) NV_ASSERT(c)
#define NV_ASSERT_FAILED(msg) host_assert_failed(msg, __FILE__, __LINE__)

#define NV_ASSERT_OR_RETURN(c, r) \
    do { if (!(c)) { host_assert_failed(#c, __FILE__, __LINE__); return (r); } } while (0)
#define NV_ASSERT_OR_RETURN_VOID(c) \
    do { if (!(c)) { host_assert_failed(#c, __FILE__, __LINE__); return; } } while (0)
#define NV_ASSERT_OR_GOTO(c, label) \
    do { if (!(c)) { host_assert_failed(#c, __FILE__, __LINE__); goto label; } } while (0)
#define NV_ASSERT_OR_ELSE(c, other) \
    do { if (!(c)) { host_assert_failed(#c, __FILE__, __LINE__); other; } } while (0)
#define NV_ASSERT_OR_ELSE_STR(c, str, other) NV_ASSERT_OR_ELSE(c, other)
#define NV_ASSERT_OK(s) NV_ASSERT((s) == NV_OK)
#define NV_ASSERT_OK_OR_RETURN(s) \
    do { NV_STATUS host_s_ = (s); if (host_s_ != NV_OK) { host_assert_failed(#s, __FILE__, __LINE__); return host_s_; } } while (0)
#define NV_ASSERT_OK_OR_GOTO(st, s, label) \
    do { (st) = (s); if ((st) != NV_OK) { host_assert_failed(#s, __FILE__, __LINE__); goto label; } } while (0)
#define NV_ASSERT_TRUE_OR_GOTO(st, c, err, label) \
    do { if (!(c)) { host_assert_failed(#c, __FILE__, __LINE__); (st) = (err); goto label; } } while (0)
#define NV_CHECKED_ONLY(x) x

/* NV_CHECK_*: a failed check is not an invariant violation, only a path. */
#define NV_CHECK(level, c) ((void)(c))
#define NV_CHECK_OR_RETURN(level, c, r) do { if (!(c)) return (r); } while (0)
#define NV_CHECK_OR_RETURN_VOID(level, c) do { if (!(c)) return; } while (0)
#define NV_CHECK_OR_GOTO(level, c, label) do { if (!(c)) goto label; } while (0)
#define NV_CHECK_OK_OR_RETURN(level, s) \
    do { NV_STATUS host_s_ = (s); if (host_s_ != NV_OK) return host_s_; } while (0)
#define NV_CHECK_OK_OR_GOTO(st, level, s, label) \
    do { (st) = (s); if ((st) != NV_OK) goto label; } while (0)

#define DBG_BREAKPOINT() ((void)0)

#ifdef __cplusplus
}
#endif

#endif
