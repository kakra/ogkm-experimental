// SPDX-License-Identifier: MIT
#include "framering.h"

namespace {

// What differs between the two rings.
template<typename Record>
struct Ring;

template<>
struct Ring<FrameRecord>
{
    using Raw = gpuwatch_shm_record;
    static uint64_t count(const gpuwatch_shm_header *h) { return h->record_count; }
    static uint64_t written(const gpuwatch_shm_header *h) { return gpuwatch_shm_written(h); }
    static void copy(const gpuwatch_shm_header *h, uint64_t i, Raw *r) { gpuwatch_shm_read(h, i, r); }
    static bool valid(const gpuwatch_shm_header *h, uint64_t i, const Raw *r)
    {
        return gpuwatch_shm_record_valid(h, i, r);
    }
    static FrameRecord convert(const Raw &r)
    {
        return {int64_t(r.present_ns), r.app_ns, r.present_spent_ns, r.acquire_ns, r.wait_ns, r.tid};
    }
};

template<>
struct Ring<GpuRecord>
{
    using Raw = gpuwatch_shm_gpu_record;
    static uint64_t count(const gpuwatch_shm_header *h) { return h->gpu_record_count; }
    static uint64_t written(const gpuwatch_shm_header *h) { return gpuwatch_shm_gpu_written(h); }
    static void copy(const gpuwatch_shm_header *h, uint64_t i, Raw *r) { gpuwatch_shm_gpu_read(h, i, r); }
    static bool valid(const gpuwatch_shm_header *h, uint64_t i, const Raw *r)
    {
        return gpuwatch_shm_gpu_record_valid(h, i, r);
    }
    static GpuRecord convert(const Raw &r)
    {
        return {int64_t(r.present_ns), r.record_index, r.busy_ns, r.span_ns, r.submissions};
    }
};

} // namespace

bool frameHeaderValid(const gpuwatch_shm_header *h, size_t size)
{
    if (size < GPUWATCH_SHM_HEADER_SIZE || h->magic != GPUWATCH_SHM_MAGIC
        || h->version != GPUWATCH_SHM_VERSION || h->header_size != GPUWATCH_SHM_HEADER_SIZE
        || h->record_size != sizeof(gpuwatch_shm_record) || h->record_count == 0
        || h->gpu_record_size != sizeof(gpuwatch_shm_gpu_record) || h->gpu_record_count == 0)
        return false;
    const size_t records = size_t(h->header_size) + size_t(h->record_count) * h->record_size;
    return h->gpu_offset >= records
           && size >= size_t(h->gpu_offset) + size_t(h->gpu_record_count) * h->gpu_record_size;
}

template<typename Record>
RingReader<Record>::RingReader(const gpuwatch_shm_header *header)
    : m_header(header)
{
    const uint64_t written = Ring<Record>::written(header);
    const uint64_t keep = Ring<Record>::count(header) - 1;
    m_cursor = written > keep ? written - keep : 0;
}

template<typename Record>
uint64_t RingReader<Record>::read(std::vector<Record> &out, const std::function<void()> &afterCopy)
{
    using R = Ring<Record>;
    const uint64_t written = R::written(m_header);
    // The slot after the newest record may be the one the writer is
    // filling next, so a full ring holds one record less.
    const uint64_t keep = R::count(m_header) - 1;
    uint64_t lost = 0;
    if (written < m_cursor) {
        // A writer that started over: not ours to make sense of.
        m_cursor = written;
        return 0;
    }
    if (written - m_cursor > keep) {
        lost += written - keep - m_cursor;
        m_cursor = written - keep;
    }

    // At most a ring's worth, so a thread-local buffer serves all files.
    thread_local std::vector<typename R::Raw> copies;
    copies.resize(size_t(written - m_cursor));
    for (uint64_t i = m_cursor; i < written; ++i)
        R::copy(m_header, i, &copies[size_t(i - m_cursor)]);
    if (afterCopy)
        afterCopy();
    for (uint64_t i = m_cursor; i < written; ++i) {
        const auto &r = copies[size_t(i - m_cursor)];
        if (!R::valid(m_header, i, &r)) {
            ++lost;
            continue;
        }
        out.push_back(R::convert(r));
    }
    m_cursor = written;
    return lost;
}

template class RingReader<FrameRecord>;
template class RingReader<GpuRecord>;
