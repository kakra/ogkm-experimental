// SPDX-License-Identifier: MIT
#include "hwmon.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <tuple>

#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace {

struct TypeInfo
{
    const char *type;
    const char *unit;
    double scale;
};

// Units of Documentation/hwmon/sysfs-interface.rst
constexpr TypeInfo kTypes[] = {
    {"temp", "°C", 1e-3},      // millidegree Celsius
    {"power", "W", 1e-6},      // microwatt
    {"fan", "RPM", 1.0},
    {"freq", "MHz", 1e-6},     // Hz
    {"in", "V", 1e-3},         // millivolt
    {"curr", "A", 1e-3},       // milliampere
};

// Files outside the <type><N>_<attr> scheme, as the nvidia hwmon device
// of the series and amdgpu provide them.
struct ExtraInfo
{
    const char *file;
    const char *type;
    const char *label;
    const char *unit;
    double scale;
};

constexpr ExtraInfo kExtras[] = {
    {"gpu_busy_percent", "busy", "gpu", "%", 1.0},
    {"mem_busy_percent", "busy", "mem", "%", 1.0},
    {"mem_info_vram_used", "vram", "used", "GiB", 1.0 / (1u << 30)},
    {"mem_info_vram_total", "vram", "total", "GiB", 1.0 / (1u << 30)},
};

const TypeInfo *typeOf(const std::string &type)
{
    for (const auto &t : kTypes)
        if (type == t.type)
            return &t;
    return nullptr;
}

std::string readLine(const std::string &path)
{
    std::ifstream f(path);
    std::string line;
    std::getline(f, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == ' '))
        line.pop_back();
    return line;
}

std::vector<std::string> listDir(const std::string &dir)
{
    std::vector<std::string> names;
    if (DIR *d = opendir(dir.c_str())) {
        while (dirent *e = readdir(d)) {
            if (e->d_name[0] != '.')
                names.emplace_back(e->d_name);
        }
        closedir(d);
    }
    std::sort(names.begin(), names.end());
    return names;
}

// "temp12_input" -> type "temp", channel 12, attr "input"
bool splitName(const std::string &file, std::string &type, int &channel, std::string &attr)
{
    size_t digit = file.find_first_of("0123456789");
    size_t underscore = file.find('_', digit);
    if (digit == 0 || digit == std::string::npos || underscore == std::string::npos)
        return false;
    type = file.substr(0, digit);
    auto [ptr, ec] = std::from_chars(file.data() + digit, file.data() + underscore, channel);
    if (ec != std::errc() || ptr != file.data() + underscore)
        return false;
    attr = file.substr(underscore + 1);
    return true;
}

bool isValueAttr(const std::string &attr)
{
    static const char *const kAttrs[] = {"input", "average", "cap", "max", "crit", "min",
                                         "highest", "lowest", "target"};
    return std::find(std::begin(kAttrs), std::end(kAttrs), attr) != std::end(kAttrs);
}

} // namespace

HwmonDevice::~HwmonDevice()
{
    close();
}

HwmonDevice::HwmonDevice(HwmonDevice &&other) noexcept
{
    *this = std::move(other);
}

HwmonDevice &HwmonDevice::operator=(HwmonDevice &&other) noexcept
{
    if (this != &other) {
        close();
        m_dir = std::move(other.m_dir);
        m_device = std::move(other.m_device);
        m_sensors = std::move(other.m_sensors);
        m_fds = std::move(other.m_fds);
        other.m_dir.clear();
        other.m_fds.clear();
        other.m_sensors.clear();
    }
    return *this;
}

std::vector<std::string> HwmonDevice::find(const std::string &root, const std::string &name)
{
    std::vector<std::string> dirs;
    for (const auto &entry : listDir(root)) {
        std::string dir = root + '/' + entry;
        if (readLine(dir + "/name") == name)
            dirs.push_back(dir);
    }
    return dirs;
}

bool HwmonDevice::open(const std::string &dir, std::string &error)
{
    close();

    for (const auto &file : listDir(dir)) {
        HwmonSensor s;
        auto extra = std::find_if(std::begin(kExtras), std::end(kExtras),
                                  [&](const ExtraInfo &e) { return file == e.file; });
        if (extra != std::end(kExtras)) {
            int fd = ::open((dir + '/' + file).c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0)
                continue;
            s.file = file;
            s.type = extra->type;
            s.channel = int(extra - std::begin(kExtras));
            s.attr = "input";
            s.label = extra->label;
            s.unit = extra->unit;
            s.scale = extra->scale;
            m_sensors.push_back(std::move(s));
            m_fds.push_back(fd);
            continue;
        }
        if (!splitName(file, s.type, s.channel, s.attr) || !isValueAttr(s.attr))
            continue;
        const TypeInfo *info = typeOf(s.type);
        if (!info)
            continue;
        int fd = ::open((dir + '/' + file).c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0)
            continue;
        s.file = file;
        s.unit = info->unit;
        s.scale = info->scale;
        s.label = readLine(dir + '/' + s.type + std::to_string(s.channel) + "_label");
        if (s.label.empty())
            s.label = s.type + std::to_string(s.channel);
        m_sensors.push_back(std::move(s));
        m_fds.push_back(fd);
    }

    if (m_sensors.empty()) {
        error = dir + ": no sensors";
        return false;
    }

    // Group by type in the order of kTypes, then the extras, then channel,
    // input first.
    std::vector<size_t> order(m_sensors.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    auto rank = [](const HwmonSensor &s) {
        int t = 0;
        while (t < int(std::size(kTypes)) && kTypes[t].type != s.type)
            ++t;
        return std::make_tuple(t, s.channel, s.attr != "input", s.attr);
    };
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return rank(m_sensors[a]) < rank(m_sensors[b]); });
    std::vector<HwmonSensor> sensors;
    std::vector<int> fds;
    for (size_t i : order) {
        sensors.push_back(std::move(m_sensors[i]));
        fds.push_back(m_fds[i]);
    }
    m_sensors = std::move(sensors);
    m_fds = std::move(fds);

    char link[4096];
    ssize_t n = readlink((dir + "/device").c_str(), link, sizeof(link) - 1);
    if (n > 0) {
        std::string target(link, size_t(n));
        m_device = target.substr(target.rfind('/') + 1);
    }

    m_dir = dir;
    error.clear();
    return true;
}

void HwmonDevice::close()
{
    for (int fd : m_fds)
        ::close(fd);
    m_fds.clear();
    m_sensors.clear();
    m_device.clear();
    m_dir.clear();
}

void HwmonDevice::read(std::vector<double> &values) const
{
    values.assign(m_sensors.size(), std::numeric_limits<double>::quiet_NaN());
    char buf[32];
    for (size_t i = 0; i < m_fds.size(); ++i) {
        ssize_t n = pread(m_fds[i], buf, sizeof(buf) - 1, 0);
        if (n <= 0)
            continue;   // -ENODATA while suspended, or another error
        const char *end = buf + n;
        while (end > buf && (end[-1] == '\n' || end[-1] == ' '))
            --end;
        long long raw = 0;
        auto [ptr, ec] = std::from_chars(buf, end, raw);
        if (ec == std::errc() && ptr == end && ptr != buf)
            values[i] = double(raw) * m_sensors[i].scale;
    }
}
