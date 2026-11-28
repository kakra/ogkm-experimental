// SPDX-License-Identifier: MIT
#pragma once

#include <string>

// What the nvidia driver tells about a GPU in procfs.
struct GpuInfo
{
    std::string model;      // "NVIDIA GeForce RTX 3080 Ti"
    std::string vbios;      // "94.02.71.40.4c"
    int minor = -1;         // device minor, the N of /dev/nvidiaN
};

// Parses <procDir>/gpus/<pciAddress>/information ("Key: value" lines).
bool readGpuInfo(const std::string &procDir, const std::string &pciAddress, GpuInfo &info);
// The driver version from the first line of <procDir>/version, e.g.
// "620.73.04"; empty if not found.
std::string readDriverVersion(const std::string &procDir);
// A model name for display: without a leading "NVIDIA ".
std::string shortModelName(const std::string &model);
