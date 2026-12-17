// SPDX-License-Identifier: MIT
#include <QTemporaryDir>
#include <QTest>

#include <cmath>
#include <cstring>
#include <string>

#include <csignal>
#include <ctime>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "framerecorder.h"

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
    // The layer removes the file with its swapchain.
    void remove()
    {
        munmap(h, GPUWATCH_SHM_FILE_SIZE);
        h = nullptr;
        unlink(path.c_str());
    }
};

int64_t clockNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * kSecond + ts.tv_nsec;
}

// A process with one busy thread named name, for the thread ranking;
// killed at the latest when the test leaves, also on a failed check.
struct Spinner
{
    int pid = 0;

    explicit Spinner(const char *name)
    {
        pid = fork();
        if (pid == 0) {
            if (FILE *f = fopen("/proc/self/comm", "w")) {
                fputs(name, f);
                fclose(f);
            }
            for (;;) {
            }
        }
        usleep(50'000);
    }
    ~Spinner() { stop(); }
    void stop()
    {
        if (pid > 0) {
            kill(pid, SIGKILL);
            waitpid(pid, nullptr, 0);
        }
        pid = 0;
    }
};

// Samples as gpuwatch does, on the real clock: the thread ranking needs
// time between two reads of a thread.
int64_t present(FrameRecorder &frames, Writer &w, int samples)
{
    int64_t now = 0;
    for (int i = 0; i < samples; ++i) {
        usleep(200'000);
        now = clockNs();
        w.frames(now - kStep, 25, 10'000'000);
        frames.scan(now);
        frames.sample(now, kStep, CpuSensors::Sample());
    }
    return now;
}

bool ranks(const FrameRecorder &frames, int tid)
{
    for (const auto &row : frames.ranking().rows()) {
        if (row.tid == tid)
            return true;
    }
    return false;
}

} // namespace

class TestFrameRecorder : public QObject
{
    Q_OBJECT

private slots:
    // The newest application is chosen unless the user chose another; its
    // series are copied for the views, and a change of the choice counts.
    void choosesAndRecords()
    {
        QTemporaryDir dir;
        const int self = int(getpid()), parent = int(getppid());
        Writer game(dir.path(), self, processStartTime(self), 0, "Game.exe");
        Writer other(dir.path(), parent, processStartTime(parent), 0, "Other.exe");
        QVERIFY(game.h && other.h);
        FrameRecorder frames(dir.path().toStdString());
        const uint64_t before = frames.selection();
        QVERIFY(!frames.selected());

        frames.scan(kSecond);
        QCOMPARE(frames.clients().clients().size(), size_t(2));
        // gpuwatch's own test process started after its parent: the newest.
        QVERIFY(frames.selected());
        QCOMPARE(frames.selected()->pid, self);
        QVERIFY(frames.selection() != before);

        int64_t t = game.frames(kSecond, 25, 10'000'000);
        other.frames(kSecond, 25, 10'000'000);
        frames.sample(t, kStep, CpuSensors::Sample());
        QVERIFY(!frames.fps().tier(0).empty());
        QVERIFY(std::abs(frames.fps().tier(0).back().last - frames.selected()->fps.tier(0).back().last) < 1e-9);
        QCOMPARE(frames.endedAt(), int64_t(0));
        QVERIFY(frames.inputs().presenting);
        QCOMPARE(frames.gpuShare().tier(0).size(), size_t(1));
        // The GPU's utilisation by its driver reaches the verdict's inputs.
        QVERIFY(std::isnan(frames.inputs().gpuUtilization));
        FrameRecorder::GpuClock gpu;
        gpu.utilization = 0.98;
        frames.sample(t + kStep, kStep, CpuSensors::Sample(), gpu);
        QCOMPARE(frames.inputs().gpuUtilization, 0.98);
        // The driver's refused VRAM allocations count for 2 s; without its
        // counter there are none to count.
        QCOMPARE(frames.inputs().vramRefused, -1);
        gpu.vramShare = 0.99;
        gpu.vramRefused = 3;
        frames.sample(t + 2 * kStep, kStep, CpuSensors::Sample(), gpu);
        QCOMPARE(frames.inputs().vramShare, 0.99);
        QCOMPARE(frames.inputs().vramRefused, 3);
        gpu.vramRefused = 0;
        frames.sample(t + 3 * kStep, kStep, CpuSensors::Sample(), gpu);
        QCOMPARE(frames.inputs().vramRefused, 3);
        frames.sample(t + 2 * kStep + 3 * kSecond, kStep, CpuSensors::Sample(), gpu);
        QCOMPARE(frames.inputs().vramRefused, 0);
        gpu.vramRefused = NAN;
        frames.sample(t + 3 * kStep + 3 * kSecond, kStep, CpuSensors::Sample(), gpu);
        QCOMPARE(frames.inputs().vramRefused, -1);

        // Chosen by the user: it stays at the next scan.
        const uint64_t chosen = frames.selection();
        for (const auto &c : frames.clients().clients()) {
            if (c->pid == parent)
                frames.select(c.get());
        }
        QCOMPARE(frames.selected()->pid, parent);
        QVERIFY(frames.selection() != chosen);
        QVERIFY(frames.gpuShare().tier(0).empty());     // the bottleneck starts over
        frames.scan(t);
        QCOMPARE(frames.selected()->pid, parent);

        // Back to the newest.
        frames.select(nullptr);
        QCOMPARE(frames.selected()->pid, self);
    }

    // One application ended, a second ran and ended: the threads shown
    // are the second's, its last picture, never the first's.
    void theThreadsFollowTheChoiceThroughAnEnd()
    {
        QTemporaryDir dir;
        FrameRecorder frames(dir.path().toStdString());
        Spinner firstProcess("first-main");
        const int first = firstProcess.pid;
        Writer a(dir.path(), first, processStartTime(first), 0, "eurotrucks2.exe");
        QVERIFY(a.h);
        int64_t now = present(frames, a, 3);
        QCOMPARE(frames.selected()->pid, first);
        QVERIFY(ranks(frames, first));
        a.remove();
        firstProcess.stop();
        frames.scan(now);
        frames.sample(now, kStep, CpuSensors::Sample());
        QVERIFY(frames.selected()->ended);

        Spinner secondProcess("second-main");
        const int second = secondProcess.pid;
        Writer b(dir.path(), second, processStartTime(second), 0, "EliteDangerous64.exe");
        QVERIFY(b.h);
        now = present(frames, b, 3);
        QCOMPARE(frames.selected()->pid, second);
        QVERIFY(ranks(frames, second));
        QVERIFY(!ranks(frames, first));
        b.remove();
        secondProcess.stop();
        for (int i = 0; i < 8; ++i) {
            now += kStep;
            frames.scan(now);
            frames.sample(now, kStep, CpuSensors::Sample());
        }
        QCOMPARE(frames.selected()->pid, second);
        QVERIFY(frames.selected()->ended);
        QVERIFY(ranks(frames, second));
        QVERIFY(!ranks(frames, first));
    }

    // A run chosen by hand holds while it runs. An ended run chosen by
    // hand is a look back, also while another application runs; the next
    // application that starts is followed again.
    void anEndedChoiceLetsTheNextApplicationIn()
    {
        QTemporaryDir dir;
        FrameRecorder frames(dir.path().toStdString());
        Spinner oldProcess("old-main");
        Writer old(dir.path(), oldProcess.pid, processStartTime(oldProcess.pid), 0, "eurotrucks2.exe");
        QVERIFY(old.h);
        int64_t now = present(frames, old, 1);
        old.remove();
        oldProcess.stop();
        frames.scan(now);
        const FrameClient *ended = frames.selected();
        QVERIFY(ended && ended->ended);

        Spinner runningProcess("running-main");
        Writer running(dir.path(), runningProcess.pid, processStartTime(runningProcess.pid), 0,
                       "EliteDangerous64.exe");
        QVERIFY(running.h);
        now = present(frames, running, 1);
        QCOMPARE(frames.selected()->pid, runningProcess.pid);

        // The look back holds while the other application presents.
        frames.select(ended);
        now = present(frames, running, 2);
        QCOMPARE(frames.selected()->pid, ended->pid);

        // A run chosen by hand holds while it runs, against a newer one.
        for (const auto &c : frames.clients().clients()) {
            if (c->pid == runningProcess.pid)
                frames.select(c.get());
        }
        Spinner newerProcess("newer-main");
        Writer newer(dir.path(), newerProcess.pid, processStartTime(newerProcess.pid), 0, "Newer.exe");
        QVERIFY(newer.h);
        newer.frames(now, 25, 10'000'000);
        now = present(frames, running, 1);
        QCOMPARE(frames.selected()->pid, runningProcess.pid);

        // It ended: the newer application is followed.
        running.remove();
        runningProcess.stop();
        now = present(frames, newer, 1);
        QCOMPARE(frames.selected()->pid, newerProcess.pid);

        // Back to an ended run, then a new application starts: followed.
        frames.select(ended);
        now = present(frames, newer, 1);
        QCOMPARE(frames.selected()->pid, ended->pid);
        Spinner nextProcess("next-main");
        Writer next(dir.path(), nextProcess.pid, processStartTime(nextProcess.pid), 0, "Next.exe");
        QVERIFY(next.h);
        now = present(frames, next, 1);
        QCOMPARE(frames.selected()->pid, nextProcess.pid);
    }

    // A run keeps its Bottleneck series while it is in the list: chosen
    // away and back, they hold what came before, with a gap between.
    void aRunKeepsItsBottleneckSeries()
    {
        QTemporaryDir dir;
        FrameRecorder frames(dir.path().toStdString());
        Spinner firstProcess("first-main");
        Writer a(dir.path(), firstProcess.pid, processStartTime(firstProcess.pid), 0, "eurotrucks2.exe");
        QVERIFY(a.h);
        int64_t now = present(frames, a, 2);
        const FrameClient *first = frames.selected();
        Spinner secondProcess("second-main");
        Writer b(dir.path(), secondProcess.pid, processStartTime(secondProcess.pid), 0, "EliteDangerous64.exe");
        QVERIFY(b.h);
        now = present(frames, b, 3);
        QCOMPARE(frames.selected()->pid, secondProcess.pid);
        const FrameClient *second = frames.selected();
        const size_t gpuShare = frames.gpuShare().tier(0).size(), verdicts = frames.verdict(0).tier(0).size();
        const size_t busiest = frames.busiest().tier(0).size();
        QVERIFY(gpuShare >= 3 && busiest >= 3);

        frames.select(first);
        QVERIFY(frames.gpuShare().tier(0).size() >= 1);    // the first's own
        QVERIFY(frames.gpuShare().tier(0).size() < gpuShare);
        a.frames(now, 25, 10'000'000);
        now = present(frames, b, 1);

        frames.select(second);
        QCOMPARE(frames.gpuShare().tier(0).size(), gpuShare);
        QCOMPARE(frames.verdict(0).tier(0).size(), verdicts);
        QCOMPARE(frames.busiest().tier(0).size(), busiest);
        now = present(frames, b, 1);
        QCOMPARE(frames.gpuShare().tier(0).size(), gpuShare + 1);
    }

    // An ended run keeps the threads it had at its end: chosen again, also
    // while another application runs, it shows them; the running one
    // shows its own, live.
    void anEndedRunKeepsItsLastThreads()
    {
        QTemporaryDir dir;
        FrameRecorder frames(dir.path().toStdString());
        Spinner firstProcess("first-main");
        const int first = firstProcess.pid;
        Writer a(dir.path(), first, processStartTime(first), 0, "eurotrucks2.exe");
        QVERIFY(a.h);
        int64_t now = present(frames, a, 3);
        QVERIFY(ranks(frames, first));
        a.remove();
        firstProcess.stop();
        frames.scan(now);
        frames.sample(now, kStep, CpuSensors::Sample());
        const FrameClient *ended = frames.selected();
        QVERIFY(ended && ended->ended);

        Spinner secondProcess("second-main");
        const int second = secondProcess.pid;
        Writer b(dir.path(), second, processStartTime(second), 0, "EliteDangerous64.exe");
        QVERIFY(b.h);
        now = present(frames, b, 3);
        QCOMPARE(frames.selected()->pid, second);
        QVERIFY(!ranks(frames, first));

        // Back to the ended run while the other runs: its last threads.
        frames.select(ended);
        QCOMPARE(frames.selected()->pid, first);
        QVERIFY(ranks(frames, first));
        QVERIFY(!ranks(frames, second));
        now = present(frames, b, 1);
        QCOMPARE(frames.selected()->pid, first);
        QVERIFY(ranks(frames, first));

        // And to the running one: its own threads again.
        for (const auto &c : frames.clients().clients()) {
            if (c->pid == second)
                frames.select(c.get());
        }
        now = present(frames, b, 2);
        QVERIFY(ranks(frames, second));
        QVERIFY(!ranks(frames, first));
    }

    // While the chosen application loads without frames: the gap is in
    // the inputs and the views, and there is no verdict.
    void aGapHasNoVerdict()
    {
        QTemporaryDir dir;
        const int self = int(getpid());
        Writer game(dir.path(), self, processStartTime(self), 0, "Game.exe");
        QVERIFY(game.h);
        FrameRecorder frames(dir.path().toStdString());
        frames.scan(kSecond);
        int64_t t = game.frames(kSecond, 100, 10'000'000);
        frames.sample(t, kStep, CpuSensors::Sample());
        QCOMPARE(frames.inputs().gapNs, int64_t(0));
        QCOMPARE(frames.gaps().tier(0).back().last, 0.0);

        // 1.5 s without a frame: still presenting (2 s), but in a gap.
        const int64_t last = t - 10'000'000;
        int64_t now = t;
        while (now + kStep <= last + 3 * kSecond / 2) {
            now += kStep;
            frames.sample(now, kStep, CpuSensors::Sample());
        }
        QVERIFY(frames.inputs().presenting);
        QCOMPARE(frames.inputs().gapNs, now - last);
        QCOMPARE(frames.shownVerdict().verdict, bottleneck::Verdict::None);
        QCOMPARE(frames.gaps().tier(0).back().last, 1.0);
        QVERIFY(frames.frameTime().tier(0).back().empty());
        QVERIFY(frames.verdict(0).tier(0).back().empty());
    }
};

QTEST_GUILESS_MAIN(TestFrameRecorder)
#include "test_framerecorder.moc"
