// SPDX-License-Identifier: MIT
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <cmath>

#include "intelgpu.h"

namespace {

void writeFile(const QString &path, const QByteArray &data)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

int find(const IntelGpu &gpu, const char *type, const char *attr)
{
    const auto &s = gpu.sensors();
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i].type == type && s[i].attr == attr && s[i].label == "gpu")
            return int(i);
    return -1;
}

constexpr int64_t kSecond = 1000000000LL;

} // namespace

class TestIntelGpu : public QObject
{
    Q_OBJECT

private slots:
    void i915()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir dir(root.path());
        QVERIFY(dir.mkpath(QStringLiteral("class/drm/card0/power")));
        QVERIFY(dir.mkpath(QStringLiteral("class/powercap/intel-rapl:0")));
        QVERIFY(dir.mkpath(QStringLiteral("class/powercap/intel-rapl:0:0")));
        QVERIFY(dir.mkpath(QStringLiteral("class/powercap/intel-rapl:0:1")));
        const QString card = dir.filePath(QStringLiteral("class/drm/card0"));
        writeFile(card + QStringLiteral("/gt_act_freq_mhz"), "350\n");
        writeFile(card + QStringLiteral("/gt_RP0_freq_mhz"), "1100\n");
        writeFile(card + QStringLiteral("/power/rc6_residency_ms"), "1000\n");
        const QString zones = dir.filePath(QStringLiteral("class/powercap/"));
        writeFile(zones + QStringLiteral("intel-rapl:0/name"), "package-0\n");
        writeFile(zones + QStringLiteral("intel-rapl:0:0/name"), "core\n");
        writeFile(zones + QStringLiteral("intel-rapl:0:1/name"), "uncore\n");
        writeFile(zones + QStringLiteral("intel-rapl:0:1/max_energy_range_uj"), "262143328850\n");
        writeFile(zones + QStringLiteral("intel-rapl:0:1/energy_uj"), "262143000000\n");

        IntelGpu gpu;
        std::string error;
        QVERIFY(gpu.open(card.toStdString(), "i915", root.path().toStdString(), true, error));
        QCOMPARE(QString::fromStdString(gpu.source()), QStringLiteral("i915"));
        const int freq = find(gpu, "freq", "input"), max = find(gpu, "freq", "max");
        const int busy = find(gpu, "busy", "input"), power = find(gpu, "power", "input");
        QVERIFY(freq >= 0 && max >= 0 && busy >= 0 && power >= 0);
        QVERIFY(gpu.powerProblem().empty());

        // The first read has no interval yet.
        std::vector<double> v;
        gpu.readAt(v, 10 * kSecond);
        QCOMPARE(v[size_t(freq)], 350.0);
        QCOMPARE(v[size_t(max)], 1100.0);
        QVERIFY(std::isnan(v[size_t(busy)]));
        QVERIFY(std::isnan(v[size_t(power)]));

        // A second later: 750 ms in RC6, 5 J across the counter's wrap.
        writeFile(card + QStringLiteral("/gt_act_freq_mhz"), "1100\n");
        writeFile(card + QStringLiteral("/power/rc6_residency_ms"), "1750\n");
        writeFile(zones + QStringLiteral("intel-rapl:0:1/energy_uj"), "4671150\n");
        gpu.readAt(v, 11 * kSecond);
        QCOMPARE(v[size_t(freq)], 1100.0);
        QCOMPARE(v[size_t(busy)], 25.0);
        QVERIFY(std::abs(v[size_t(power)] - 5.0) < 1e-6);

        // Half a second, 2 J, never in RC6.
        writeFile(card + QStringLiteral("/power/rc6_residency_ms"), "1750\n");
        writeFile(zones + QStringLiteral("intel-rapl:0:1/energy_uj"), "6671150\n");
        gpu.readAt(v, 11 * kSecond + kSecond / 2);
        QCOMPARE(v[size_t(busy)], 100.0);
        QVERIFY(std::abs(v[size_t(power)] - 4.0) < 1e-6);
    }

    void xeWithoutPowercap()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir dir(root.path());
        QVERIFY(dir.mkpath(QStringLiteral("class/drm/card1/device/tile0/gt0/freq0")));
        QVERIFY(dir.mkpath(QStringLiteral("class/drm/card1/device/tile0/gt0/gtidle")));
        const QString gt = dir.filePath(QStringLiteral("class/drm/card1/device/tile0/gt0"));
        writeFile(gt + QStringLiteral("/freq0/act_freq"), "1950\n");
        writeFile(gt + QStringLiteral("/freq0/rp0_freq"), "2250\n");
        writeFile(gt + QStringLiteral("/gtidle/idle_residency_ms"), "0\n");

        IntelGpu gpu;
        std::string error;
        QVERIFY(gpu.open(dir.filePath(QStringLiteral("class/drm/card1")).toStdString(), "xe",
                         root.path().toStdString(), true, error));
        QVERIFY(find(gpu, "power", "input") < 0);
        QVERIFY(QString::fromStdString(gpu.powerProblem()).contains(QStringLiteral("CONFIG_POWERCAP")));
        std::vector<double> v;
        gpu.readAt(v, kSecond);
        writeFile(gt + QStringLiteral("/gtidle/idle_residency_ms"), "100\n");
        gpu.readAt(v, 2 * kSecond);
        QCOMPARE(v[size_t(find(gpu, "freq", "input"))], 1950.0);
        QCOMPARE(v[size_t(find(gpu, "busy", "input"))], 90.0);
    }

    void nothing()
    {
        QTemporaryDir root;
        IntelGpu gpu;
        std::string error;
        QVERIFY(!gpu.open(root.path().toStdString() + "/card9", "i915", root.path().toStdString(), false, error));
        QVERIFY(!error.empty());
    }
};

QTEST_GUILESS_MAIN(TestIntelGpu)
#include "test_intelgpu.moc"
