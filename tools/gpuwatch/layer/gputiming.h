// SPDX-License-Identifier: MIT
//
// GPU time per frame for the gpuwatch layer, measured with timestamp
// queries around the application's submissions.
//
// While a reader is there, every submission (VkSubmitInfo or
// VkSubmitInfo2 with command buffers) on a queue that can write
// timestamps gets two prerecorded command buffers added: one that writes
// a timestamp at the top of the pipe first, one that writes one at the
// bottom last. A frame is the set of submissions on the device between
// two presents; its GPU time is the union of their [start, end]
// intervals, so overlapping work on several queues counts once. Results
// are fetched without waiting, at later presents, and handed to the
// layer, which writes them to the frame's file.
//
// Each queue has a ring of query pairs. The command buffer of use j
// writes pair j and resets pair j + 1, so a pair is always reset on the
// GPU before it is written again and before gpuwatch could read it; uses
// are read in order per queue, and a use is only submitted while its
// pair's previous result has been read. Without a reader nothing is
// added and nothing is locked.

#pragma once

#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

class GpuTiming
{
public:
    struct Functions
    {
        PFN_vkSetDeviceLoaderData setLoaderData = nullptr;
        PFN_vkCreateCommandPool createCommandPool = nullptr;
        PFN_vkDestroyCommandPool destroyCommandPool = nullptr;
        PFN_vkAllocateCommandBuffers allocateCommandBuffers = nullptr;
        PFN_vkBeginCommandBuffer beginCommandBuffer = nullptr;
        PFN_vkEndCommandBuffer endCommandBuffer = nullptr;
        PFN_vkCmdWriteTimestamp cmdWriteTimestamp = nullptr;
        PFN_vkCmdResetQueryPool cmdResetQueryPool = nullptr;
        PFN_vkCreateQueryPool createQueryPool = nullptr;
        PFN_vkDestroyQueryPool destroyQueryPool = nullptr;
        PFN_vkGetQueryPoolResults getQueryPoolResults = nullptr;
        PFN_vkQueueSubmit queueSubmit = nullptr;

        bool complete() const;
    };
    struct Family
    {
        VkQueueFlags flags = 0;
        uint32_t timestampValidBits = 0;
    };

    GpuTiming(VkDevice device, const Functions &functions, double timestampPeriod,
              std::vector<Family> families);
    ~GpuTiming();
    GpuTiming(const GpuTiming &) = delete;
    GpuTiming &operator=(const GpuTiming &) = delete;
    // In pages of its own, so that it can be locked in RAM alone and
    // unmapping it unlocks it again.
    static void *operator new(std::size_t size);
    static void operator delete(void *p, std::size_t size) noexcept;
    // Locks it in RAM (mlock): every submit and present writes its frames,
    // some 180 KiB, and a page swapped out would fault back in on the
    // application's thread. Fails beyond RLIMIT_MEMLOCK; it then works on
    // unlocked.
    bool lockInMemory();

    // A queue the application got; protected queues are left alone.
    void addQueue(VkQueue queue, uint32_t family, bool isProtected);

    // Submits, with timestamps added while a reader is there.
    VkResult submit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence);
    VkResult submit2(PFN_vkQueueSubmit2 next, VkQueue queue, uint32_t count,
                     const VkSubmitInfo2 *submits, VkFence fence);

    // Where a frame's GPU time goes: the layer's swapchain and the index of
    // the frame's present record.
    struct Target
    {
        const void *key = nullptr;
        uint64_t recordIndex = 0;
        uint64_t presentNs = 0;
    };
    using Write = std::function<void(const Target &, uint32_t busyNs, uint32_t spanNs,
                                     uint32_t submissions)>;
    // At a present: the submissions since the previous one form a frame
    // for these targets. Finished frames are handed to write, under the
    // lock. readerActive switches the measuring on or off.
    void present(const Target *targets, int count, bool readerActive, const Write &write);
    // A target that went away (its swapchain was destroyed).
    void forget(const void *key);

    // What happened to submissions and frames, since the device was made.
    struct Stats
    {
        uint64_t frames, framesIncomplete, submissions, copy, full, other, busyNs, overlapNs;
    };
    Stats stats() const;

    // Whether measuring is on, cheap for the submit path.
    bool active() const { return m_active.load(std::memory_order_relaxed) && !m_off; }

private:
    // Query pairs per queue: DX12 games submit a hundred times a frame
    // or more, and results come a few frames late.
    static constexpr int kSlots = 1024;
    static constexpr int kMaxQueues = 16;
    static constexpr int kFrameSlots = 256;     // measured submissions per frame
    static constexpr int kPending = 16;         // frames waiting for results
    static constexpr int kTargets = 4;

    struct Queue
    {
        VkQueue queue = VK_NULL_HANDLE;
        uint32_t family = 0;
        bool usable = false;        // can write timestamps, not protected
        bool ready = false;         // resources created
        bool failed = false;        // creating them failed: not tried again
        VkCommandPool pool = VK_NULL_HANDLE;
        VkQueryPool queries = VK_NULL_HANDLE;
        VkCommandBuffer init = VK_NULL_HANDLE;  // resets all pairs, before use 0
        std::vector<VkCommandBuffer> begin, end;    // kSlots each, once prepared
        uint64_t next = 0;          // uses submitted
        uint64_t consumed = 0;      // uses read
    };
    struct Slot
    {
        Queue *queue;
        uint64_t use;
        uint64_t start, end;        // timestamps, once read
        bool done;
    };
    struct Frame
    {
        Slot submits[kFrameSlots];
        int slotCount = 0;
        bool incomplete = false;    // a submission went unmeasured
        Target targets[kTargets];
        int targetCount = 0;
    };

    Queue *findQueue(VkQueue queue);
    bool prepare(Queue &q);
    // Reserves uses for n submissions of q in the current frame, all or
    // none; returns the first use or -1.
    int64_t reserve(Queue &q, int n);
    // Under the lock: reserves uses for a submission call with measured
    // and unmeasured parts on queue, counting what is skipped and why.
    // The first use or -1; q is the queue's entry if known.
    int64_t begin(VkQueue queue, int measured, int unmeasured, Queue *&q);
    // The busy time of a frame's intervals (timestamp ticks), less what
    // earlier frames covered; moves coveredUntil on. Changes iv.
public:
    static uint64_t busyTime(std::pair<uint64_t, uint64_t> *iv, int n, uint64_t &coveredUntil);

private:
    // Reads the results of finished frames, oldest first.
    void collect(const Write &write);
    bool read(Slot &slot);

    VkDevice m_device;
    Functions m_fn;
    double m_period;
    std::vector<Family> m_families;

    std::mutex m_lock;
    Queue m_queues[kMaxQueues];
    int m_queueCount = 0;
    Frame m_current;
    Frame m_pending[kPending];
    int m_head = 0, m_count = 0;
    std::atomic<bool> m_active{false};
    uint64_t m_coveredUntil = 0;    // the latest end of a frame's work, ticks
    std::atomic<uint64_t> m_frames{0}, m_framesIncomplete{0}, m_submissions{0}, m_copy{0},
        m_full{0}, m_other{0}, m_busyNs{0}, m_overlapNs{0};
    // Frames in the current one or pending: present() then has to lock.
    std::atomic<bool> m_busy{false};
    std::atomic<bool> m_off{false};  // an error: measuring stays off for this device
};
