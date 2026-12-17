# Compatibility and limitations

## Tested configurations

gpuwatch has been tested on one system so far:

- GPU: GeForce RTX 3080 Ti, driver 620.73.04 with the ogkm series.
- Desktop: KDE Plasma with kwin_wayland. The own title bar, resizing
  through the edge grips and the keep-above button (through a KWin script)
  were tested there; X11 sessions and other Wayland compositors were not.
- Built and run on a Gentoo host (Qt 6.11, GCC 16) and in a Debian 13
  distrobox (Qt 6.8, GCC 14).
- Frame data: 64-bit Vulkan applications, natively (`vkcube`) and through
  Proton with DXVK, also inside the Steam Linux Runtime (sniper).

### Other GPUs

What applies to other GPUs, from the code:

| Part | NVIDIA only? |
|---|---|
| Vulkan layer, Frames and Bottleneck pages, GPU time | No: plain Vulkan, timestamp queries as every driver offers them. Untested on other drivers. |
| CPU time of an application's threads | No: `/proc/<pid>/task/*/schedstat` and `stat`. |
| Intel GPUs (i915, xe) | Clock, time out of RC6, the memory of its clients, on i915 the engines' busy time (render, video) and, integrated, power from RAPL; see [Data sources](data-sources.md). Tested on an i915 iGPU (UHD Graphics 630); xe only against a fake sysfs. Intel dGPUs' own hwmon device (power, temperature, fans) is not read yet. |
| AMD GPUs (amdgpu) | **Experimental.** Power, temperatures with the hotspot, clocks, busy, memory controller busy, VRAM (on APUs with GTT), the fans' duty, the engines and their processes from fdinfo, and the clock event reasons from `gpu_metrics`; see [Data sources](data-sources.md). Written from the sysfs dumps of an RX 9060 XT and a Steam Deck and tested against copies of them with `--sys`; not run on AMD hardware yet. |
| hwmon sensor cards | The nvidia device of the ogkm series; `--hwmon DIR` can point at another device, whose sensors are read by the nvidia device's labels (`gpu`, `mem`). |
| Clock event reasons | NVML; on AMD from `gpu_metrics`. |
| P-state, PCIe throughput, fans, video engines | Yes: NVML (AMD's fans from hwmon, its video engines from fdinfo). |
| GPU name, driver version | Name from `pci.ids` for all GPUs; the NVIDIA name, minor, VBIOS and driver version from `/proc/driver/nvidia`. |
| Driver events (`vram_pressure`, `fix_hits`) | Yes: counters of the ogkm series. |
| Driver sysmem (`/proc/driver/nvidia/sysmem`) | Yes: gauge of the ogkm series. |
| PCIe link badge | No: the PCI device's `current_link_speed` and `current_link_width`; integrated GPUs have no link. |

## Limitations

- GPU sensors for NVIDIA with the hwmon device of the ogkm series, Intel
  and AMD GPUs (experimental, not run on AMD hardware yet); see
  [Other GPUs](#other-gpus). NVML's values (P-state, PCIe traffic,
  NVDEC and NVENC) are NVIDIA only.
- A view for each GPU: every GPU's cards and pages exist side by side.
- No recording or export of the data yet; only screenshots.
- Frame data only from Vulkan applications (which covers DXVK and
  vkd3d-proton), and only 64-bit ones.
- With the own title bar (the default), KWin draws no shadow around the
  window and offers no window menu on the title bar; its keyboard shortcuts
  still work. `--server-decorations` brings the normal frame back.
