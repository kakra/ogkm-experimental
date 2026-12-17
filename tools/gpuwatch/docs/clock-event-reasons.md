# Clock event reasons

NVML reports why the GPU does not run at the clocks it could, as a bit
mask (`nvmlDeviceGetCurrentClocksEventReasons`). gpuwatch shows each bit as
an LED under the sidebar entries, in the strips on the Power, Clocks and
Temperature pages, and explains it in the LED's tooltip. Several bits can
be set at once; an LED glows on for 5 s after its bit clears.

The strips have a row per kind of reason, with the reasons the GPU
reports: Power (SW power cap, HW power brake, board limit), Thermal (SW
and HW thermal), Hardware (HW slowdown) and Routine (idle, applications
clocks, sync boost, display clocks, reliability). A row shows the
largest share of time one of its reasons was active, in the colour of
the most severe one: Power in the GPU power's yellow, Thermal in the GPU
temperature's orange, HW slowdown rose, Routine grey-blue; the strip's
tooltip names them with their shares.

| LED | Bit | Name | Meaning and when it lights |
|---|---|---|---|
| IDLE | 0x1 | GPU idle | Nothing runs on the GPU and the clocks drop to idle. Normal on the desktop, during loading screens and between bursts of work; with a game running it means the GPU waits for the CPU or a frame limiter. |
| APP | 0x2 | Application clocks | The clocks are held at the application clocks set with `nvidia-smi --applications-clocks`. Not used by current drivers on GeForce cards; seeing it means someone set them. |
| PWR | 0x4 | SW power cap | The driver keeps the clocks below what the load asks for, to stay within the power limit. Normal under heavy load at high resolutions; a lowered power limit makes it light earlier. With PWR lit the card is power-limited, not thermal- or voltage-limited. |
| HWS | 0x8 | HW slowdown | The hardware cut the clocks by half or more: temperature too high, an external power brake signal (e.g. from the power supply) or the fast trigger against overcurrent. NVIDIA notes it may also show briefly during P-state or clock changes, so a single blip means little; frequent or lasting HWS under load points to power delivery or cooling. |
| SYNC | 0x10 | Sync boost | The clocks follow a sync boost group of several GPUs (set with `nvidia-smi`). Not seen on a single desktop GPU. |
| STH | 0x20 | SW thermal | The driver lowers the clocks to keep the GPU and memory below their maximum operating temperature. Points to cooling: fan curve, airflow, dust, the memory temperature in particular. |
| HTH | 0x40 | HW thermal | The hardware cut the clocks by half or more because the temperature was too high. Should not happen with working cooling. |
| BRK | 0x80 | HW power brake | The hardware cut the clocks by half or more because an external power brake was asserted, e.g. by the power supply or the system. Points to the power delivery: supply, cables, connectors. |
| DISP | 0x100 | Display clocks | The clocks are limited by the current display clock setting. |
| BRD | 0x200 | Board limit | A limit of the board rather than the GPU, e.g. of the voltage regulators or the input power. Rare. NVIDIA names this bit without documenting its exact source. |
| REL | 0x400 | Reliability | The reliability voltage limit: the GPU runs at the highest voltage NVIDIA allows for longevity, so the clocks stop at the top of the voltage/frequency curve. Lights only under full, unlimited load, e.g. `vkcube` without vsync or a game without a frame limit that is not power-limited; not with a frame limit, vsync below the GPU's capacity, or while PWR holds the clocks lower. It means the GPU runs as fast as its curve allows. NVIDIA names this bit without further documentation. |

On AMD GPUs the reasons come from the firmware's throttle status in
`gpu_metrics` (`indep_throttle_status`, the kernel's `SMU_THROTTLER_*`
bits), sorted into the LEDs above: the power limits (PPT, SPL, fast and
slow PPT, PPM) as PWR, the regulators' current limits (TDC, EDC) and
APCC as BRD, the temperature limits as STH, VRHOT as HTH, PROCHOT as HWS
and the lifetime limit FIT as REL. Only these LEDs show, with tooltips
on what the firmware's bits mean.

Two further LEDs belong to the ogkm series rather than NVML:

| LED | Source | Meaning |
|---|---|---|
| VRAM | `/proc/driver/nvidia/vram_pressure` | Lights while a counter increases: refused video memory allocations, retries with smaller pages, fallbacks to system memory, failed maps. Frequent activity means video memory is full; the Driver events page shows which counters and how much, the Memory page's event strip when each counted. |
| FIX | `/proc/driver/nvidia/fix_hits` | Lights while a counter increases: one of the series' fixes took its path, i.e. a case happened that the unpatched driver would have handled wrongly. The Driver events page lists each fix, the LED's tooltip the latest. |
