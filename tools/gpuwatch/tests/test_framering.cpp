// SPDX-License-Identifier: MIT
#include <QTest>

#include <cstring>
#include <memory>
#include <vector>

#include "framering.h"

namespace {

// A ring in ordinary memory, laid out like the shared file.
struct Ring
{
    std::unique_ptr<uint64_t[]> storage;
    gpuwatch_shm_header *h;

    explicit Ring(uint32_t records = 8)
    {
        const size_t gpuOffset = GPUWATCH_SHM_HEADER_SIZE + records * sizeof(gpuwatch_shm_record);
        const size_t size = gpuOffset + records * sizeof(gpuwatch_shm_gpu_record);
        storage.reset(new uint64_t[size / 8 + 1]());
        h = reinterpret_cast<gpuwatch_shm_header *>(storage.get());
        h->magic = GPUWATCH_SHM_MAGIC;
        h->version = GPUWATCH_SHM_VERSION;
        h->header_size = GPUWATCH_SHM_HEADER_SIZE;
        h->record_size = sizeof(gpuwatch_shm_record);
        h->record_count = records;
        h->gpu_offset = uint32_t(gpuOffset);
        h->gpu_record_size = sizeof(gpuwatch_shm_gpu_record);
        h->gpu_record_count = records;
    }
    size_t size() const { return h->gpu_offset + h->gpu_record_count * sizeof(gpuwatch_shm_gpu_record); }
    void write(int n, uint64_t from = 0)
    {
        for (int i = 0; i < n; ++i)
            gpuwatch_shm_write(h, from + uint64_t(i) * 1000, 10, 2, 4, 3, 77);
    }
};

} // namespace

class TestFrameRing : public QObject
{
    Q_OBJECT

private slots:
    void validatesTheHeader()
    {
        Ring r;
        QVERIFY(frameHeaderValid(r.h, r.size()));
        QVERIFY(!frameHeaderValid(r.h, r.size() - 1));
        r.h->version = GPUWATCH_SHM_VERSION + 1;
        QVERIFY(!frameHeaderValid(r.h, r.size()));
        r.h->version = GPUWATCH_SHM_VERSION;
        r.h->record_size = 16;
        QVERIFY(!frameHeaderValid(r.h, r.size()));
        r.h->record_size = sizeof(gpuwatch_shm_record);
        r.h->gpu_offset = GPUWATCH_SHM_HEADER_SIZE;    // overlaps the records
        QVERIFY(!frameHeaderValid(r.h, r.size()));
    }

    void readsNewRecordsInOrder()
    {
        Ring r;
        r.write(3);
        FrameReader reader(r.h);
        std::vector<FrameRecord> out;
        QCOMPARE(reader.read(out), uint64_t(0));
        QCOMPARE(out.size(), size_t(3));
        QCOMPARE(out[2].present_ns, int64_t(2000));
        QCOMPARE(out[0].app_ns, 10u);
        QCOMPARE(out[0].acquire_ns, 4u);
        QCOMPARE(out[0].wait_ns, 3u);
        QCOMPARE(out[0].tid, 77u);
        out.clear();
        QCOMPARE(reader.read(out), uint64_t(0));
        QVERIFY(out.empty());
        r.write(2, 5000);
        reader.read(out);
        QCOMPARE(out.size(), size_t(2));
        QCOMPARE(out[0].present_ns, int64_t(5000));
    }

    void startsAtTheOldestRecordLeft()
    {
        Ring r(8);
        r.write(20);
        FrameReader reader(r.h);
        // The slot of record 12 is the next one the writer fills.
        QCOMPARE(reader.cursor(), uint64_t(13));
        std::vector<FrameRecord> out;
        QCOMPARE(reader.read(out), uint64_t(0));
        QCOMPARE(out.size(), size_t(7));
        QCOMPARE(out.front().present_ns, int64_t(13000));
    }

    void countsOverwrittenRecordsAsLost()
    {
        Ring r(8);
        FrameReader reader(r.h);
        r.write(11);
        std::vector<FrameRecord> out;
        QCOMPARE(reader.read(out), uint64_t(4));
        QCOMPARE(out.size(), size_t(7));
        QCOMPARE(out.front().present_ns, int64_t(4000));
        QCOMPARE(out.back().present_ns, int64_t(10000));
    }

    void discardsRecordsOverwrittenWhileCopying()
    {
        Ring r(8);
        FrameReader reader(r.h);
        r.write(6);
        std::vector<FrameRecord> out;
        // The writer reaches slot 0 during the copy and may be on slot 1
        // next: both copies are discarded.
        const uint64_t lost = reader.read(out, [&] { r.write(3, 100000); });
        QCOMPARE(lost, uint64_t(2));
        QCOMPARE(out.size(), size_t(4));
        QCOMPARE(out.front().present_ns, int64_t(2000));
        // The records written meanwhile come with the next read.
        out.clear();
        QCOMPARE(reader.read(out), uint64_t(0));
        QCOMPARE(out.size(), size_t(3));
        QCOMPARE(out.front().present_ns, int64_t(100000));
    }

    void dropsARecordWhoseSequenceDoesNotMatch()
    {
        Ring r(8);
        FrameReader reader(r.h);
        r.write(2);
        // Slot 0 holding another record than index 0.
        gpuwatch_shm_records(r.h)[0].seq = 8;
        std::vector<FrameRecord> out;
        QCOMPARE(reader.read(out), uint64_t(1));
        QCOMPARE(out.size(), size_t(1));
        QCOMPARE(out.front().present_ns, int64_t(1000));
    }

    void readsTheGpuRingOnItsOwn()
    {
        Ring r(8);
        GpuReader reader(r.h);
        r.write(3);
        for (int i = 0; i < 10; ++i)
            gpuwatch_shm_gpu_write(r.h, 1000 * uint64_t(i), uint64_t(i), 5000 + uint32_t(i), 6000, 2);
        std::vector<GpuRecord> out;
        // Ten written into eight slots: three lost, as for the presents.
        QCOMPARE(reader.read(out), uint64_t(3));
        QCOMPARE(out.size(), size_t(7));
        QCOMPARE(out.front().record_index, uint64_t(3));
        QCOMPARE(out.back().busy_ns, 5009u);
        QCOMPARE(out.back().span_ns, 6000u);
        QCOMPARE(out.back().submissions, 2u);
        // The present ring is unaffected.
        std::vector<FrameRecord> frames;
        FrameReader(r.h).read(frames);
        QCOMPARE(frames.size(), size_t(3));
    }
};

QTEST_GUILESS_MAIN(TestFrameRing)
#include "test_framering.moc"
