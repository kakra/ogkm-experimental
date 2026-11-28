// SPDX-License-Identifier: MIT
#include "gpuinfo.h"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <regex>

namespace {

std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

} // namespace

bool readGpuInfo(const std::string &procDir, const std::string &pciAddress, GpuInfo &info)
{
    std::ifstream f(procDir + "/gpus/" + pciAddress + "/information");
    if (!f)
        return false;
    std::string line;
    bool any = false;
    while (std::getline(f, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos)
            continue;
        const std::string key = trim(line.substr(0, colon));
        const std::string value = trim(line.substr(colon + 1));
        if (key == "Model") {
            info.model = value;
            any = true;
        } else if (key == "Video BIOS") {
            info.vbios = value;
        } else if (key == "Device Minor") {
            info.minor = std::atoi(value.c_str());
        }
    }
    return any;
}

std::string readDriverVersion(const std::string &procDir)
{
    std::ifstream f(procDir + "/version");
    std::string line;
    if (!std::getline(f, line))
        return {};
    static const std::regex version(R"(\b(\d+\.\d+(\.\d+)?)\b)");
    std::smatch m;
    // The first dotted number after "Module" or "Kernel Module".
    const size_t module = line.find("Module");
    const std::string tail = module == std::string::npos ? line : line.substr(module);
    if (std::regex_search(tail, m, version))
        return m[1];
    return {};
}

std::string shortModelName(const std::string &model)
{
    const std::string prefix = "NVIDIA ";
    return model.rfind(prefix, 0) == 0 ? model.substr(prefix.size()) : model;
}
