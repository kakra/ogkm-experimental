// SPDX-License-Identifier: MIT
#include "blacklist.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace gpuwatch_layer {

namespace {

bool sameName(const std::string &a, const char *b)
{
    if (a.size() != std::strlen(b))
        return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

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

const std::vector<std::string> &builtInBlacklist()
{
    static const std::vector<std::string> names = {
        // Steam's browser and overlay.
        "steamwebhelper", "steamwebhelper.exe", "gameoverlayui",
        // Store launchers under Wine and Proton.
        "EpicGamesLauncher.exe", "EpicWebHelper.exe", "GalaxyClient.exe", "GalaxyClient Helper.exe",
        "upc.exe", "UbisoftConnect.exe", "UplayWebCore.exe", "EADesktop.exe", "EALauncher.exe", "Origin.exe",
        "Battle.net.exe", "LauncherPatcher.exe", "SocialClubHelper.exe", "2KLauncher.exe",
        "Paradox Launcher.exe", "dowser.exe",
        // Games' own launchers.
        "EDLaunch.exe",
        // Embedded browsers of launchers.
        "CefSharp.BrowserSubprocess.exe", "msedgewebview2.exe", "QtWebEngineProcess", "QtWebEngineProcess.exe",
        // Editors that present only on demand: their frame times mean nothing.
        "zed-editor", "zed", "lapce", "neovide",
        // Lock screens, logout dialogs and login greeters: no place for gpuwatch.
        "kscreenlocker_greet", "ksmserver-logout-greeter", "plasma-login-greeter", "sddm-greeter",
        "sddm-greeter-qt6", "lightdm-gtk-greeter", "slick-greeter",
        // Desktop shells: they draw on demand, and Plasma's Qt Quick may move
        // to Vulkan. GPUWATCH_ALLOW lets one in.
        "plasmashell", "krunner", "gnome-shell",
        // gpuwatch itself.
        "gpuwatch",
    };
    return names;
}

std::vector<std::string> blacklistFrom(const std::string &config)
{
    std::vector<std::string> allowed, added;
    size_t pos = 0;
    while (pos < config.size()) {
        size_t end = config.find('\n', pos);
        if (end == std::string::npos)
            end = config.size();
        const std::string line = trim(config.substr(pos, end - pos));
        pos = end + 1;
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#')
            continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (value.empty())
            continue;
        if (key == "blacklist")
            added.push_back(value);
        else if (key == "allow")
            allowed.push_back(value);
    }
    std::vector<std::string> names;
    for (const std::string &name : builtInBlacklist()) {
        if (std::none_of(allowed.begin(), allowed.end(),
                         [&](const std::string &a) { return sameName(a, name.c_str()); }))
            names.push_back(name);
    }
    names.insert(names.end(), added.begin(), added.end());
    return names;
}

bool allowedBy(const char *allow, const char *comm, const char *exe)
{
    if (!allow)
        return false;
    const std::string name = trim(allow);
    return !name.empty() && (sameName(name, comm) || sameName(name, exe));
}

bool leftOut(const std::vector<std::string> &names, const char *comm, const char *exe)
{
    return std::any_of(names.begin(), names.end(),
                       [&](const std::string &n) { return sameName(n, comm) || sameName(n, exe); });
}

} // namespace gpuwatch_layer
