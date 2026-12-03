// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

namespace gpuwatch_layer {

// Launchers and helpers that draw with Vulkan (directly or through DXVK)
// but are no game, and gpuwatch itself: left out unless allowed.
const std::vector<std::string> &builtInBlacklist();

// The names to leave out after gpuwatch-layer.conf: the built-in ones
// except those named by "allow=<name>" lines, and those of
// "blacklist=<name>" lines. Names compare without regard to case.
std::vector<std::string> blacklistFrom(const std::string &config);

// Whether a process is left out: its comm or the base name of argv[0]
// (the .exe under Wine) is one of the names.
bool leftOut(const std::vector<std::string> &names, const char *comm, const char *exe);

// Whether a process is let in whatever the lists say: allow is the value
// of GPUWATCH_ALLOW, the name of one program (null or empty: none).
bool allowedBy(const char *allow, const char *comm, const char *exe);

} // namespace gpuwatch_layer
