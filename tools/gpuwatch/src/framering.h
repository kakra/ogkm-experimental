// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "gpuwatch_shm.h"

// One present of a Vulkan client, as the gpuwatch layer recorded it.
struct FrameRecord
{
    int64_t present_ns = 0;     // entry into vkQueuePresentKHR
    uint32_t app_ns = 0;        // since the previous present returned
    uint32_t present_spent_ns = 0;
    uint32_t acquire_ns = 0;    // part of app_ns: blocked in acquire
    uint32_t wait_ns = 0;       // part of app_ns: blocked in waits
    uint32_t tid = 0;           // the presenting thread
};

// The GPU time of one frame, delivered a few frames after its present.
struct GpuRecord
{
    int64_t present_ns = 0;     // of the frame
    uint64_t record_index = 0;  // the frame's present record
    uint32_t busy_ns = 0;       // union of the submissions' intervals
    uint32_t span_ns = 0;       // first start to last end
    uint32_t submissions = 0;
};

// Whether a mapped file of size bytes holds a header this gpuwatch reads.
bool frameHeaderValid(const gpuwatch_shm_header *header, size_t size);

// Reads one ring of the layer as it appends to it: the presents (Record =
// FrameRecord) or the GPU times (Record = GpuRecord). Records the layer
// overwrote before they were read, or while they were copied, are counted
// as lost.
template<typename Record>
class RingReader
{
public:
    // Starts at the oldest record still in the ring that the writer cannot
    // be overwriting.
    explicit RingReader(const gpuwatch_shm_header *header);

    // Appends the records written since the last call to out and returns
    // how many were lost. afterCopy runs between copying and checking the
    // records, for tests.
    uint64_t read(std::vector<Record> &out, const std::function<void()> &afterCopy = {});

    // Index of the next record to read.
    uint64_t cursor() const { return m_cursor; }

private:
    const gpuwatch_shm_header *m_header;
    uint64_t m_cursor = 0;
};

using FrameReader = RingReader<FrameRecord>;
using GpuReader = RingReader<GpuRecord>;

extern template class RingReader<FrameRecord>;
extern template class RingReader<GpuRecord>;
