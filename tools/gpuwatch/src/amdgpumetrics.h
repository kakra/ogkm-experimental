// SPDX-License-Identifier: MIT
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

// amdgpu's gpu_metrics file: a binary table the power management
// firmware fills, in one of the layouts of the kernel's
// kgd_pp_interface.h (struct gpu_metrics_vX_Y). The header says which:
// format 1 is a discrete GPU's, format 2 an APU's. What gpuwatch knows:
//
// - 1.0 to 1.3: discrete GPUs from Vega to RDNA4 (an RX 9060 XT writes
//   1.3). Temperatures in °C, power in W.
// - 2.0 to 2.4: APUs from Raven to Van Gogh (the Steam Deck writes 2.4).
//   Temperatures in 0.01 °C, power in mW.
//
// Not decoded: the busy shares. Their unit depends on the firmware (the
// Steam Deck's 2.4 has %, Renoir's 2.2 0.01 %, and Van Gogh's own
// tables both), where gpu_busy_percent is always %. Format 3 (Strix)
// and the Instinct layouts (1.4 on) are not known yet.
struct AmdGpuMetrics
{
    int format = 0, content = 0;

    // NaN where the layout lacks the value or the firmware left it out
    // (0xffff).
    double temp = NAN;          // °C: edge (format 1), the GFX block (format 2)
    double hotspot = NAN;       // °C: the junction, format 1
    double memTemp = NAN;       // °C: the VRAM, format 1
    double socTemp = NAN;       // °C: format 2
    double socketPower = NAN;   // W: the board's PPT (format 1), the whole APU (format 2)
    double gfxPower = NAN;      // W: the GFX block, format 2
    double cpuPower = NAN;      // W: the CPU cores, format 2
    double socPower = NAN;      // W: the rest of the APU, format 2
    double gfxClock = NAN;      // MHz, current
    double memClock = NAN;      // MHz, current (uclk)
    double fanRpm = NAN;        // format 1

    // Why the firmware holds the clocks back: the SMU_THROTTLER_* bits of
    // the kernel's amdgpu_smu.h, the same for every ASIC. In 1.3 and from
    // 2.2 on; haveThrottle false before.
    bool haveThrottle = false;
    uint64_t throttle = 0;

    bool integrated() const { return format == 2; }
};

// The SMU_THROTTLER_* bits of a table as the NVML clock event reasons
// gpuwatch shows (NvmlReason bits):
// - the power limits (PPT0..3, SPL, FPPT, SPPT, SPPT_APU) and PPM as
//   SwPowerCap;
// - the current limits of the voltage regulators (TDC, EDC) and APCC as
//   BoardLimit;
// - the temperature limits (TEMP_*) as SwThermal, VRHOT as HwThermal;
// - PROCHOT, asserted from outside, as HwSlowdown;
// - FIT, the firmware's limit for the chip's lifetime, as Reliability.
uint64_t amdThrottleReasons(uint64_t throttle);
// All NvmlReason bits amdThrottleReasons() gives.
uint64_t amdThrottleReasonMask();

// Decodes a table; false if it is too short or of a layout gpuwatch does
// not know.
bool parseAmdGpuMetrics(const void *data, size_t size, AmdGpuMetrics &out);

// Reads and decodes the file; false if it cannot be read or decoded.
bool readAmdGpuMetrics(const std::string &path, AmdGpuMetrics &out);
