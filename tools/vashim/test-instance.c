/*
 * Test of the one-shim-per-process rule (instance_init in vashim.c). A and B are two builds of the shim library, i.e.
 * two files, as a second copy of the shim would be. This program dlopen()s:
 *   1  A, with RTLD_GLOBAL like a preloaded library, then a hard link to A under another name: the loader returns A's
 *      handle (one file is one object), and A logs no SKIP line
 *   2  B: it finds A's marker, stays passive and logs one SKIP line that names itself as passive and A as active
 *      (B's own references to the exported marker bind to A's, which comes first in the global scope)
 *   3  B unloaded and loaded again, several times: the passive copy closes its log, no descriptor is left open
 *   4  (in a child, before A is loaded) PAIR, a library that needs two further copies C and D: both are mapped
 *      before either constructor runs, and exactly one of them goes passive
 *   5  (in a child, only with LAYER, the layer build) LAYER pins itself when it is loaded: after dlclose() it is
 *      still loaded
 * usage: test-instance A B PAIR LOGDIR [LAYER]   (exit 0 = all checks pass)
 *
 * SPDX-License-Identifier: MIT
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int fails;
static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok)
        fails++;
}

/* Lines of this process's log that contain WHAT; the line of the first one into LINE. */
static int log_count(const char *dir, const char *what, char *line, size_t cap)
{
    char p[512], b[1024];
    snprintf(p, sizeof p, "%s/vashim-%d.log", dir, (int)getpid());
    FILE *f = fopen(p, "r");
    if (!f)
        return 0;
    int n = 0;
    while (fgets(b, sizeof b, f))
        if (strstr(b, what) && n++ == 0 && line)
            snprintf(line, cap, "%s", b);
    fclose(f);
    return n;
}

static int open_fds(void)
{
    DIR *d = opendir("/proc/self/fd");
    int n = 0;
    if (!d)
        return -1;
    while (readdir(d))
        n++;
    closedir(d);
    return n;
}

/* Case 4, in a child: the process has no copy loaded yet. */
static int pair_child(const char *pair, const char *dir)
{
    char p[512];
    snprintf(p, sizeof p, "%s/vashim-%d.log", dir, (int)getpid());
    unlink(p);
    void *h = dlopen(pair, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    int n = log_count(dir, "SKIP", NULL, 0);
    printf("%s 4: of two copies loaded together, exactly one goes passive (%d SKIP lines)\n", n == 1 ? "PASS" : "FAIL",
           n);
    fflush(stdout);
    return n == 1 ? 0 : 1;
}

/* Case 5, in a child: the process has no copy loaded yet. */
static int pin_child(const char *layer, const char *unused)
{
    (void)unused;
    void *h = dlopen(layer, RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    dlclose(h);
    int ok = dlopen(layer, RTLD_NOW | RTLD_NOLOAD) != NULL;
    printf("%s 5: the layer build pins itself when it is loaded\n", ok ? "PASS" : "FAIL");
    fflush(stdout);
    return ok ? 0 : 1;
}

static int run_child(int (*fn)(const char *, const char *), const char *a, const char *b)
{
    fflush(stdout);
    pid_t c = fork();
    if (c == 0)
        _exit(fn(a, b));
    int ws = 0;
    waitpid(c, &ws, 0);
    return WIFEXITED(ws) && WEXITSTATUS(ws) == 0;
}

int main(int argc, char **argv)
{
    if (argc != 5 && argc != 6) {
        fprintf(stderr, "usage: %s A B PAIR LOGDIR [LAYER]\n", argv[0]);
        return 2;
    }
    const char *dir = argv[4];
    setenv("NDX12_VASHIM_LOG", dir, 1);
    if (!run_child(pair_child, argv[3], dir))
        fails++;
    if (argc == 6 && !run_child(pin_child, argv[5], NULL))
        fails++;
    char p[512];
    snprintf(p, sizeof p, "%s/vashim-%d.log", dir, (int)getpid());
    unlink(p);

    void *a = dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL);
    if (!a) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    char link_path[512];
    snprintf(link_path, sizeof link_path, "%s/instance-hardlink-%d.so", dir, (int)getpid());
    unlink(link_path);
    if (link(argv[1], link_path) != 0) {
        perror("link");
        return 2;
    }
    void *a2 = dlopen(link_path, RTLD_NOW | RTLD_LOCAL);
    unlink(link_path);
    check(a2 == a, "1: the same file under another name is the object already loaded");
    check(log_count(dir, "SKIP", NULL, 0) == 0, "1: the first copy stays active");

    void *b = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    if (!b) {
        fprintf(stderr, "%s\n", dlerror());
        return 2;
    }
    check(b != a, "2: another file is another object");
    char line[1024] = "";
    int n = log_count(dir, "SKIP", line, sizeof line);
    char want[1200];
    snprintf(want, sizeof want, " self %s active %s:", argv[2], argv[1]);
    check(n == 1 && strstr(line, want) != NULL, "2: the second copy logs one SKIP line, itself passive, A active");

    int fds = open_fds();
    for (int i = 0; i < 5; i++) {
        dlclose(b);
        b = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
        if (!b) {
            fprintf(stderr, "%s\n", dlerror());
            return 2;
        }
    }
    check(open_fds() == fds, "3: reloading the passive copy leaves no descriptor open");

    printf("%s %d failed\n", fails ? "TEST_FAIL" : "TEST_PASS", fails);
    return fails ? 1 : 0;
}
