#!/usr/bin/env python3
"""Summarize a snapshot of the video memory map of the ogkm series.

The driver patch "nvidia: export the video memory map of PMA in procfs"
adds vidmem_layout and vidmem_bitmap under /proc/driver/nvidia/gpus/<bdf>/
(see docs/driver-internals.md). Take a snapshot and summarize it:

  G=/proc/driver/nvidia/gpus/0000:01:00.0
  cat $G/vidmem_layout > layout.txt
  dd if=$G/vidmem_bitmap of=bm.bin bs=28672
  vidmem-analyze.py layout.txt bm.bin

Prints per region the frames set in each plane, the free frames (neither
unpinned nor pinned), the largest free run, the number of free runs, the
free 2 MiB blocks aligned to the region's frame 0, and a histogram of the
free runs by size (power of two floor, in 64 KiB frames).
"""
import sys
layout, bm = sys.argv[1], sys.argv[2]
L = open(layout).read().split('\n')
planes = next(l for l in L if l.startswith('planes ')).split()[1:]
CF = int(next(l for l in L if l.startswith('chunk_frames ')).split()[1])
regions = []
for l in L:
    if l.startswith('region '):
        t = l.split(); d = dict(zip(t[2::2], t[3::2])); regions.append((int(t[1]), int(d['frames']), int(d['offset'])))
data = open(bm, 'rb').read()
for rid, frames, off in regions:
    bits = [bytearray() for _ in planes]
    pos = off; first = 0
    while first < frames:
        n = min(CF, frames - first); w = (n + 63) // 64
        for p in range(len(planes)):
            bits[p] += data[pos:pos + w * 8]; pos += w * 8
        first += n
    # bits[p] is little-endian words; with chunk word-aligned (CF%64==0) frame f is bit f of the plane stream
    ints = [int.from_bytes(b, 'little') for b in bits]
    mask = (1 << frames) - 1
    used = (ints[0] | ints[1]) & mask
    print(f"region {rid}: frames {frames}")
    for p, name in enumerate(planes):
        print(f"  {name:11s} {bin(ints[p] & mask).count('1')}")
    free = mask & ~used
    print(f"  free        {bin(free).count('1')}")
    s = bin(free)[2:][::-1].ljust(frames, '0')
    runs = [len(r) for r in s.split('0') if r]  # s has '1' for a free frame
    print(f"  largest free run {max(runs) if runs else 0} frames ({(max(runs) if runs else 0) * 64 // 1024} MiB), free runs {len(runs)}")
    free2m = sum(1 for i in range(0, frames - 31, 32) if (free >> i) & 0xffffffff == 0xffffffff)
    print(f"  free aligned 2 MiB blocks (from region frame 0) {free2m}")
    hist = {}
    for r in runs:
        k = 1 << (r.bit_length() - 1); hist[k] = hist.get(k, 0) + 1
    print("  free runs by size (frames, power of two floor): " + ' '.join(f"{k}:{hist[k]}" for k in sorted(hist)))
