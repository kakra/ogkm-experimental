// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include <unistd.h>

#include "drmclients.h"

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

// A file descriptor of a process in a fake procfs: the link in fd/ and
// its fdinfo.
void addFd(const QString &proc, int pid, int fd, const char *target, const QByteArray &fdinfo)
{
    const QString dir = QStringLiteral("%1/%2").arg(proc).arg(pid);
    QVERIFY(QDir().mkpath(dir + QStringLiteral("/fd")));
    QVERIFY(QDir().mkpath(dir + QStringLiteral("/fdinfo")));
    const QString link = QStringLiteral("%1/fd/%2").arg(dir).arg(fd);
    QFile::remove(link);
    QVERIFY(QFile::link(QString::fromLatin1(target), link));
    writeFile(QStringLiteral("%1/fdinfo/%2").arg(dir).arg(fd), fdinfo);
}

QByteArray i915Client(int id, const char *resident, const char *render, const char *pdev = "0000:00:02.0")
{
    return QByteArray("pos:\t0\nflags:\t02100002\nmnt_id:\t39\nino:\t124\ndrm-driver:\ti915\n") +
           "drm-client-id:\t" + QByteArray::number(id) + "\ndrm-pdev:\t" + pdev +
           "\ndrm-total-system0:\t900 MiB\ndrm-shared-system0:\t0\ndrm-resident-system0:\t" + resident +
           "\ndrm-purgeable-system0:\t0\ndrm-resident-stolen-system0:\t0\ndrm-engine-render:\t" + render +
           " ns\ndrm-engine-capacity-video:\t2\ndrm-engine-video:\t0 ns\n";
}

constexpr int64_t kSecond = 1000000000LL;

} // namespace

class TestDrmClients : public QObject
{
    Q_OBJECT

private slots:
    void sumsClientsOnce()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        // One client through two file descriptors and a second process.
        addFd(proc, 100, 5, "/dev/dri/renderD128", i915Client(7, "268 KiB", "1000"));
        addFd(proc, 100, 6, "/dev/dri/renderD128", i915Client(7, "268 KiB", "1000"));
        addFd(proc, 101, 3, "/dev/dri/card0", i915Client(7, "268 KiB", "1000"));
        addFd(proc, 200, 9, "/dev/dri/renderD128", i915Client(8, "3 MiB", "500"));
        // Another GPU, and files that are no DRM devices.
        addFd(proc, 300, 4, "/dev/dri/renderD129", i915Client(7, "1 GiB", "9000", "0000:01:00.0"));
        addFd(proc, 200, 1, "/dev/null", "pos:\t0\nflags:\t02\n");
        addFd(proc, 200, 2, "/tmp/drm-driver", i915Client(99, "1 GiB", "9000"));
        QVERIFY(QDir().mkpath(proc + QStringLiteral("/self/fd")));

        DrmClients clients("0000:00:02.0", proc.toStdString());
        clients.discover();
        const auto &t = clients.totals();
        QCOMPARE(t.clients, 2);
        QVERIFY(t.memory);
        QCOMPARE(t.residentBytes(), uint64_t(268 * 1024 + 3 * 1024 * 1024));
        QCOMPARE(t.resident.at("system0"), uint64_t(268 * 1024 + 3 * 1024 * 1024));
        QCOMPARE(t.resident.at("stolen-system0"), uint64_t(0));
        QCOMPARE(t.engineNs.at("render"), uint64_t(1500));
        QCOMPARE(t.engineNs.at("video"), uint64_t(0));
        QVERIFY(!t.engineNs.count("capacity-video"));

        // Without a device every GPU's clients count.
        DrmClients all(std::string(), proc.toStdString());
        all.discover();
        QCOMPARE(all.totals().clients, 3);
    }

    void olderKeys()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        // amdgpu before the common memory keys, and a kernel without any.
        addFd(proc, 10, 3, "/dev/dri/renderD128",
              "drm-driver:\tamdgpu\ndrm-client-id:\t1\ndrm-pdev:\t0000:04:00.0\n"
              "drm-memory-vram:\t100 MiB\ndrm-memory-gtt:\t20 MiB\ndrm-memory-cpu:\t4 KiB\ndrm-engine-gfx:\t77 ns\n");
        DrmClients amd("0000:04:00.0", proc.toStdString());
        amd.discover();
        QCOMPARE(amd.totals().resident.at("vram"), uint64_t(100) << 20);
        QCOMPARE(amd.totals().resident.at("gtt"), uint64_t(20) << 20);
        QCOMPARE(amd.totals().engineNs.at("gfx"), uint64_t(77));
        // Who holds it: a second process with the new keys, more VRAM.
        writeFile(proc + QStringLiteral("/10/comm"), "game\n");
        addFd(proc, 11, 4, "/dev/dri/renderD128",
              "drm-driver:\tamdgpu\ndrm-client-id:\t2\ndrm-pdev:\t0000:04:00.0\n"
              "drm-resident-vram:\t1 GiB\ndrm-resident-gtt:\t5 MiB\n");
        writeFile(proc + QStringLiteral("/11/comm"), "chrome\n");
        amd.discover();
        const auto &holders = amd.totals().vramHolders;
        QCOMPARE(int(holders.size()), 2);
        QCOMPARE(holders[0].name, std::string("chrome"));
        QCOMPARE(holders[0].bytes, uint64_t(1) << 30);
        QCOMPARE(holders[1].pid, 10);
        QCOMPARE(holders[1].bytes, uint64_t(100) << 20);

        addFd(proc, 10, 3, "/dev/dri/renderD128",
              "drm-driver:\ti915\ndrm-client-id:\t1\ndrm-pdev:\t0000:00:02.0\ndrm-engine-render:\t5 ns\n");
        DrmClients old("0000:00:02.0", proc.toStdString());
        old.discover();
        QCOMPARE(old.totals().clients, 1);
        QVERIFY(!old.totals().memory);
        QCOMPARE(old.totals().residentBytes(), uint64_t(0));
    }

    void samplesAtItsOwnPace()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        addFd(proc, 100, 5, "/dev/dri/renderD128", i915Client(7, "1 MiB", "0"));
        DrmClients clients("0000:00:02.0", proc.toStdString());
        QCOMPARE(clients.sample(10 * kSecond).residentBytes(), uint64_t(1) << 20);

        // Within the second the last values stay.
        addFd(proc, 100, 5, "/dev/dri/renderD128", i915Client(7, "2 MiB", "0"));
        addFd(proc, 200, 9, "/dev/dri/renderD128", i915Client(8, "4 MiB", "0"));
        QCOMPARE(clients.sample(10 * kSecond + kSecond / 2).residentBytes(), uint64_t(1) << 20);
        // After one the known file descriptors are read again, after two
        // new ones are found.
        QCOMPARE(clients.sample(11 * kSecond).residentBytes(), uint64_t(2) << 20);
        QCOMPARE(clients.sample(12 * kSecond).residentBytes(), uint64_t(6) << 20);

        // A process that went leaves no values.
        QVERIFY(QDir(proc + QStringLiteral("/200")).removeRecursively());
        QCOMPARE(clients.sample(13 * kSecond).residentBytes(), uint64_t(2) << 20);
        QCOMPARE(clients.totals().clients, 1);
    }

    // amdgpu names dec, enc and jpeg only once a client used them: their
    // first time counts from 0, unless it is more than the interval.
    void engineNamedLater()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        const QByteArray head = "drm-driver:\tamdgpu\ndrm-pdev:\t0000:04:00.0\ndrm-client-id:\t3\n";
        addFd(proc, 100, 5, "/dev/dri/renderD128", head + "drm-engine-gfx:\t0 ns\n");
        DrmClients clients("0000:04:00.0", proc.toStdString());
        clients.discover(10 * kSecond);
        addFd(proc, 100, 5, "/dev/dri/renderD128",
              head + "drm-engine-gfx:\t0 ns\ndrm-engine-dec:\t" + QByteArray::number(kSecond / 5)
                  + " ns\ndrm-engine-enc:\t" + QByteArray::number(5 * kSecond) + " ns\n");
        clients.discover(11 * kSecond);
        QCOMPARE(clients.totals().busyOf("dec"), 20.0);
        QCOMPARE(clients.totals().busyOf("enc"), 0.0);
    }

    void engineShares()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        const auto client = [](int id, qint64 render, qint64 video) {
            return QByteArray("drm-driver:\ti915\ndrm-pdev:\t0000:00:02.0\ndrm-client-id:\t") + QByteArray::number(id) +
                   "\ndrm-engine-render:\t" + QByteArray::number(render) + " ns\ndrm-engine-capacity-video:\t2\n"
                   "drm-engine-video:\t" + QByteArray::number(video) + " ns\ndrm-engine-copy:\t0 ns\n";
        };
        addFd(proc, 100, 5, "/dev/dri/renderD128", client(7, 5 * kSecond, 0));
        addFd(proc, 200, 9, "/dev/dri/renderD128", client(8, 0, 90 * kSecond));
        writeFile(proc + QStringLiteral("/100/comm"), "kwin_wayland\n");
        writeFile(proc + QStringLiteral("/200/comm"), "mpv\n");
        DrmClients clients("0000:00:02.0", proc.toStdString());
        clients.discover(10 * kSecond);
        // No share before a second read.
        QVERIFY(clients.totals().busy.empty());
        QVERIFY(std::isnan(clients.totals().busyOf("render")));

        // A second later: 100 ms of rendering for one client, 500 ms of
        // one of two video engines for the other, and a client that
        // came with an hour behind it.
        addFd(proc, 100, 5, "/dev/dri/renderD128", client(7, 5 * kSecond + kSecond / 10, 0));
        addFd(proc, 200, 9, "/dev/dri/renderD128", client(8, 0, 90 * kSecond + kSecond / 2));
        addFd(proc, 300, 4, "/dev/dri/renderD128", client(9, 3600 * kSecond, 0));
        clients.discover(11 * kSecond);
        const auto &t = clients.totals();
        QCOMPARE(t.busyOf("render"), 10.0);
        QCOMPARE(t.busyOf("video"), 25.0);
        QCOMPARE(t.busyOf("copy"), 0.0);
        QVERIFY(std::isnan(t.busyOf("compute")));
        QCOMPARE(t.active.size(), size_t(2));
        QCOMPARE(t.active[0].name, std::string("mpv"));
        QCOMPARE(t.active[0].pid, 200);
        QCOMPARE(t.active[0].busy.at("video"), 25.0);
        QCOMPARE(t.active[1].name, std::string("kwin_wayland"));
        QCOMPARE(t.active[1].total, 10.0);

        // Half a second of idling; the client that came now counts.
        addFd(proc, 300, 4, "/dev/dri/renderD128", client(9, 3600 * kSecond + kSecond / 4, 0));
        clients.refresh(11 * kSecond + kSecond / 2);
        QCOMPARE(clients.totals().busyOf("render"), 50.0);
        QCOMPARE(clients.totals().busyOf("video"), 0.0);
        QCOMPARE(clients.totals().active.size(), size_t(1));
        QCOMPARE(clients.totals().active[0].pid, 300);
    }

    void namesWhatItMayNotRead()
    {
        if (geteuid() == 0)
            QSKIP("root reads every directory");
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        const QByteArray own = "Name:\tx\nUid:\t" + QByteArray::number(getuid()) + "\t" +
                               QByteArray::number(getuid()) + "\t0\t0\nGid:\t0\n";
        addFd(proc, 100, 5, "/dev/dri/renderD128", i915Client(7, "1 MiB", "0"));
        // The compositor with a file capability, twice; sudo, the user's
        // by its real id only; and another user's process.
        const auto hidden = [&](int pid, const QByteArray &comm, const QByteArray &status) {
            const QString dir = QStringLiteral("%1/%2").arg(proc).arg(pid);
            QVERIFY(QDir().mkpath(dir + QStringLiteral("/fd")));
            writeFile(dir + QStringLiteral("/comm"), comm + "\n");
            writeFile(dir + QStringLiteral("/status"), status);
            QVERIFY(QFile::setPermissions(dir + QStringLiteral("/fd"), QFileDevice::Permissions()));
        };
        hidden(200, "kwin_wayland", own);
        hidden(201, "kwin_wayland", own);
        hidden(202, "keepassxc", own);
        hidden(300, "sudo", "Name:\tsudo\nUid:\t" + QByteArray::number(getuid()) + "\t0\t0\t0\n");
        hidden(400, "sddm", "Name:\tsddm\nUid:\t0\t0\t0\t0\n");

        DrmClients clients("0000:00:02.0", proc.toStdString());
        clients.discover();
        QCOMPARE(clients.totals().clients, 1);
        const std::vector<std::string> expected{"keepassxc", "kwin_wayland"};
        QCOMPARE(clients.totals().unreadable, expected);
        QVERIFY(DrmClients::isCompositor("kwin_wayland"));
        QVERIFY(!DrmClients::isCompositor("keepassxc"));

        // Gone with its process.
        for (int pid : {200, 201, 202, 300, 400})
            QFile::setPermissions(QStringLiteral("%1/%2/fd").arg(proc).arg(pid), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(QDir(proc + QStringLiteral("/200")).removeRecursively());
        QVERIFY(QDir(proc + QStringLiteral("/201")).removeRecursively());
        clients.discover();
        QCOMPARE(clients.totals().unreadable, std::vector<std::string>{});
    }

    void readsInItsThread()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString proc = root.path();
        addFd(proc, 100, 5, "/dev/dri/renderD128", i915Client(7, "1 MiB", "0"));
        DrmClients clients("0000:00:02.0", proc.toStdString());
        clients.discover();
        clients.start(5 * 1000000);     // every 5 ms
        QVERIFY(clients.started());
        // What was read before the thread started is there at once.
        QCOMPARE(clients.sample(0).residentBytes(), uint64_t(1) << 20);
        addFd(proc, 100, 5, "/dev/dri/renderD128", i915Client(7, "2 MiB", "0"));
        addFd(proc, 200, 9, "/dev/dri/renderD128", i915Client(8, "4 MiB", "0"));
        QTRY_COMPARE(clients.sample(0).residentBytes(), uint64_t(6) << 20);
        QCOMPARE(clients.sample(0).clients, 2);
    }
};

QTEST_GUILESS_MAIN(TestDrmClients)
#include "test_drmclients.moc"
