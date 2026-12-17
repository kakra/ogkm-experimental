// SPDX-License-Identifier: MIT
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>
#include <string>

#include <sys/stat.h>

#include "fanchannel.h"
#include "seriesstore.h"

namespace {

constexpr int64_t kInterval = 250'000'000LL;

void write(const std::string &path, const std::string &text)
{
    FILE *f = fopen(path.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

} // namespace

class TestFanChannel : public QObject
{
    Q_OBJECT

private slots:
    void readsOnceASecond()
    {
        QTemporaryDir dir;
        const std::string root = dir.path().toStdString();
        mkdir((root + "/hwmon3").c_str(), 0755);
        write(root + "/hwmon3/name", "nct6798\n");
        write(root + "/hwmon3/fan1_input", "1200\n");
        write(root + "/hwmon3/temp1_input", "35000\n");

        FanChannel fans(root, "fan.nct6798.fan1 = CPU\n");
        QCOMPARE(fans.fans().fans().size(), size_t(1));
        QCOMPARE(fans.temps().sensors().size(), size_t(1));
        QVERIFY(fans.sample(kInterval, kInterval, 50));
        QCOMPARE(fans.rpm(), std::vector<double>{1200});
        QCOMPARE(fans.celsius(), std::vector<double>{35});
        // The next three samples read nothing.
        for (int i = 2; i <= 4; ++i)
            QVERIFY(!fans.sample(i * kInterval, kInterval, 50));
        QCOMPARE(fans.fanStore(0)->tier(0).size(), size_t(1));
        QCOMPARE(fans.tempStore(0)->tier(0).back().last, 35.0);

        // The fan seen turning stands while the CPU is warm.
        write(root + "/hwmon3/fan1_input", "0\n");
        QVERIFY(fans.sample(5 * kInterval, kInterval, 75));
        QCOMPARE(fans.stopped().level(5 * kInterval), Activity::Level::On);
        QCOMPARE(fans.fanStore(0)->tier(0).back().last, 0.0);
    }

    void withoutSensorsNothingIsRead()
    {
        QTemporaryDir dir;
        FanChannel fans(dir.path().toStdString());
        QVERIFY(!fans.sample(kInterval, kInterval, 90));
        QVERIFY(fans.rpm().empty());
    }

    // A board with temperatures but no fan channels.
    void readsTemperaturesWithoutFans()
    {
        QTemporaryDir dir;
        const std::string root = dir.path().toStdString();
        mkdir((root + "/hwmon3").c_str(), 0755);
        write(root + "/hwmon3/name", "nct6798\n");
        write(root + "/hwmon3/temp1_input", "35000\n");
        FanChannel fans(root);
        QVERIFY(fans.fans().fans().empty());
        write(root + "/hwmon3/temp1_input", "36000\n");
        QVERIFY(fans.sample(kInterval, kInterval, 40));
        QCOMPARE(fans.celsius(), std::vector<double>{36});
        QCOMPARE(fans.tempStore(0)->tier(0).back().last, 36.0);
    }

    // Started, the readings come from the thread: a sample takes only
    // what it read since the last one, and tries again at the next
    // sample if there is nothing new yet.
    void readsInAThreadOnceStarted()
    {
        QTemporaryDir dir;
        const std::string root = dir.path().toStdString();
        mkdir((root + "/hwmon3").c_str(), 0755);
        write(root + "/hwmon3/name", "nct6798\n");
        write(root + "/hwmon3/fan1_input", "1200\n");
        write(root + "/hwmon3/temp1_input", "35000\n");
        FanChannel fans(root, "fan.nct6798.fan1 = CPU\n");
        fans.start();
        QVERIFY(fans.started());
        fans.waitForReading();
        QVERIFY(fans.sample(kInterval, kInterval, 50));
        QCOMPARE(fans.rpm(), std::vector<double>{1200});
        QCOMPARE(fans.celsius(), std::vector<double>{35});
        QVERIFY(fans.fans().fans()[0].seen);
        for (int i = 2; i <= 4; ++i)
            QVERIFY(!fans.sample(i * kInterval, kInterval, 50));
        // Due again; the thread reads once a second.
        write(root + "/hwmon3/temp1_input", "37000\n");
        fans.waitForReading();
        QVERIFY(fans.sample(5 * kInterval, kInterval, 50));
        QCOMPARE(fans.celsius(), std::vector<double>{37});
        QCOMPARE(fans.tempStore(0)->tier(0).size(), size_t(2));
    }
};

QTEST_GUILESS_MAIN(TestFanChannel)
#include "test_fanchannel.moc"
