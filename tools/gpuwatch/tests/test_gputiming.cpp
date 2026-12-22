// SPDX-License-Identifier: MIT
//
// The layer's GPU timing against a fake driver: command buffers record
// their query commands, a submission runs them at once on a fake clock.
#include <QTest>

#include <map>
#include <memory>
#include <vector>

#include "gputiming.h"

#include <sys/resource.h>
#include <unistd.h>

namespace {

struct Command
{
    enum { Reset, Write } kind;
    uint32_t first, count;
};

// The fake driver's state; one per test.
struct Fake
{
    std::map<VkCommandBuffer, std::vector<Command>> recorded;
    VkCommandBuffer recording = VK_NULL_HANDLE;
    uint64_t values[4096] = {};
    bool available[4096] = {};
    uint64_t clock = 1000;
    bool runAtOnce = true;
    std::vector<VkCommandBuffer> queued;    // submitted, not run yet
    std::vector<std::unique_ptr<int>> handles;
    int submissions = 0;
    bool failQueryPool = false;
    int queryPoolsCreated = 0, commandPoolsCreated = 0, commandPoolsDestroyed = 0;

    void run(VkCommandBuffer b)
    {
        for (const Command &c : recorded[b]) {
            for (uint32_t q = c.first; q < c.first + c.count; ++q) {
                if (c.kind == Command::Reset) {
                    available[q] = false;
                } else {
                    values[q] = clock;
                    available[q] = true;
                }
            }
        }
        clock += 100;   // every command buffer takes 100 ticks
    }
    void runQueued()
    {
        for (VkCommandBuffer b : queued)
            run(b);
        queued.clear();
    }
};

Fake *g_fake = nullptr;

template<typename T>
T handle()
{
    g_fake->handles.push_back(std::make_unique<int>(0));
    return reinterpret_cast<T>(g_fake->handles.back().get());
}

VKAPI_ATTR VkResult VKAPI_CALL setLoaderData(VkDevice, void *) { return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL createCommandPool(VkDevice, const VkCommandPoolCreateInfo *,
                                                 const VkAllocationCallbacks *, VkCommandPool *p)
{
    ++g_fake->commandPoolsCreated;
    *p = reinterpret_cast<VkCommandPool>(uintptr_t(1));
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroyCommandPool(VkDevice, VkCommandPool, const VkAllocationCallbacks *)
{
    ++g_fake->commandPoolsDestroyed;
}
VKAPI_ATTR VkResult VKAPI_CALL allocateCommandBuffers(VkDevice, const VkCommandBufferAllocateInfo *info,
                                                      VkCommandBuffer *buffers)
{
    for (uint32_t i = 0; i < info->commandBufferCount; ++i)
        buffers[i] = handle<VkCommandBuffer>();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL beginCommandBuffer(VkCommandBuffer b, const VkCommandBufferBeginInfo *)
{
    g_fake->recording = b;
    g_fake->recorded[b].clear();
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL endCommandBuffer(VkCommandBuffer) { return VK_SUCCESS; }
VKAPI_ATTR void VKAPI_CALL cmdWriteTimestamp(VkCommandBuffer b, VkPipelineStageFlagBits, VkQueryPool, uint32_t q)
{
    g_fake->recorded[b].push_back({Command::Write, q, 1});
}
VKAPI_ATTR void VKAPI_CALL cmdResetQueryPool(VkCommandBuffer b, VkQueryPool, uint32_t first, uint32_t count)
{
    g_fake->recorded[b].push_back({Command::Reset, first, count});
}
VKAPI_ATTR VkResult VKAPI_CALL createQueryPool(VkDevice, const VkQueryPoolCreateInfo *,
                                               const VkAllocationCallbacks *, VkQueryPool *p)
{
    ++g_fake->queryPoolsCreated;
    if (g_fake->failQueryPool)
        return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *p = reinterpret_cast<VkQueryPool>(uintptr_t(1));
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL destroyQueryPool(VkDevice, VkQueryPool, const VkAllocationCallbacks *) {}
VKAPI_ATTR VkResult VKAPI_CALL getQueryPoolResults(VkDevice, VkQueryPool, uint32_t first, uint32_t count,
                                                   size_t, void *data, VkDeviceSize, VkQueryResultFlags)
{
    auto *out = static_cast<uint64_t *>(data);
    bool all = true;
    for (uint32_t i = 0; i < count; ++i) {
        out[2 * i] = g_fake->values[first + i];
        out[2 * i + 1] = g_fake->available[first + i];
        all = all && g_fake->available[first + i];
    }
    return all ? VK_SUCCESS : VK_NOT_READY;
}
VKAPI_ATTR VkResult VKAPI_CALL queueSubmit(VkQueue, uint32_t count, const VkSubmitInfo *submits, VkFence)
{
    ++g_fake->submissions;
    for (uint32_t i = 0; i < count; ++i) {
        for (uint32_t k = 0; k < submits[i].commandBufferCount; ++k) {
            VkCommandBuffer b = submits[i].pCommandBuffers[k];
            if (g_fake->runAtOnce)
                g_fake->run(b);
            else
                g_fake->queued.push_back(b);
        }
    }
    return VK_SUCCESS;
}

GpuTiming::Functions functions()
{
    GpuTiming::Functions f;
    f.setLoaderData = setLoaderData;
    f.createCommandPool = createCommandPool;
    f.destroyCommandPool = destroyCommandPool;
    f.allocateCommandBuffers = allocateCommandBuffers;
    f.beginCommandBuffer = beginCommandBuffer;
    f.endCommandBuffer = endCommandBuffer;
    f.cmdWriteTimestamp = cmdWriteTimestamp;
    f.cmdResetQueryPool = cmdResetQueryPool;
    f.createQueryPool = createQueryPool;
    f.destroyQueryPool = destroyQueryPool;
    f.getQueryPoolResults = getQueryPoolResults;
    f.queueSubmit = queueSubmit;
    return f;
}

// NVIDIA-like: a graphics family and a transfer-only one.
std::vector<GpuTiming::Family> families()
{
    return {{VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT, 64},
            {VK_QUEUE_TRANSFER_BIT | VK_QUEUE_SPARSE_BINDING_BIT, 64}};
}

struct Written
{
    uint64_t record;
    uint32_t busy, span, n;
};

} // namespace

class TestGpuTiming : public QObject
{
    Q_OBJECT

private:
    Fake fake;
    std::unique_ptr<GpuTiming> timing;
    VkQueue graphics = VK_NULL_HANDLE, copy = VK_NULL_HANDLE;
    std::vector<Written> written;
    uint64_t record = 0;
    int key = 0;

    void submit(VkQueue queue, int commandBuffers = 1)
    {
        std::vector<VkCommandBuffer> app;
        for (int i = 0; i < commandBuffers; ++i)
            app.push_back(handle<VkCommandBuffer>());
        VkSubmitInfo info{};
        info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        info.commandBufferCount = uint32_t(app.size());
        info.pCommandBuffers = app.data();
        QCOMPARE(timing->submit(queue, 1, &info, VK_NULL_HANDLE), VK_SUCCESS);
    }
    void present(bool reader = true)
    {
        GpuTiming::Target t{&key, record++, 0};
        timing->present(&t, 1, reader, [this](const GpuTiming::Target &target, uint32_t busy,
                                              uint32_t span, uint32_t n) {
            written.push_back({target.recordIndex, busy, span, n});
        });
    }

private slots:
    void init()
    {
        timing.reset();     // the previous test's, against its own fake
        fake = Fake();
        g_fake = &fake;
        timing = std::make_unique<GpuTiming>(handle<VkDevice>(), functions(), 1.0, families());
        graphics = handle<VkQueue>();
        copy = handle<VkQueue>();
        timing->addQueue(graphics, 0, false);
        timing->addQueue(copy, 1, false);
        written.clear();
        record = 0;
    }

    // In pages of its own, so locking it locks nothing else and freeing
    // it unlocks it; locked as far as RLIMIT_MEMLOCK allows.
    void livesInPagesOfItsOwnAndLocks()
    {
        const auto page = uintptr_t(sysconf(_SC_PAGESIZE));
        QCOMPARE(uintptr_t(timing.get()) % page, uintptr_t(0));
        rlimit limit{};
        QCOMPARE(getrlimit(RLIMIT_MEMLOCK, &limit), 0);
        if (limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < 4 * sizeof(GpuTiming))
            QSKIP("RLIMIT_MEMLOCK too low to lock");
        QVERIFY(timing->lockInMemory());
        submit(graphics);
        present();
    }

    void measuresOnlyWithAReader()
    {
        submit(graphics);
        present(false);     // the first present turns it on
        QCOMPARE(fake.submissions, 1);
        QVERIFY(!timing->active());
        present(true);
        QVERIFY(timing->active());
        submit(graphics);
        present();
        present();
        QCOMPARE(written.size(), size_t(1));
        // begin, the application's buffer, end: 100 ticks each; the
        // interval runs from the start of begin to the start of end.
        QCOMPARE(written[0].busy, 200u);
        QCOMPARE(written[0].n, 1u);
        QCOMPARE(written[0].record, uint64_t(2));
    }

    void failedResourcesAreNotTriedAgain()
    {
        // A query pool the driver refuses: the command pool made before
        // goes, the queue stays unmeasured, and no submission tries again.
        fake.failQueryPool = true;
        present();
        for (int f = 0; f < 5; ++f) {
            submit(graphics);
            present();
        }
        QCOMPARE(fake.queryPoolsCreated, 1);
        QCOMPARE(fake.commandPoolsCreated, 1);
        QCOMPARE(fake.commandPoolsDestroyed, 1);
        QCOMPARE(fake.submissions, 5);      // the application's only
        QVERIFY(written.empty());
        timing.reset();
        QCOMPARE(fake.commandPoolsDestroyed, 1);    // not twice
    }

    void copyQueueSubmissionsDontDropTheFrame()
    {
        // As vkd3d-proton streams through its copy queue: these used to
        // make every frame incomplete, so no GPU time came through.
        present();
        for (int f = 0; f < 10; ++f) {
            submit(graphics);
            submit(copy);
            submit(graphics);
            present();
        }
        present();
        QCOMPARE(written.size(), size_t(10));
        for (const Written &w : written)
            QCOMPARE(w.n, 2u);
        const auto s = timing->stats();
        QCOMPARE(s.copy, uint64_t(10));
        QCOMPARE(s.submissions, uint64_t(20));
        QCOMPARE(s.framesIncomplete, uint64_t(0));
    }

    void busyTimeCountsOverlapWithEarlierFramesOnce()
    {
        uint64_t covered = 0;
        // Frame 1: two submissions, overlapping on two queues.
        std::pair<uint64_t, uint64_t> a[] = {{100, 300}, {200, 400}};
        QCOMPARE(GpuTiming::busyTime(a, 2, covered), uint64_t(300));
        QCOMPARE(covered, uint64_t(400));
        // Frame 2 starts while frame 1's work still runs until 400: only
        // 400..600 is its own.
        std::pair<uint64_t, uint64_t> b[] = {{350, 600}};
        QCOMPARE(GpuTiming::busyTime(b, 1, covered), uint64_t(200));
        // Frame 3 entirely inside earlier work: nothing of its own.
        std::pair<uint64_t, uint64_t> c[] = {{450, 550}};
        QCOMPARE(GpuTiming::busyTime(c, 1, covered), uint64_t(0));
        // A gap: idle time is not busy time.
        std::pair<uint64_t, uint64_t> d[] = {{700, 800}, {900, 950}};
        QCOMPARE(GpuTiming::busyTime(d, 2, covered), uint64_t(150));
        QCOMPARE(covered, uint64_t(950));
    }

    void manySubmissionsPerFrameWithLateResults()
    {
        // 300 submissions a frame, more than a frame holds, results
        // three frames late, more than the ring holds: those
        // submissions are skipped, their frames left incomplete rather
        // than measured wrongly, and counted.
        fake.runAtOnce = false;
        std::vector<std::vector<VkCommandBuffer>> frames;
        present();
        for (int f = 0; f < 12; ++f) {
            for (int i = 0; i < (f % 2 ? 300 : 100); ++i)
                submit(graphics);
            frames.push_back(std::move(fake.queued));
            fake.queued.clear();
            if (frames.size() > 3) {
                for (VkCommandBuffer b : frames.front())
                    fake.run(b);
                frames.erase(frames.begin());
            }
            present();
        }
        const auto s = timing->stats();
        QVERIFY(s.frames > 0);
        QVERIFY(s.full > 0);
        QVERIFY(s.framesIncomplete > 0);
        QCOMPARE(uint64_t(written.size()), s.frames);
        for (const Written &w : written)
            QCOMPARE(w.n, 100u);

        // 100 a frame, two frames late: all measured.
        init();
        fake.runAtOnce = false;
        frames.clear();
        present();
        for (int f = 0; f < 12; ++f) {
            for (int i = 0; i < 100; ++i)
                submit(graphics);
            frames.push_back(std::move(fake.queued));
            fake.queued.clear();
            if (frames.size() > 2) {
                for (VkCommandBuffer b : frames.front())
                    fake.run(b);
                frames.erase(frames.begin());
            }
            present();
        }
        QCOMPARE(timing->stats().full, uint64_t(0));
        QCOMPARE(timing->stats().framesIncomplete, uint64_t(0));
        QVERIFY(written.size() >= 8);
    }
};

QTEST_GUILESS_MAIN(TestGpuTiming)
#include "test_gputiming.moc"
