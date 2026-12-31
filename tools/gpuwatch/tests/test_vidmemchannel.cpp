// SPDX-License-Identifier: MIT
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include "vidmemchannel.h"

namespace {

constexpr int64_t kSecond = 1'000'000'000LL;

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

// One region of 128 frames in one chunk: 2 words per plane, 112 bytes.
const QByteArray kLayout = "version 1\nclock monotonic\nnow_ns 1\nframe_size 65536\nchunk_frames 32768\n"
                           "chunk_bytes 28672\n"
                           "planes unpinned pinned evicting scrubbing persistent numa_reuse blacklist\n"
                           "regions 1\nregion 0 base 0x0 size 8388608 frames 128 first_frame 0 offset 0 bytes 112\n"
                           "bitmap_bytes 112\n";

// Frames 0..15 and 64..79 pinned: free runs 16..63 (48) and 80..127 (48).
QByteArray bitmap()
{
    QByteArray b(112, '\0');
    // Plane 1 (pinned) starts at byte 16: word 0 bits 0..15, word 1 bits 0..15.
    b[16] = char(0xff);
    b[17] = char(0xff);
    b[24] = char(0xff);
    b[25] = char(0xff);
    return b;
}

} // namespace

class TestVidmemChannel : public QObject
{
    Q_OBJECT

private slots:
    void recordsTheMap()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        writeFile(dir.filePath(QStringLiteral("vidmem_layout")), kLayout);
        writeFile(dir.filePath(QStringLiteral("vidmem_bitmap")), bitmap());
        writeFile(dir.filePath(QStringLiteral("vidmem_stats")),
                  "now_ns 1\ntotal_frames 128\nfree_frames 96\ntotal_2m_pages 4\nfree_2m_pages 2\n");
        VidmemChannel c;
        QVERIFY(c.open(dir.path().toStdString()));
        QVERIFY(c.available());
        c.sample(kSecond, kSecond);
        QVERIFY(c.ok());
        QCOMPARE(c.generation(), uint64_t(1));
        QCOMPARE(c.snapshotNs(), kSecond);
        QCOMPARE(c.summary().freeFrames, uint64_t(96));
        QCOMPARE(c.summary().largestRun, uint64_t(48));
        QCOMPARE(c.summary().runs, uint64_t(2));
        QCOMPARE(c.stats().free2m, uint64_t(2));
        QCOMPARE(c.freeStore().tier(0).back().last, 6.0);       // 96 frames of 64 KiB
        QCOMPARE(c.largestStore().tier(0).back().last, 3.0);
        QCOMPARE(c.fragmentationStore().tier(0).back().last, 0.5);

        // A lost GPU: the snapshot stays, the series get a gap.
        QFile::remove(dir.filePath(QStringLiteral("vidmem_bitmap")));
        c.sample(2 * kSecond, kSecond);
        QVERIFY(!c.ok());
        QVERIFY(!c.error().empty());
        QCOMPARE(c.generation(), uint64_t(1));
        QCOMPARE(c.summary().largestRun, uint64_t(48));
        QVERIFY(c.largestStore().tier(0).back().empty());
    }

    void unavailableWithoutTheFiles()
    {
        QTemporaryDir dir;
        VidmemChannel c;
        QVERIFY(!c.open(dir.path().toStdString()));
        c.sample(kSecond, kSecond);
        QVERIFY(!c.ok());
        QCOMPARE(c.generation(), uint64_t(0));

        // Another layout version is not read either.
        QByteArray v2 = kLayout;
        v2.replace("version 1", "version 2");
        writeFile(dir.filePath(QStringLiteral("vidmem_layout")), v2);
        QVERIFY(!c.open(dir.path().toStdString()));
    }

    void countsFragmentationFailures()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("pma_contig_fail"));
        ContigFail f;
        QVERIFY(!f.open(path.toStdString()));
        writeFile(path, "now_ns 1\ncount 10\nlast_bytes 6291456\nfrag_fail 8\n");
        QVERIFY(f.open(path.toStdString()));
        f.sample(kSecond, kSecond);
        QCOMPARE(f.fragStore().tier(0).back().last, 0.0);       // no previous read
        QCOMPARE(f.value("last_bytes"), uint64_t(6291456));
        writeFile(path, "now_ns 2\ncount 13\nlast_bytes 11010048\nfrag_fail 11\n");
        f.sample(2 * kSecond, kSecond);
        QCOMPARE(f.fragStore().tier(0).back().last, 3.0);
        QCOMPARE(f.value("count"), uint64_t(13));
        QCOMPARE(f.value("missing"), uint64_t(0));
        // A reloaded module starts at 0.
        writeFile(path, "now_ns 3\ncount 1\nfrag_fail 1\n");
        f.sample(3 * kSecond, kSecond);
        QCOMPARE(f.fragStore().tier(0).back().last, 0.0);
        QFile::remove(path);
        f.sample(4 * kSecond, kSecond);
        QVERIFY(f.fragStore().tier(0).back().empty());
    }
};

QTEST_GUILESS_MAIN(TestVidmemChannel)
#include "test_vidmemchannel.moc"
