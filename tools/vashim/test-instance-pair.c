/*
 * Case 4 of test-instance.c. Built with -DTAG=<x> into copy <x> of the shim, it adds the function vashim_tag_<x>;
 * built without TAG it is the pair library, which calls the tags of copies C and D, so that it needs both and the
 * loader maps both before it runs their constructors.
 *
 * SPDX-License-Identifier: MIT
 */
#ifdef TAG
#define CAT2(a, b) a##b
#define CAT(a, b) CAT2(a, b)
__attribute__((visibility("default"))) int CAT(vashim_tag_, TAG)(void) { return 1; }
#else
int vashim_tag_c(void);
int vashim_tag_d(void);
int vashim_test_pair(void) { return vashim_tag_c() + vashim_tag_d(); }
#endif
