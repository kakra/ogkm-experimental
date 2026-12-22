// SPDX-License-Identifier: MIT
#include "gputiming.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include <sys/mman.h>
#include <unistd.h>

namespace {

uint32_t clampNs(double ns)
{
    return ns <= 0 ? 0 : ns >= double(UINT32_MAX) ? UINT32_MAX : uint32_t(ns);
}

// Whether a submission's pNext chain rules out added command buffers:
// device group masks per command buffer, or protected submission.
bool chainAllowsTimestamps(const void *next)
{
    for (auto *s = static_cast<const VkBaseInStructure *>(next); s; s = s->pNext) {
        if (s->sType == VK_STRUCTURE_TYPE_DEVICE_GROUP_SUBMIT_INFO
            && reinterpret_cast<const VkDeviceGroupSubmitInfo *>(s)->commandBufferCount > 0)
            return false;
        if (s->sType == VK_STRUCTURE_TYPE_PROTECTED_SUBMIT_INFO
            && reinterpret_cast<const VkProtectedSubmitInfo *>(s)->protectedSubmit)
            return false;
    }
    return true;
}

} // namespace

bool GpuTiming::Functions::complete() const
{
    return setLoaderData && createCommandPool && destroyCommandPool && allocateCommandBuffers
           && beginCommandBuffer && endCommandBuffer && cmdWriteTimestamp && cmdResetQueryPool
           && createQueryPool && destroyQueryPool && getQueryPoolResults && queueSubmit;
}

GpuTiming::GpuTiming(VkDevice device, const Functions &functions, double timestampPeriod,
                     std::vector<Family> families)
    : m_device(device)
    , m_fn(functions)
    , m_period(timestampPeriod)
    , m_families(std::move(families))
{
    if (!m_fn.complete() || !(m_period > 0))
        m_off = true;
}

namespace {

std::size_t pageRounded(std::size_t size)
{
    const std::size_t page = std::size_t(sysconf(_SC_PAGESIZE));
    return (size + page - 1) / page * page;
}

} // namespace

void *GpuTiming::operator new(std::size_t size)
{
    void *p = mmap(nullptr, pageRounded(size), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
        throw std::bad_alloc();
    return p;
}

void GpuTiming::operator delete(void *p, std::size_t size) noexcept
{
    if (p)
        munmap(p, pageRounded(size));
}

bool GpuTiming::lockInMemory()
{
    return mlock(this, sizeof(*this)) == 0;
}

GpuTiming::~GpuTiming()
{
    for (int i = 0; i < m_queueCount; ++i) {
        Queue &q = m_queues[i];
        if (q.queries)
            m_fn.destroyQueryPool(m_device, q.queries, nullptr);
        if (q.pool)
            m_fn.destroyCommandPool(m_device, q.pool, nullptr);   // frees the buffers
    }
}

void GpuTiming::addQueue(VkQueue queue, uint32_t family, bool isProtected)
{
    std::lock_guard<std::mutex> guard(m_lock);
    if (findQueue(queue) || m_queueCount == kMaxQueues)
        return;
    Queue &q = m_queues[m_queueCount];
    q.queue = queue;
    q.family = family;
    const Family f = family < m_families.size() ? m_families[family] : Family();
    // vkCmdResetQueryPool needs a graphics or compute queue.
    q.usable = !isProtected && f.timestampValidBits > 0
               && (f.flags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT));
    ++m_queueCount;
}

GpuTiming::Queue *GpuTiming::findQueue(VkQueue queue)
{
    for (int i = 0; i < m_queueCount; ++i) {
        if (m_queues[i].queue == queue)
            return &m_queues[i];
    }
    return nullptr;
}

bool GpuTiming::prepare(Queue &q)
{
    if (q.ready)
        return true;
    if (q.failed)
        return false;
    // Once: what was made goes again, and the queue stays unmeasured
    // instead of trying (and leaking a pool) on every submission.
    auto fail = [&] {
        if (q.queries)
            m_fn.destroyQueryPool(m_device, q.queries, nullptr);
        if (q.pool)
            m_fn.destroyCommandPool(m_device, q.pool, nullptr);   // frees the buffers
        q.queries = VK_NULL_HANDLE;
        q.pool = VK_NULL_HANDLE;
        q.init = VK_NULL_HANDLE;
        q.begin.clear();
        q.end.clear();
        q.failed = true;
        return false;
    };
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = q.family;
    VkQueryPoolCreateInfo queryInfo{};
    queryInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    queryInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
    queryInfo.queryCount = 2 * kSlots;
    if (m_fn.createCommandPool(m_device, &poolInfo, nullptr, &q.pool) != VK_SUCCESS) {
        q.pool = VK_NULL_HANDLE;
        return fail();
    }
    if (m_fn.createQueryPool(m_device, &queryInfo, nullptr, &q.queries) != VK_SUCCESS) {
        q.queries = VK_NULL_HANDLE;
        return fail();
    }

    std::vector<VkCommandBuffer> buffers(2 * kSlots + 1);
    VkCommandBufferAllocateInfo alloc{};
    alloc.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    alloc.commandPool = q.pool;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    alloc.commandBufferCount = 2 * kSlots + 1;
    if (m_fn.allocateCommandBuffers(m_device, &alloc, buffers.data()) != VK_SUCCESS)
        return fail();
    // Command buffers the layer makes need the loader's dispatch table.
    for (VkCommandBuffer b : buffers) {
        if (m_fn.setLoaderData(m_device, b) != VK_SUCCESS)
            return fail();
    }

    VkCommandBufferBeginInfo begin{};
    begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    auto record = [&](VkCommandBuffer b, auto commands) {
        if (m_fn.beginCommandBuffer(b, &begin) != VK_SUCCESS)
            return false;
        commands(b);
        return m_fn.endCommandBuffer(b) == VK_SUCCESS;
    };
    q.init = buffers[2 * kSlots];
    q.begin.resize(kSlots);
    q.end.resize(kSlots);
    bool ok = record(q.init, [&](VkCommandBuffer b) { m_fn.cmdResetQueryPool(b, q.queries, 0, 2 * kSlots); });
    for (int k = 0; k < kSlots && ok; ++k) {
        q.begin[k] = buffers[2 * k];
        q.end[k] = buffers[2 * k + 1];
        ok = record(q.begin[k], [&](VkCommandBuffer b) {
                 m_fn.cmdResetQueryPool(b, q.queries, uint32_t(2 * ((k + 1) % kSlots)), 2);
                 // Bottom of pipe for the start too: once the queue's
                 // earlier work is done, not when this one is fetched while
                 // that still runs.
                 m_fn.cmdWriteTimestamp(b, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q.queries, uint32_t(2 * k));
             })
             && record(q.end[k], [&](VkCommandBuffer b) {
                    m_fn.cmdWriteTimestamp(b, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, q.queries,
                                           uint32_t(2 * k + 1));
                });
    }
    if (!ok)
        return fail();
    q.ready = true;
    return true;
}

int64_t GpuTiming::reserve(Queue &q, int n)
{
    // A pair is only written again once its previous result was read, and
    // the frame and the pending ring need room.
    if (!q.usable || q.next + uint64_t(n) - q.consumed > uint64_t(kSlots - 1)
        || m_current.slotCount + n > kFrameSlots || m_count == kPending || !prepare(q))
        return -1;
    const uint64_t first = q.next;
    for (int i = 0; i < n; ++i)
        m_current.submits[m_current.slotCount++] = {&q, q.next++, 0, 0, false};
    m_busy.store(true, std::memory_order_release);
    return int64_t(first);
}

int64_t GpuTiming::begin(VkQueue queue, int measured, int unmeasured, Queue *&q)
{
    std::lock_guard<std::mutex> guard(m_lock);
    q = findQueue(queue);
    if (q && !q->usable) {
        // Copy queues cannot reset queries; their work runs on the copy
        // engines beside the frame and is left out, not held against it.
        m_copy.fetch_add(uint64_t(measured + unmeasured), std::memory_order_relaxed);
        return -1;
    }
    if (!q || unmeasured) {
        m_other.fetch_add(uint64_t(q ? unmeasured : measured + unmeasured), std::memory_order_relaxed);
        m_current.incomplete = true;
        if (!q)
            return -1;
    }
    if (!measured)
        return -1;
    const int64_t first = reserve(*q, measured);
    if (first < 0) {
        m_full.fetch_add(uint64_t(measured), std::memory_order_relaxed);
        m_current.incomplete = true;
    } else {
        m_submissions.fetch_add(uint64_t(measured), std::memory_order_relaxed);
    }
    return first;
}

GpuTiming::Stats GpuTiming::stats() const
{
    auto get = [](const std::atomic<uint64_t> &v) { return v.load(std::memory_order_relaxed); };
    return {get(m_frames),   get(m_framesIncomplete), get(m_submissions), get(m_copy),
            get(m_full),     get(m_other),            get(m_busyNs),      get(m_overlapNs)};
}

VkResult GpuTiming::submit(VkQueue queue, uint32_t count, const VkSubmitInfo *submits, VkFence fence)
{
    if (!active())
        return m_fn.queueSubmit(queue, count, submits, fence);

    thread_local std::vector<VkSubmitInfo> infos;
    thread_local std::vector<VkCommandBuffer> buffers;
    int measured = 0, unmeasured = 0;
    size_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (submits[i].commandBufferCount == 0)
            continue;
        if (chainAllowsTimestamps(submits[i].pNext))
            ++measured;
        else
            ++unmeasured;
        total += submits[i].commandBufferCount + 3;
    }
    if (measured == 0 && unmeasured == 0)
        return m_fn.queueSubmit(queue, count, submits, fence);

    Queue *q = nullptr;
    const int64_t first = begin(queue, measured, unmeasured, q);
    if (first < 0)
        return m_fn.queueSubmit(queue, count, submits, fence);

    infos.assign(submits, submits + count);
    buffers.clear();
    buffers.reserve(total);     // no reallocation below: the infos point into it
    uint64_t use = uint64_t(first);
    for (VkSubmitInfo &info : infos) {
        if (info.commandBufferCount == 0 || !chainAllowsTimestamps(info.pNext))
            continue;
        const size_t start = buffers.size();
        if (use == 0)
            buffers.push_back(q->init);
        buffers.push_back(q->begin[use % kSlots]);
        buffers.insert(buffers.end(), info.pCommandBuffers, info.pCommandBuffers + info.commandBufferCount);
        buffers.push_back(q->end[use % kSlots]);
        info.pCommandBuffers = buffers.data() + start;
        info.commandBufferCount = uint32_t(buffers.size() - start);
        ++use;
    }
    const VkResult result = m_fn.queueSubmit(queue, count, infos.data(), fence);
    if (result != VK_SUCCESS) {
        // The added buffers never ran, so their pairs would never be
        // written; rather than untangle the frames, stop measuring.
        m_off = true;
        m_active = false;
    }
    return result;
}

VkResult GpuTiming::submit2(PFN_vkQueueSubmit2 next, VkQueue queue, uint32_t count,
                            const VkSubmitInfo2 *submits, VkFence fence)
{
    if (!active())
        return next(queue, count, submits, fence);

    thread_local std::vector<VkSubmitInfo2> infos;
    thread_local std::vector<VkCommandBufferSubmitInfo> buffers;
    int measured = 0, unmeasured = 0;
    size_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (submits[i].commandBufferInfoCount == 0)
            continue;
        if (!(submits[i].flags & VK_SUBMIT_PROTECTED_BIT))
            ++measured;
        else
            ++unmeasured;
        total += submits[i].commandBufferInfoCount + 3;
    }
    if (measured == 0 && unmeasured == 0)
        return next(queue, count, submits, fence);

    Queue *q = nullptr;
    const int64_t first = begin(queue, measured, unmeasured, q);
    if (first < 0)
        return next(queue, count, submits, fence);

    auto info = [](VkCommandBuffer b) {
        VkCommandBufferSubmitInfo i{};
        i.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        i.commandBuffer = b;
        return i;
    };
    infos.assign(submits, submits + count);
    buffers.clear();
    buffers.reserve(total);
    uint64_t use = uint64_t(first);
    for (VkSubmitInfo2 &s : infos) {
        if (s.commandBufferInfoCount == 0 || (s.flags & VK_SUBMIT_PROTECTED_BIT))
            continue;
        const size_t start = buffers.size();
        if (use == 0)
            buffers.push_back(info(q->init));
        buffers.push_back(info(q->begin[use % kSlots]));
        buffers.insert(buffers.end(), s.pCommandBufferInfos, s.pCommandBufferInfos + s.commandBufferInfoCount);
        buffers.push_back(info(q->end[use % kSlots]));
        s.pCommandBufferInfos = buffers.data() + start;
        s.commandBufferInfoCount = uint32_t(buffers.size() - start);
        ++use;
    }
    const VkResult result = next(queue, count, infos.data(), fence);
    if (result != VK_SUCCESS) {
        m_off = true;
        m_active = false;
    }
    return result;
}

bool GpuTiming::read(Slot &slot)
{
    if (slot.done)
        return true;
    Queue &q = *slot.queue;
    // Per queue in order: an earlier use's command buffer reset this pair.
    if (slot.use != q.consumed)
        return false;
    uint64_t data[4];
    const VkResult r = m_fn.getQueryPoolResults(m_device, q.queries, uint32_t(2 * (slot.use % kSlots)), 2,
                                                sizeof(data), data, 2 * sizeof(uint64_t),
                                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    if (r != VK_SUCCESS && r != VK_NOT_READY) {
        m_off = true;
        return false;
    }
    if (!data[1] || !data[3])
        return false;
    slot.start = data[0];
    slot.end = data[2];
    slot.done = true;
    ++q.consumed;
    return true;
}

uint64_t GpuTiming::busyTime(std::pair<uint64_t, uint64_t> *iv, int n, uint64_t &coveredUntil)
{
    // Work of the previous frame can still run when this frame's starts,
    // on another queue or deeper in the pipeline: such time counts once,
    // for the earlier frame, so busy time never adds up to more than the
    // time that passed.
    for (int i = 0; i < n; ++i) {
        iv[i].first = std::max(iv[i].first, coveredUntil);
        iv[i].second = std::max(iv[i].second, iv[i].first);
    }
    std::sort(iv, iv + n);
    uint64_t busy = 0, curStart = 0, curEnd = 0;
    for (int i = 0; i < n; ++i) {
        if (i == 0 || iv[i].first > curEnd) {
            busy += curEnd - curStart;
            curStart = iv[i].first;
            curEnd = iv[i].second;
        } else {
            curEnd = std::max(curEnd, iv[i].second);
        }
        coveredUntil = std::max(coveredUntil, iv[i].second);
    }
    return busy + (curEnd - curStart);
}

void GpuTiming::collect(const Write &write)
{
    while (m_count > 0 && !m_off) {
        Frame &f = m_pending[m_head];
        bool done = true;
        for (int i = 0; i < f.slotCount && done; ++i)
            done = read(f.submits[i]);
        if (!done)
            return;
        if (f.targetCount > 0)
            (f.incomplete ? m_framesIncomplete : m_frames).fetch_add(1, std::memory_order_relaxed);
        if (!f.incomplete && f.targetCount > 0) {
            // The GPU busy time: the union of the intervals, without what
            // earlier frames already covered; and the span.
            std::pair<uint64_t, uint64_t> iv[kFrameSlots];
            int n = 0;
            for (int i = 0; i < f.slotCount; ++i) {
                if (f.submits[i].end >= f.submits[i].start)
                    iv[n++] = {f.submits[i].start, f.submits[i].end};
            }
            // The union without clipping, for the overlap count.
            uint64_t unclipped = 0;
            {
                uint64_t ignored = 0;
                std::pair<uint64_t, uint64_t> copy[kFrameSlots];
                std::copy(iv, iv + n, copy);
                unclipped = busyTime(copy, n, ignored);
            }
            const uint64_t busy = busyTime(iv, n, m_coveredUntil);
            m_busyNs.fetch_add(uint64_t(double(busy) * m_period), std::memory_order_relaxed);
            m_overlapNs.fetch_add(uint64_t(double(unclipped - std::min(unclipped, busy)) * m_period),
                                  std::memory_order_relaxed);
            if (n > 0) {
                uint64_t first = iv[0].first, last = 0;
                for (int i = 0; i < n; ++i) {
                    first = std::min(first, iv[i].first);
                    last = std::max(last, iv[i].second);
                }
                const uint32_t busyNs = clampNs(double(busy) * m_period);
                const uint32_t spanNs = clampNs(double(last - first) * m_period);
                for (int i = 0; i < f.targetCount; ++i) {
                    if (f.targets[i].key)
                        write(f.targets[i], busyNs, spanNs, uint32_t(n));
                }
            }
        }
        f.slotCount = 0;
        f.incomplete = false;
        f.targetCount = 0;
        m_head = (m_head + 1) % kPending;
        --m_count;
    }
}

void GpuTiming::present(const Target *targets, int count, bool readerActive, const Write &write)
{
    if (m_off)
        return;
    // Without a reader and nothing left to collect: no lock. Submissions
    // only add to the frame while measuring is on.
    if (!readerActive && !m_active.load(std::memory_order_relaxed) && !m_busy.load(std::memory_order_acquire))
        return;
    std::lock_guard<std::mutex> guard(m_lock);
    if (m_current.slotCount > 0) {
        // reserve() kept a place in the pending ring for this frame.
        Frame &f = m_pending[(m_head + m_count) % kPending];
        f = m_current;
        f.targetCount = std::min(count, kTargets);
        std::copy(targets, targets + f.targetCount, f.targets);
        ++m_count;
    }
    m_current.slotCount = 0;
    m_current.incomplete = false;
    collect(write);
    m_active.store(readerActive && !m_off, std::memory_order_relaxed);
    m_busy.store(m_count > 0, std::memory_order_release);
}

void GpuTiming::forget(const void *key)
{
    std::lock_guard<std::mutex> guard(m_lock);
    for (Frame &f : m_pending) {
        for (int i = 0; i < f.targetCount; ++i) {
            if (f.targets[i].key == key)
                f.targets[i].key = nullptr;
        }
    }
}
