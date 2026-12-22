// SPDX-License-Identifier: MIT
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstring>
#include <string>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "frameclients.h"

namespace {

constexpr int64_t kSecond = 1'000'000'000LL;
constexpr int64_t kStep = 250'000'000LL;

// Plays the layer: a file in dir with a valid header.
struct Writer
{
    std::string path;
    gpuwatch_shm_header *h = nullptr;

    Writer(const QString &dir, int pid, uint64_t startTime, int seq, const char *exe)
    {
        path = (dir + QStringLiteral("/" GPUWATCH_SHM_PREFIX "%1-%2").arg(pid).arg(seq)).toStdString();
        const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd < 0 || ftruncate(fd, GPUWATCH_SHM_FILE_SIZE) != 0)
            return;
        void *map = mmap(nullptr, GPUWATCH_SHM_FILE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (map == MAP_FAILED)
            return;
        h = static_cast<gpuwatch_shm_header *>(map);
        h->version = GPUWATCH_SHM_VERSION;
        h->header_size = GPUWATCH_SHM_HEADER_SIZE;
        h->record_size = sizeof(gpuwatch_shm_record);
        h->record_count = GPUWATCH_SHM_RECORDS;
        h->gpu_offset = GPUWATCH_SHM_GPU_OFFSET;
        h->gpu_record_size = sizeof(gpuwatch_shm_gpu_record);
        h->gpu_record_count = GPUWATCH_SHM_GPU_RECORDS;
        h->pid = pid;
        h->start_time = startTime;
        h->swapchain_seq = uint32_t(seq);
        h->width = 2560;
        h->height = 1440;
        h->present_mode = 2;
        std::strncpy(h->exe, exe, sizeof(h->exe) - 1);
        std::strncpy(h->comm, "game", sizeof(h->comm) - 1);
        std::strncpy(h->engine_name, "DXVK", sizeof(h->engine_name) - 1);
        h->magic = GPUWATCH_SHM_MAGIC;
    }
    ~Writer()
    {
        if (h)
            munmap(h, GPUWATCH_SHM_FILE_SIZE);
    }
    // Frames every frame_ns from t_ns on; each worked work_ns of app_ns.
    int64_t frames(int64_t t_ns, int n, int64_t frame_ns, uint32_t work_ns = 1'000'000)
    {
        for (int i = 0; i < n; ++i, t_ns += frame_ns)
            gpuwatch_shm_write(h, uint64_t(t_ns), uint32_t(frame_ns - 20000), 20000,
                               uint32_t(frame_ns - 20000 - work_ns), 0, 4242);
        return t_ns;
    }
    bool exists() const { return access(path.c_str(), F_OK) == 0; }
};

int self()
{
    return int(getpid());
}

} // namespace

class TestFrameClients : public QObject
{
    Q_OBJECT

private slots:
    void readsAProcessesFrames()
    {
        QTemporaryDir dir;
        Writer w(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        QVERIFY(w.h);
        // Frames before gpuwatch looked are skipped.
        int64_t t = w.frames(kSecond, 100, 10'000'000);
        FrameClients clients(dir.path().toStdString());
        clients.scan(t);
        QCOMPARE(int(clients.clients().size()), 1);
        const FrameClient &c = *clients.clients().front();
        QCOMPARE(c.label(), std::string("Game.exe · DXVK · 2560×1440 · FIFO"));
        // An older layer: no device.
        QCOMPARE(c.device.vendor, 0u);

        // 25 frames of 10 ms in a quarter second, one of them 30 ms.
        t = w.frames(t, 12, 10'000'000);
        t = w.frames(t + 20'000'000, 13, 10'000'000);
        clients.sample(t, kStep);
        const Bucket &ft = c.frameTime.tier(0).back();
        QCOMPARE(ft.min, 10.0);
        QCOMPARE(ft.max, 30.0);
        QVERIFY(std::abs(c.fps.tier(0).back().last - 1000.0 * 25 / 270.0) < 1e-6);
        QVERIFY(c.presenting(t));
        QCOMPARE(c.presentTid(), 4242);

        const auto stats = c.stats(t);
        QCOMPARE(stats.frames10s, size_t(25));
        QVERIFY(std::abs(stats.min10s - 1000.0 / 30.0) < 1e-3);
        // 10 ms frames, 1 ms of work, 20 µs in present: the rest waited
        // for the image.
        QVERIFY(std::abs(stats.acquire10s - 8.98) < 1e-3);
        QVERIFY(stats.low1_10s > 30 && stats.low1_10s <= 100.0 + 1e-6);

        // Sample without frames: the frame in flight bounds the rate.
        clients.sample(t + kStep, kStep);
        QVERIFY(std::abs(c.frameTime.tier(0).back().last - 250.0 - 10.0) < 1e-6);
    }

    void lowsArePercentilesOfTheFrameTime()
    {
        FrameClient c;
        // 1000 frames: 5 ms, but every 100th 10 ms and two of 25 ms.
        std::vector<FrameRecord> frames;
        int64_t t = kSecond;
        for (int i = 0; i < 1000; ++i) {
            t += (i == 500 || i == 900) ? 25'000'000 : (i % 100 == 7) ? 10'000'000 : 5'000'000;
            FrameRecord r;
            r.present_ns = t;
            frames.push_back(r);
        }
        c.addFrames(t, 10 * kSecond, frames, kSecond);
        auto s = c.stats(t);
        QCOMPARE(s.frames10s, size_t(1000));
        // 99th percentile: a 10 ms frame; 99.9th: a 25 ms frame.
        QCOMPARE(s.low1_10s, 100.0);
        QCOMPARE(s.low01_10s, 40.0);
        QCOMPARE(s.min10s, 40.0);
        QCOMPARE(s.low01_60s, 40.0);
        QCOMPARE(s.p95[0], 5.0);
        QCOMPARE(s.p99[1], 10.0);
        QCOMPARE(s.p999[1], 25.0);

        // One frame fewer in the window: no 0.1 % low.
        FrameClient d;
        frames.pop_back();
        d.addFrames(frames.back().present_ns, 10 * kSecond, frames, kSecond);
        s = d.stats(frames.back().present_ns);
        QVERIFY(std::isnan(s.low01_10s));
        QVERIFY(!std::isnan(s.low1_10s));
    }

    // A game that stops presenting while it loads: after gapNs() without
    // a frame its series have holes, not a frame time that climbs, the
    // gap's share of each sample is recorded, and the frame that ends it
    // is no frame of the statistics.
    void aGapWithoutFramesIsAHole()
    {
        FrameClient c;
        QCOMPARE(c.gapNs(), FrameClient::kMinGapNs);
        // 60 fps for a second.
        std::vector<FrameRecord> frames;
        int64_t t = kSecond;
        for (int i = 0; i < 60; ++i) {
            t += 16'666'667;
            FrameRecord r;
            r.present_ns = t;
            frames.push_back(r);
        }
        const int64_t last = t;
        c.addFrames(2 * kSecond, kStep, frames, kSecond);
        QCOMPARE(c.gaps.tier(0).back().last, 0.0);
        // Four times the median is less than the least gap.
        QCOMPARE(c.gapNs(), FrameClient::kMinGapNs);

        // Up to the threshold the frame in flight counts as one.
        c.addFrames(last + kSecond / 2, kStep, {}, last);
        QCOMPARE(c.gapSince(last + kSecond / 2), int64_t(0));
        QVERIFY(qAbs(c.frameTime.tier(0).back().last - 500.0) < 1e-6);
        QCOMPARE(c.gaps.tier(0).back().last, 0.0);
        // Past it, a gap: holes, the share of the sample in it.
        c.addFrames(last + kSecond + kStep / 2, kStep, {}, last);
        QCOMPARE(c.gapSince(last + kSecond + kStep / 2), last);
        QVERIFY(c.frameTime.tier(0).back().empty());
        QVERIFY(c.fps.tier(0).back().empty());
        QVERIFY(qAbs(c.gaps.tier(0).back().last - 0.5) < 1e-9);
        c.addFrames(last + 3 * kSecond, kStep, {}, last);
        QCOMPARE(c.gaps.tier(0).back().last, 1.0);
        QVERIFY(!c.presenting(last + 3 * kSecond));

        // Frames again: the first ends the gap and is none of the frame
        // times; the sample is in the gap up to it.
        std::vector<FrameRecord> again;
        int64_t u = last + 3 * kSecond + kStep / 2;
        for (int i = 0; i < 10; ++i) {
            FrameRecord r;
            r.present_ns = u;
            again.push_back(r);
            u += 16'666'667;
        }
        c.addFrames(last + 3 * kSecond + kStep, kStep, again, last);
        QCOMPARE(c.gapSince(last + 3 * kSecond + kStep), int64_t(0));
        QVERIFY(qAbs(c.gaps.tier(0).back().last - 0.5) < 1e-9);
        QVERIFY(c.frameTime.tier(0).back().max < 17.0);
        const FrameClient::Stats st = c.stats(last + 3 * kSecond + kStep);
        QCOMPARE(st.frames10s, size_t(60 + 9));
        QVERIFY(st.min10s > 59.0);
        QVERIFY(c.window(last + 3 * kSecond + kStep, kSecond).spike < 1.01);
    }

    // At a low frame rate the threshold follows the frames: at 4 fps a
    // gap takes 1 s, at 2 fps 2 s.
    void theGapFollowsSlowFrames()
    {
        FrameClient c;
        std::vector<FrameRecord> frames;
        int64_t t = kSecond;
        for (int i = 0; i < 10; ++i) {
            t += 500'000'000;
            FrameRecord r;
            r.present_ns = t;
            frames.push_back(r);
        }
        c.addFrames(t, 5 * kSecond, frames, kSecond);
        QCOMPARE(c.gapNs(), 2 * kSecond);
        c.addFrames(t + 3 * kSecond / 2, kStep, {}, t);
        QCOMPARE(c.gapSince(t + 3 * kSecond / 2), int64_t(0));
        QVERIFY(!c.frameTime.tier(0).back().empty());
    }

    void takesGpuTimesFromTheirOwnRing()
    {
        QTemporaryDir dir;
        Writer w(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        FrameClients clients(dir.path().toStdString());
        clients.scan(kSecond);
        // 20 frames of 10 ms; the GPU was busy 9.5 ms of each: GPU-limited.
        int64_t t = w.frames(kSecond, 20, 10'000'000);
        for (int i = 0; i < 20; ++i)
            gpuwatch_shm_gpu_write(w.h, uint64_t(kSecond + i * 10'000'000), uint64_t(i), 9'500'000,
                                   9'800'000, 3);
        clients.sample(t, kStep);
        const FrameClient &c = *clients.clients().front();
        QCOMPARE(c.gpuTime.tier(0).back().last, 9.5);
        auto s = c.stats(t);
        QCOMPARE(s.gpuFrames10s, size_t(20));
        QCOMPARE(s.gpu10s, 9.5);
        QVERIFY(std::abs(s.gpuMax - 1000.0 / 9.5) < 1e-3);
        QVERIFY(s.gpuLimited);
        // The window's share: GPU time over frame time, never above 1.
        const auto win = c.window(t, kSecond);
        QVERIFY(std::abs(win.gpuShare - 0.95) < 0.06);
        QVERIFY(win.gpuShare <= 1.0);
    }

    // A thread that presents and is blocked all but 0.3 ms of each 10 ms
    // frame, now in the present call (9 ms), now in a wait after it, as
    // DXVK's presenter does. A record's present time lies in the next
    // frame's interval: counted with its own frame, the frames after a
    // long present seemed blocked for longer than they took.
    void aWaitCountsInTheFrameItLiesIn()
    {
        QTemporaryDir dir;
        Writer w(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        FrameClients clients(dir.path().toStdString());
        clients.scan(kSecond);
        const uint32_t ms = 1'000'000, frame = 10 * ms, work = 300'000;
        int64_t t = kSecond;
        uint32_t spent = 0;
        auto present = [&](uint32_t presentSpent) {
            const uint32_t app = frame - spent;
            gpuwatch_shm_write(w.h, uint64_t(t), app, presentSpent, 0, app - work, 4242);
            spent = presentSpent;
            t += frame;
        };
        // Short, long, short, long present; then, in the next sample, the
        // frame after the long one, whose present time was in the first.
        for (uint32_t p : {ms / 5, 9 * ms, ms / 5, 9 * ms})
            present(p);
        clients.sample(t, kStep);
        for (uint32_t p : {ms / 5, 9 * ms})
            present(p);
        clients.sample(t, kStep);
        const FrameClient &c = *clients.clients().front();
        const auto win = c.window(t, kSecond);
        QCOMPARE(win.frames, size_t(5));
        QCOMPARE(win.frameMs, 10.0);
        // 9.7 ms of each 10 ms blocked, never more than the frame took.
        QVERIFY(std::abs(win.blockedMs - 9.7) < 1e-3);
    }

    void leavesFilesOfOtherVersionsAlone()
    {
        QTemporaryDir dir;
        // A file of a dead process, but in another layout: pid and start
        // time can't be trusted, so it is neither read nor removed.
        Writer old(dir.path(), 0x7ffffff0, 1234, 0, "Old.exe");
        old.h->version = GPUWATCH_SHM_VERSION - 1;
        FrameClients clients(dir.path().toStdString());
        clients.scan(kSecond);
        QVERIFY(clients.clients().empty());
        QCOMPARE(clients.incompatible().size(), size_t(1));
        QCOMPARE(clients.incompatible().front().pid, 0x7ffffff0);
        QCOMPARE(clients.incompatible().front().version, GPUWATCH_SHM_VERSION - 1);
        QVERIFY(!clients.incompatible().front().running());
        clients.scan(60 * kSecond);
        QVERIFY(old.exists());
        QVERIFY(clients.clients().empty());
        // Gone from the list once the file is gone.
        unlink(old.path.c_str());
        clients.scan(61 * kSecond);
        QVERIFY(clients.incompatible().empty());
    }

    void tellsARunningApplicationWithAnotherLayerVersion()
    {
        QTemporaryDir dir;
        Writer old(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        old.h->version = GPUWATCH_SHM_VERSION + 1;
        FrameClients clients(dir.path().toStdString());
        clients.scan(kSecond);
        QVERIFY(clients.clients().empty());
        QCOMPARE(clients.incompatible().size(), size_t(1));
        const auto &i = clients.incompatible().front();
        QCOMPARE(i.pid, self());
        QCOMPARE(i.version, GPUWATCH_SHM_VERSION + 1);
        QVERIFY(i.running());
        QVERIFY(!i.comm.empty());
    }

    void findsAnApplicationThatRanLongBeforeGpuwatch()
    {
        QTemporaryDir dir;
        Writer w(dir.path(), self(), processStartTime(self()), 3, "Game.exe");
        // Ten minutes at 60 fps: the ring wrapped many times.
        int64_t t = w.frames(kSecond, 36000, 16'666'667);
        FrameClients clients(dir.path().toStdString());
        clients.scan(t);
        QCOMPARE(clients.activeCount(), 1);
        t = w.frames(t, 15, 16'666'667);
        clients.sample(t, kStep);
        const FrameClient &c = *clients.clients().front();
        QVERIFY(c.presenting(t));
        QCOMPARE(c.stats(t).frames10s, size_t(15));
        QVERIFY(std::abs(c.fps.tier(0).back().last - 60.0) < 0.1);
        QVERIFY(w.exists());
    }

    void aVanishedFileEndsTheClient()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        {
            Writer w(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
            clients.scan(kSecond);
            QCOMPARE(clients.activeCount(), 1);
            unlink(w.path.c_str());
        }
        clients.scan(2 * kSecond);
        QCOMPARE(clients.activeCount(), 0);
        QCOMPARE(int(clients.clients().size()), 1);
        QVERIFY(clients.clients().front()->ended);
    }

    void aNewSwapchainContinuesTheClient()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        {
            Writer first(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
            clients.scan(kSecond);
            unlink(first.path.c_str());
        }
        // The first swapchain is gone before the next one has its file.
        clients.scan(2 * kSecond);
        QCOMPARE(clients.activeCount(), 0);
        Writer second(dir.path(), self(), processStartTime(self()), 1, "Game.exe");
        clients.scan(3 * kSecond);
        QCOMPARE(int(clients.clients().size()), 1);
        QCOMPARE(clients.activeCount(), 1);
    }

    void aRecreatedSwapchainUpdatesItsSize()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        Writer first(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        int64_t t = first.frames(kSecond, 10, 10'000'000);
        clients.scan(t);
        t = first.frames(t, 25, 10'000'000);
        clients.sample(t, kSecond / 4);
        const FrameClient &c = *clients.clients().front();
        QCOMPARE(c.swapchainText(), std::string("2560×1440, FIFO (vsync), VkFormat 0, sRGB (SDR)"));
        // Resized to 4K with HDR10 and without vsync: the new swapchain
        // takes the frames, its file has the new values.
        Writer second(dir.path(), self(), processStartTime(self()), 1, "Game.exe");
        second.h->width = 3840;
        second.h->height = 2160;
        second.h->present_mode = 0;
        second.h->format = 64;
        second.h->color_space = 1000104008;
        clients.scan(t);
        t = second.frames(t, 25, 10'000'000);
        clients.sample(t, kSecond / 4);
        QCOMPARE(int(clients.clients().size()), 1);
        QCOMPARE(c.label(), std::string("Game.exe · DXVK · 3840×2160 · Immediate · HDR10"));
        // The old one is still there: equal presents, the larger wins.
        QCOMPARE(c.swapchainText(), std::string("3840×2160, Immediate (no vsync), A2B10G10R10, HDR10 (HDR); "
                                                "also 2560×1440 FIFO at 25 fps, not counted"));
    }

    void theSwapchainWithTheMostPresentsIsTheMainOne()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        // A small second swapchain (a launcher overlay) beside the game's.
        Writer game(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        Writer small(dir.path(), self(), processStartTime(self()), 1, "Game.exe");
        small.h->width = 640;
        small.h->height = 360;
        int64_t t = kSecond;
        clients.scan(t);
        for (int i = 0; i < 4; ++i) {
            game.frames(t, 15, 16'666'667);
            small.frames(t, 2, 125'000'000);
            t += kSecond / 4;
            clients.sample(t, kSecond / 4);
        }
        const FrameClient &c = *clients.clients().front();
        QCOMPARE(c.width, 2560u);
        QCOMPARE(int(c.others.size()), 1);
        QCOMPARE(c.others.front().width, 640u);
        QCOMPARE(c.others.front().fps, 8.0);
        QVERIFY(c.swapchainText().find("also 640×360 FIFO at 8 fps, not counted") != std::string::npos);
        // A frame of the small one more in one sample does not switch.
        small.frames(t, 20, 1'000'000);
        game.frames(t, 15, 16'666'667);
        t += kSecond / 4;
        clients.sample(t, kSecond / 4);
        QCOMPARE(c.width, 2560u);
    }

    void ofEqualPresentsTheLargerIsTheMainOne()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        Writer big(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        Writer small(dir.path(), self(), processStartTime(self()), 1, "Game.exe");
        small.h->width = 1280;
        small.h->height = 720;
        int64_t t = kSecond;
        clients.scan(t);
        big.frames(t, 10, 20'000'000);
        small.frames(t, 10, 20'000'000);
        t += kSecond / 4;
        clients.sample(t, kSecond / 4);
        QCOMPARE(clients.clients().front()->width, 2560u);
    }

    void namesSwapchainValues()
    {
        QCOMPARE(FrameClient::presentModeName(1), "Mailbox");
        QVERIFY(!FrameClient::presentModeName(7));
        QVERIFY(FrameClient::vsyncMode(3));
        QVERIFY(!FrameClient::vsyncMode(1));
        QVERIFY(!FrameClient::colorSpaceName(0));
        QCOMPARE(FrameClient::colorSpaceName(1000104002), "scRGB");
        QVERIFY(FrameClient::hdrColorSpace(1000104002));
        QVERIFY(FrameClient::hdrColorSpace(1000104010));
        QVERIFY(!FrameClient::hdrColorSpace(1000104001));   // Display P3: wide gamut, SDR
        QCOMPARE(FrameClient::formatName(97), std::string("RGBA16F"));
        QCOMPARE(FrameClient::formatName(5), std::string("VkFormat 5"));
    }

    void removesTheFilesOfDeadProcesses()
    {
        QTemporaryDir dir;
        // A pid that cannot exist (above pid_max).
        Writer dead(dir.path(), 0x7ffffff0, 1234, 0, "Dead.exe");
        // A live pid, but another process than the writer's.
        Writer reused(dir.path(), self(), processStartTime(self()) + 1, 1, "Reused.exe");
        Writer live(dir.path(), self(), processStartTime(self()), 2, "Live.exe");
        FrameClients clients(dir.path().toStdString());
        clients.scan(kSecond);
        QCOMPARE(clients.activeCount(), 3);
        clients.scan(5 * kSecond);
        QVERIFY(dead.exists());
        clients.scan(12 * kSecond);
        QVERIFY(!dead.exists());
        QVERIFY(!reused.exists());
        QVERIFY(live.exists());
        QCOMPARE(clients.activeCount(), 1);
    }

    void aWriterThatKeepsWritingStays()
    {
        // A pid from another pid namespace: the records prove it lives.
        QTemporaryDir dir;
        Writer w(dir.path(), 0x7ffffff0, 1234, 0, "Contained.exe");
        FrameClients clients(dir.path().toStdString());
        clients.scan(kSecond);
        int64_t t = kSecond;
        for (int i = 0; i < 60; ++i) {
            t += kStep;
            w.frames(t - kStep, 2, kStep / 2);
            clients.sample(t, kStep);
            clients.scan(t);
        }
        QVERIFY(w.exists());
        QCOMPARE(clients.activeCount(), 1);
    }

    void keepsALimitedNumberOfEndedClients()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        for (int i = 0; i < FrameClients::kKeepEnded + 3; ++i) {
            Writer w(dir.path(), self(), processStartTime(self()) + 1 + uint64_t(i), i, "Old.exe");
            clients.scan(kSecond * (i + 1));
            unlink(w.path.c_str());
            clients.scan(kSecond * (i + 1));
        }
        QCOMPARE(int(clients.clients().size()), FrameClients::kKeepEnded);
    }

    // The GPU the layer reports, by IDs and, with VK_EXT_pci_bus_info, by
    // PCI address as sysfs writes it.
    void takesTheDeviceOfTheLayer()
    {
        gpuwatch_shm_header h = {};
        QCOMPARE(FrameClient::deviceOf(h).vendor, 0u);
        h.vendor_id = 0x10de;
        h.device_id = 0x2208;
        h.pci_bus = 1;
        QCOMPARE(FrameClient::deviceOf(h).vendor, 0u);      // flags clear: not written
        h.flags = GPUWATCH_SHM_FLAG_DEVICE;
        FrameClient::Device d = FrameClient::deviceOf(h);
        QCOMPARE(d.vendor, 0x10deu);
        QCOMPARE(d.device, 0x2208u);
        QVERIFY(d.pci.empty());
        h.flags |= GPUWATCH_SHM_FLAG_PCI;
        h.pci_domain = 0;
        h.pci_bus = 0x2b;
        h.pci_device = 0;
        h.pci_function = 0;
        QCOMPARE(FrameClient::deviceOf(h).pci, std::string("0000:2b:00.0"));
    }

    // A layer that could not lock its memory says so in its flags; the
    // tooltip of the swapchain tells it.
    void tellsWhenTheLayerMemoryIsNotLocked()
    {
        QTemporaryDir dir;
        FrameClients clients(dir.path().toStdString());
        Writer w(dir.path(), self(), processStartTime(self()), 0, "Game.exe");
        int64_t t = w.frames(kSecond, 10, 10'000'000);
        clients.scan(t);
        t = w.frames(t, 25, 10'000'000);
        clients.sample(t, kSecond / 4);
        const FrameClient &c = *clients.clients().front();
        QVERIFY(!c.unlocked);
        QVERIFY(c.swapchainText().find("not locked") == std::string::npos);
        Writer again(dir.path(), self(), processStartTime(self()), 1, "Game.exe");
        again.h->flags |= GPUWATCH_SHM_FLAG_UNLOCKED;
        clients.scan(t);
        t = again.frames(t, 50, 10'000'000);
        clients.sample(t, kSecond / 4);
        QVERIFY(c.unlocked);
        QVERIFY(c.swapchainText().find("; the layer's memory is not locked in RAM (RLIMIT_MEMLOCK)")
                != std::string::npos);
    }
};

QTEST_GUILESS_MAIN(TestFrameClients)
#include "test_frameclients.moc"
