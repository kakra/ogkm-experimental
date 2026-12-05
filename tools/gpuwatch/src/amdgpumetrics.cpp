// SPDX-License-Identifier: MIT
#include "amdgpumetrics.h"

#include "nvml.h"

#include <cmath>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

namespace {

// The fields gpuwatch reads, by their offsets in the kernel's structs
// (offsetof on x86_64; the structs are naturally aligned, so the same on
// every ABI). -1: not in this layout.
struct Layout
{
    int format, content;
    size_t size;
    int temp, hotspot, memTemp, socTemp;
    int socketPower, gfxPower, cpuPower, socPower;
    int gfxClock, memClock, fan, indepThrottle;
};

constexpr Layout kLayouts[] = {
    // Format 1: system_clock_counter first in 1.0, later after the power.
    {1, 0, 80, 16, 18, 20, -1, 34, -1, -1, -1, 54, 58, 72, -1},
    {1, 1, 96, 4, 6, 8, -1, 22, -1, -1, -1, 54, 58, 72, -1},
    {1, 2, 104, 4, 6, 8, -1, 22, -1, -1, -1, 54, 58, 72, -1},
    {1, 3, 120, 4, 6, 8, -1, 22, -1, -1, -1, 54, 58, 72, 112},
    // Format 2.
    {2, 0, 120, 16, -1, -1, 18, 44, 50, 46, 48, 80, 84, -1, -1},
    {2, 1, 120, 4, -1, -1, 6, 40, 46, 42, 44, 76, 80, -1, -1},
    {2, 2, 128, 4, -1, -1, 6, 40, 46, 42, 44, 76, 80, -1, 120},
    {2, 3, 152, 4, -1, -1, 6, 40, 46, 42, 44, 76, 80, -1, 120},
    {2, 4, 168, 4, -1, -1, 6, 40, 46, 42, 44, 76, 80, -1, 120},
};

// A little-endian field; NaN where it is not in the layout or is 0xffff.
double u16(const unsigned char *p, int offset, double scale)
{
    if (offset < 0)
        return NAN;
    const unsigned v = unsigned(p[offset]) | unsigned(p[offset + 1]) << 8;
    return v == 0xffff ? NAN : double(v) * scale;
}

uint64_t u64(const unsigned char *p, int offset)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i)
        v = v << 8 | p[offset + i];
    return v;
}

} // namespace

uint64_t amdThrottleReasons(uint64_t t)
{
    // SMU_THROTTLER_*_BIT of the kernel's amdgpu_smu.h.
    const auto bits = [t](int from, int to) {
        const uint64_t mask = (to - from == 63 ? ~uint64_t(0) : ((uint64_t(1) << (to - from + 1)) - 1)) << from;
        return (t & mask) != 0;
    };
    uint64_t r = 0;
    if (bits(0, 7) || bits(56, 56))     // PPT0..3, SPL, FPPT, SPPT, SPPT_APU; PPM
        r |= NvmlReason::SwPowerCap;
    if (bits(16, 23))                   // TDC_GFX..TDC_CVIP, EDC_CPU, EDC_GFX, APCC
        r |= NvmlReason::BoardLimit;
    if (bits(32, 43))                   // TEMP_GPU..TEMP_LIQUID1
        r |= NvmlReason::SwThermal;
    if (bits(44, 45))                   // VRHOT0, VRHOT1
        r |= NvmlReason::HwThermal;
    if (bits(46, 47))                   // PROCHOT_CPU, PROCHOT_GFX
        r |= NvmlReason::HwSlowdown;
    if (bits(57, 57))                   // FIT
        r |= NvmlReason::Reliability;
    return r;
}

uint64_t amdThrottleReasonMask()
{
    return NvmlReason::SwPowerCap | NvmlReason::BoardLimit | NvmlReason::SwThermal | NvmlReason::HwThermal
           | NvmlReason::HwSlowdown | NvmlReason::Reliability;
}

bool parseAmdGpuMetrics(const void *data, size_t size, AmdGpuMetrics &out)
{
    out = AmdGpuMetrics();
    if (size < 4)
        return false;
    const auto *p = static_cast<const unsigned char *>(data);
    const int format = p[2], content = p[3];
    const Layout *layout = nullptr;
    for (const Layout &l : kLayouts) {
        if (l.format == format && l.content == content)
            layout = &l;
    }
    if (!layout || size < layout->size)
        return false;

    out.format = format;
    out.content = content;
    // Format 1 has °C and W, format 2 0.01 °C and mW.
    const double temp = format == 1 ? 1.0 : 0.01;
    const double power = format == 1 ? 1.0 : 0.001;
    out.temp = u16(p, layout->temp, temp);
    out.hotspot = u16(p, layout->hotspot, temp);
    out.memTemp = u16(p, layout->memTemp, temp);
    out.socTemp = u16(p, layout->socTemp, temp);
    out.socketPower = u16(p, layout->socketPower, power);
    out.gfxPower = u16(p, layout->gfxPower, power);
    out.cpuPower = u16(p, layout->cpuPower, power);
    out.socPower = u16(p, layout->socPower, power);
    out.gfxClock = u16(p, layout->gfxClock, 1.0);
    out.memClock = u16(p, layout->memClock, 1.0);
    out.fanRpm = u16(p, layout->fan, 1.0);
    if (layout->indepThrottle >= 0) {
        out.throttle = u64(p, layout->indepThrottle);
        // All ones: the firmware does not fill it.
        out.haveThrottle = out.throttle != ~uint64_t(0);
        if (!out.haveThrottle)
            out.throttle = 0;
    }
    return true;
}

bool readAmdGpuMetrics(const std::string &path, AmdGpuMetrics &out)
{
    out = AmdGpuMetrics();
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    // The largest known table is 168 bytes; the kernel's newer ones are
    // longer, and a read of all of them in one go keeps them consistent.
    unsigned char buf[4096];
    const ssize_t n = ::read(fd, buf, sizeof buf);
    ::close(fd);
    return n > 0 && parseAmdGpuMetrics(buf, size_t(n), out);
}
