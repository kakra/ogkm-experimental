#!/usr/bin/env python3
"""Count pages whose migratetype differs from their pageblock's, by origin.

By default, counts the non-movable pages that lie in Movable pageblocks:
these keep a 2 MB block from being compacted. Origins are matched against
the allocation stack (NVIDIA sysmem, zswap, pins, btrfs, slab, ...), and the
result is listed per origin and per minute since boot.

Usage: cat /sys/kernel/debug/page_owner > po.txt     (as root)
       python3 -I tools/trace/page-owner-mixed.py po.txt [--since-min M]
               [--top N] [--all]

Needs the kernel parameter page_owner=on. Reads a saved dump, not the live
file. --all counts every page whose migratetype differs from its block's.
"""
import re, sys, collections, argparse

HDR = re.compile(r'Page allocated via order (\d+), mask (\S+).*?\((.*?)\), ts (\d+) ns')
PFN = re.compile(r'PFN (0x[0-9a-f]+|\d+) type (\w+) Block (\d+) type (\w+)')

# First match in the stack wins, order matters.
CATS = [
    ('nvidia sysmem',  ('nv_alloc_system_pages', 'nv_alloc_contig_pages', 'nv_alloc_pages')),
    ('nvidia other',   ('nvidia', 'nv_', 'uvm_', 'os_alloc_mem', 'nvkms')),
    ('zs handle',      ('cache_alloc_handle',)),
    ('zs zspage meta', ('cache_alloc_zspage',)),
    ('zswap entry',    ('zswap_entry_cache_alloc',)),
    ('zswap other',    ('zswap_', 'zs_malloc')),
    ('udmabuf/pin',    ('memfd_pin_folios', 'udmabuf', 'pin_user_pages', 'gup_')),
    ('direct-map PT',  ('__change_page_attr', '_set_pages_array', 'set_memory_')),
    ('page tables',    ('pte_alloc', '__pte_alloc', 'pmd_alloc', 'pud_alloc')),
    ('btrfs',          ('btrfs_',)),
    ('page cache',     ('filemap_alloc_folio', 'page_cache_ra', '__filemap_get_folio')),
    ('bcache',         ('bch_',)),
    ('slab',           ('allocate_slab', 'new_slab', '___slab_alloc')),
    ('kernel stack',   ('alloc_thread_stack', 'copy_process')),
]

ALLOC_INTERNAL = ('post_alloc_hook', 'prep_new_page', 'get_page_from_freelist', 'alloc_pages',
                  'alloc_frozen_pages', 'folio_alloc', 'alloc_pages_mpol', '__alloc_', 'alloc_slab_page',
                  'page_owner', 'set_page_owner')

def classify(stack):
    for name, keys in CATS:
        for line in stack:
            if any(k in line for k in keys):
                return name
    for line in stack:
        fn = line.split('+')[0]
        if not any(k in fn for k in ALLOC_INTERNAL):
            return 'other:' + fn
    return 'other:?'

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('dump')
    ap.add_argument('--since-min', type=float, default=0, help='ignore allocations made before boot+M minutes')
    ap.add_argument('--top', type=int, default=25)
    ap.add_argument('--all', action='store_true',
                    help='count every mismatch, not only non-movable pages in Movable blocks')
    a = ap.parse_args()

    pages = collections.Counter()        # mixed pages per category
    blocks = collections.defaultdict(set) # mixed blocks per category
    comms = collections.defaultdict(collections.Counter)
    bymin = collections.defaultdict(collections.Counter)
    total_mixed = 0
    rec = None

    def flush(r):
        nonlocal total_mixed
        if not r or r.get('ptype') is None or r['ptype'] == r['btype']:
            return
        if not a.all and not (r['btype'] == 'Movable' and r['ptype'] != 'Movable'):
            return
        if r['ts'] / 6e10 < a.since_min:
            return
        n = 1 << r['order']
        cat = classify(r['stack'])
        total_mixed += n
        pages[cat] += n
        blocks[cat].add(r['block'])
        comms[cat][r['comm']] += n
        bymin[int(r['ts'] / 6e10)][cat] += n

    with open(a.dump, errors='replace') as f:
        for line in f:
            m = HDR.match(line)
            if m:
                flush(rec)
                rec = {'order': int(m.group(1)), 'comm': m.group(3), 'ts': int(m.group(4)),
                       'ptype': None, 'stack': []}
                continue
            if rec is None:
                continue
            m = PFN.match(line)
            if m:
                rec['ptype'], rec['block'], rec['btype'] = m.group(2), int(m.group(3)), m.group(4)
            elif line.startswith(' ') and line.strip():
                rec['stack'].append(line.strip())
        flush(rec)

    print(f'mixed pages: {total_mixed} ({total_mixed * 4 / 1024:.0f} MiB)\n')
    print(f'{"origin":24} {"pages":>9} {"MiB":>7} {"blocks":>7}  top comms')
    for cat, n in pages.most_common(a.top):
        top = ', '.join(f'{c} {v}' for c, v in comms[cat].most_common(3))
        print(f'{cat:24} {n:9} {n*4/1024:7.1f} {len(blocks[cat]):7}  {top}')
    print('\nmixed pages by allocation minute since boot (top origins):')
    for minute in sorted(bymin):
        row = ', '.join(f'{c} {v}' for c, v in bymin[minute].most_common(4))
        print(f'{minute:5} min  {row}')

if __name__ == '__main__':
    main()
