// SPDX-License-Identifier: MIT
#include <QTest>

#include "gpuquantity.h"

namespace {

HwmonSensor sensor(const char *type, const char *attr, const char *label)
{
    HwmonSensor s;
    s.type = type;
    s.attr = attr;
    s.label = label;
    return s;
}

} // namespace

class TestGpuQuantity : public QObject
{
    Q_OBJECT

private slots:
    void nvidiaHwmon()
    {
        // As the ogkm hwmon device lists them, in readdir order.
        const std::vector<HwmonSensor> sensors = {
            sensor("power", "input", "power1"), sensor("power", "average", "power1"),
            sensor("power", "cap", "power1"),   sensor("temp", "input", "mem"),
            sensor("temp", "input", "gpu"),     sensor("freq", "input", "gpu"),
            sensor("freq", "input", "mem"),     sensor("busy", "input", "gpu"),
            sensor("busy", "input", "mem"),     sensor("vram", "input", "used"),
            sensor("vram", "input", "total"),
        };
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Power), 0);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::PowerCap), 2);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Temp), 4);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::MemTemp), 3);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Clock), 5);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::MemClock), 6);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Busy), 7);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::MemBusy), 8);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::VramUsed), 9);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::VramTotal), 10);
    }

    void intel()
    {
        // IntelGpu: the actual and the highest clock, RC6 and RAPL.
        const std::vector<HwmonSensor> sensors = {
            sensor("freq", "input", "gpu"),
            sensor("freq", "max", "gpu"),
            sensor("busy", "input", "gpu"),
            sensor("power", "input", "gpu"),
        };
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Clock), 0);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Busy), 2);
        QCOMPARE(findGpuSensor(sensors, GpuQuantity::Power), 3);
        for (GpuQuantity q : {GpuQuantity::PowerCap, GpuQuantity::Temp, GpuQuantity::MemTemp, GpuQuantity::MemClock,
                              GpuQuantity::MemBusy, GpuQuantity::VramUsed, GpuQuantity::VramTotal})
            QCOMPARE(findGpuSensor(sensors, q), -1);
    }

    void units()
    {
        QCOMPARE(gpuQuantityInfo(GpuQuantity::Clock).scale, 0.001);
        QCOMPARE(QString::fromUtf8(gpuQuantityInfo(GpuQuantity::Clock).unit), QStringLiteral("GHz"));
        QCOMPARE(gpuQuantityInfo(GpuQuantity::Power).scale, 1.0);
        QCOMPARE(QString::fromUtf8(gpuQuantityInfo(GpuQuantity::VramTotal).unit), QStringLiteral("GiB"));
    }
};

QTEST_GUILESS_MAIN(TestGpuQuantity)
#include "test_gpuquantity.moc"
