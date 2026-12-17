// SPDX-License-Identifier: MIT
#pragma once

#include "activity.h"
#include "systemfans.h"

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class SeriesStore;

// The system's fans and the board's temperatures as gpuwatch records
// them, apart from what a window shows: a store per fan (rpm) and per
// temperature (°C), read once a second, and whether a fan stands while
// the CPU is warm.
class FanChannel
{
public:
    // root: the hwmon class directory; config: gpuwatch-sensors.conf.
    explicit FanChannel(const std::string &root = "/sys/class/hwmon", const std::string &config = std::string());
    ~FanChannel();
    FanChannel(const FanChannel &) = delete;
    FanChannel &operator=(const FanChannel &) = delete;

    const SystemFans &fans() const { return m_fans; }
    const SystemTemps &temps() const { return m_temps; }
    // A changed configuration, as SystemFans::applyConfig().
    void applyConfig(const std::string &config) { m_fans.applyConfig(config); }

    // Called at every sample of gpuwatch, interval_ns apart; reads every
    // fourth time, the Super I/O drivers refresh about once a second.
    // cpuTemp is the CPU package's, for a fan that stands. True when it
    // read; nothing is read without fans and temperatures. Once start()
    // was called, it reads nothing itself and takes what the thread read
    // since the last time, false if nothing new.
    bool sample(int64_t now_ns, int64_t interval_ns, double cpuTemp);

    // Reads in a thread of its own from now on, once a second: a drive's
    // temperature is a command to the drive (an NVMe admin command, a
    // SMART request through drivetemp) and takes 3 to 15 ms each, 30 to
    // 45 ms per round on a system with a few drives, too long for the
    // thread that samples and draws. A drive that sleeps or hangs only
    // delays the thread.
    void start();
    bool started() const { return m_thread.joinable(); }
    // For tests: blocks until the thread has published a reading newer
    // than the last one sample() took.
    void waitForReading();

    // The latest readings, NaN where unreadable, in the order of fans()
    // and temps().sensors().
    const std::vector<double> &rpm() const { return m_rpm; }
    // When the latest reading was taken, 0 before the first.
    int64_t readNs() const { return m_readNs; }
    const std::vector<double> &celsius() const { return m_celsius; }
    SeriesStore *fanStore(size_t fan) const { return m_fanStores[fan].get(); }
    SeriesStore *tempStore(size_t sensor) const { return m_tempStores[sensor].get(); }
    // A fan shown that turned stands at 0 rpm while the CPU package is at
    // 70 °C or more.
    const Activity &stopped() const { return m_stopped; }

private:
    void store(int64_t now, int64_t interval, double cpuTemp, const std::vector<double> &values);
    void run();

    SystemFans m_fans;
    SystemTemps m_temps;
    std::vector<double> m_rpm, m_celsius;
    std::vector<std::unique_ptr<SeriesStore>> m_fanStores, m_tempStores;
    Activity m_stopped{5'000'000'000LL};
    int m_tick = 0;
    int64_t m_readNs = 0;

    // The inputs of fans and temperatures, read by the thread; the
    // temperatures' values are in m°C.
    std::vector<std::string> m_inputs;
    std::thread m_thread;
    std::mutex m_mutex;
    std::condition_variable m_wake, m_published;
    bool m_stop = false;
    std::vector<double> m_values;           // under m_mutex
    uint64_t m_round = 0, m_taken = 0;      // m_round under m_mutex
};
