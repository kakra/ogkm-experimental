# Host tests

Tests of single code paths of the driver series that run as normal programs
on the build host: no GPU, no kernel module, no reboot. They catch logic
errors in the bookkeeping of the series (wrong cache keys, missing resets,
races between a failed scan and a free) before the driver is installed.

The idea comes from the host-side RM tests in maseckt's fork of the open
kernel modules, which cut driver functions out and run them against small C
stubs. No code is taken from there; this is an own implementation.

## How it works

A test is a C file in a subdirectory (`pma/`, ...). Its header names the
driver code it needs:

```c
//@ covers "<title>"
//@ requires <path> "<text>"   skip unless the driver file contains <text>
//@ unit <path>                compile a whole driver file as its own object
//@ local <path>               compile a helper of tools/host-tests
//@ extract <name> <path> <symbol>...
//@ cflags <flag>...
//@ args <arg>...
//@ mutant <name> <path> "<from>" "<to>"
//@ hook <name> <path> "<from>" "<to>"
```

Driver files are compiled unchanged against the headers of the driver tree.
The headers in `shim/include` come first and replace the parts that need a
kernel: NvPort locks (which record who holds them, so a test can check the
lock discipline), memory, asserts, `os*` calls and the scrubber. `extract`
cuts whole functions, macros or file-scope declarations out of a file, at
their syntactic boundaries, for code that cannot be compiled as a unit, such
as the kernel interface layer; `kernel/linux.h` stands in for the part of
the Linux kernel such code uses.

`run.py` builds every test with gcc and clang under AddressSanitizer and
UndefinedBehaviorSanitizer; a test passes with exit code 0. Then it builds
every mutant: a small, deliberate break of the driver code that the test is
written to see. A mutant that does not make the test fail is reported as a
failure, because it means the test cannot see that bug. A hook is a
switch the test puts into the driver code in every build, such as a way to
turn one skip off in one of two systems it compares; the test learns from
`HOST_HOOK_<NAME>` whether the text was found.

`covers` names a patch of the series the test is for, by its title: titles
survive a rebase, hashes and numbers do not. Given the exported patches with
`--series`, the runner fails a test that covers a title the series does not
have, so a renamed or dropped patch does not leave its test running into
nothing, and a test whose patches are all there may not be skipped.

`host_case()` runs each case of a test in a forked child, so one failing case
does not hide the others.

## Running

Needs Python 3, gcc and/or clang with the sanitizer runtimes, and a driver
source tree with the series applied (for example the `driver` submodule).
No kernel headers are needed.

```bash
tools/host-tests/run.py driver
tools/host-tests/run.py --cc clang --only neg-cache --no-mutants driver
```

Build files go to `build/host-tests/<cc>/<test>/` of this repository, or the
directory given with `--build`. `-v` prints the output of passing tests too.

Without a driver checkout, `source-tree.sh` builds the tree from NVIDIA's
archive of the release tag and the exported series in `patches/<release>`:

```bash
tools/host-tests/source-tree.sh build/tree <release>.tar.gz
tools/host-tests/run.py build/tree
```

The workflow `.github/workflows/host-tests.yml` does the same on every push
that changes the series or the tests, with gcc and clang, and checks the
titles the tests cover against the exported series.

## Where tests go

A test lives here, not in the driver branch, so that the exported series
stays free of it for everyone who takes the patches. A new test, or a change
of a test, goes into the same commit as the export that brings the patch it
covers, and names that patch with `covers`. Each state of the repository is
then checkable on its own.

## Tests

| Test | Code under test |
|---|---|
| `kernel/arena` | Arena of pageblocks for small order-0 sysmem allocations, cut out of `nv-vm.c` with `extract` and run on a fake memory (`kernel/linux.c`): random allocations, frees with pages still referenced elsewhere, idle trims, shrinker scans and failures of every allocation the arena makes, checked after each step against the counters, the free and dirty maps, the caching type and the contents of every page handed out. |
| `kernel/sysmem` | The sysmem allocation path: `nv_alloc_system_pages()` and `nv_free_system_pages()` with the page pools (cached and uncached, scrubber, shrinkers, trim) and the block path (whole pageblocks, the reserve of pageblock pairs, its growth and its refill from CMA) cut out of `nv-vm.c`, on a fake memory with a CMA area (the arena is left out). Random allocations of every size, order and caching type, frees, pins by another holder, fragmentation, time passing and shrinker scans, with failures of every allocation, store and caching change, checked against the pools, the reserve, the CMA blocks held, the caching type and contents of every page, the direct map pages of whole pageblocks, which pages a trim gives back, and an empty fake memory after teardown. Physically contiguous allocations of one page or one higher order chunk are mixed in, and the pages array of a caching change can fail to allocate, which sends the change page by page. `SYSMEM_UC_FAIL=0` turns off the failed caching changes. |
| `rm/dma-unmap` | Unmaps from a VirtualMemory across both sides: the resource server's split and rollback of its inter-mappings, `virtmemUnmapFrom()` with the partial unmap alignment and the staged split of the DMA records, the record list and the freeing of leftover records, cut out of `rs_server.c`, `rs_resource.c`, `virtual_mem.c` and `mapping_list.c` onto the real btree, map and list containers, with a model of the GPU page tables behind `dmaFreeMap()`. Random maps of four memories with 4 KiB and 64 KiB mapping pages, full and partial unmaps of any range, failures of `dmaFreeMap()` and of every allocation, and a teardown that may leave records for the destructor, checked against the pages each record maps, the key ranges, that every record stays reachable through an inter-mapping of its memory, that the pages inside an inter-mapping stay mapped, that a retained unmap changed nothing, and an empty state at the end. Directed cases for the paths the random steps cannot reach: an unmap of an unregistered range, of a server fragment that starts in a released page, and one whose start lies in another memory's record. |
| `rm/gvas-free` | Mappings that stay in a GPU VA block and the loop that unmaps them when the block is freed: the real VA heap (`eheap_old.c`) and the mapping tree of `gpu_vaspace.c` (map, unmap with the split of a partial unmap, `_gvaspaceInternalFree()`), with a model of the MMU walker. Fixed sequences (a free whose walk context is gone, blocks allocated over a block freed with a mapping left) and random reservations, maps, partial unmaps and frees with failures of allocations and page table walks, checked that every mapping lies in its allocated block, that free blocks and new blocks have no mappings and that every free ends. |
| `rm/mapping-reuse` | The mapping reuse database of the dynamic BAR1 mappings (`mapping_reuse.c` on the real map container) behind a model of BAR1 and its map and unmap callbacks as `kbusMapFbAperture_GM107()` uses them. Random maps with and without reuse, single range and discontiguous, with failures of every allocation and of BAR1 space, and unmaps of earlier results, checked against which BAR1 pages are mapped and for what, the references of every tracked entry, overlaps, the physical maps of the contexts, the area a failed map returns, and an empty database and allocator at the end. |
| `pma/from-top` | Which contiguous allocations `nv_pma_large_from_top` places from the top: three PMA systems get the same random history, with and without `bForcePersistence`, scrub on free, eviction and two regions, then one request of random size, alignment and flags goes to each, with the switch on, off, and off with `PMA_ALLOCATE_REVERSE_ALLOC`. The switch must never change the status, must leave requests that are unpinned, persistent by their own flag, partial or placed by the caller exactly where they were, must place the others like a reverse request, and a request that fails must leave the same state as with the switch off. |
| `pma/placement` | Best fit for small allocations and the reserve at the bottom for them: best fit checked against the smallest free run computed from the frames (alignment, regions of odd size, two regions, discontiguous pages from the smallest runs), requests held above the reserve against an address range above it, placement from the top against a reverse request, eviction when best fit finds no free run, the switches changed at run time with and without the negative cache, the reserve events of each request and an eviction into the reserve with a model of UVM's choice of root chunks, the cap of the reserve on small regions, frag_fail of a held request, the refusal of a held request that only fits in the reserve, and best fit on a region of a 12 GiB card with localized blocks at word boundaries. `placement digest` prints a hash of a fixed history with every switch off, to compare trees. |
| `pma/neg-cache` | Cache of failed PMA allocations: a request is only rejected without a scan if the same scan would fail. Directed cases plus a twin comparison of random sequences (one system with the cache, one with the cache invalidated before every request and without the skip of the scrubber wait for want of a run), with frees and scrub completions injected at every release of the PMA lock, one or two regions and the placement from the top switched at run time. |
| `pma/scan-direction` | Contiguous scan of a region map from the bottom and from the top, against a plain search over the frames: same runs found, lowest and highest start, with and without evictable frames and the scrubbing mask. |
| `pma/scrub-wait` | Skipped scrubber waits and retries of failed PMA allocations: a skip must not change the result, including partial allocations. |
| `pma/scrub-window` | An allocation between the free that marks frames scrubbing and its submit to the scrubber: it fails as upstream, and the next one gets the frames. |
| `pma/scrub-pending` | The count of frees between marking frames scrubbing and submitting them: set only inside that window, zero after every free (with a scrubber, without one, with a failing submission), and inside the window the scrubber wait is not skipped as idle. |
| `pma/largest-free` | pmaGetLargestFree() and the free run above the reserve that frag_fail reports, against a naive count over single used frames, pairs and random sets. |
| `pma/reserve-fit` | `reserve_held_would_fit`: a held request that fails counts when the whole region has a long enough run but the part above the reserve has none; not when neither has one, when the request was not held, placed, or answered by the negative cache. |
| `pma/reverse-align` | Reverse contiguous requests next to localized blocks: aligned, outside the blocks, the highest free run. |
| `nvkms/core-notifier` | The wait for an EVO core notifier on a simulated clock: it ends on a stopped GET, not on a slow one, and within a bounded time on a GET that switches between two values. |

The PMA tests share `pma/env.c`: a PMA instance on fake regions of 64 KiB
frames, a scrubber model (FIFO, completed on demand or immediately) and an
eviction model.
