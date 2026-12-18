// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

// The kernel's clock source (sysfs clocksource0). Wine and Proton answer
// QueryPerformanceCounter through clock_gettime; on x86 that is fast and
// fine-grained only with the TSC. On another source (hpet, acpi_pm,
// after the kernel found the TSC unstable) a game's timer gets coarse
// and slow, and motion can look uneven while the frame times stay
// smooth.
namespace clocksource {

struct Info
{
    bool read = false;              // false where the files were missing
    std::string current;            // "tsc", "hpet"
    std::vector<std::string> available;
};

// Reads current_clocksource and available_clocksource in dir.
Info read(const std::string &dir = "/sys/devices/system/clocksource/clocksource0");

enum class Problem {
    None,
    NotTsc,         // another source, though the TSC is available
    TscUnstable,    // the TSC is not even available: marked unstable
};
// Only on x86, where the TSC is the fast source.
Problem problemOf(const Info &info, bool x86);

constexpr bool kX86 =
#if defined(__x86_64__) || defined(__i386__)
    true;
#else
    false;
#endif

} // namespace clocksource
