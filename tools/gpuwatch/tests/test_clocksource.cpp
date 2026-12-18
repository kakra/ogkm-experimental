// SPDX-License-Identifier: MIT
#include "clocksource.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace clocksource;

namespace {

void write(const QTemporaryDir &dir, const char *name, const char *text)
{
    QFile f(dir.filePath(QLatin1String(name)));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

} // namespace

class TestClockSource : public QObject
{
    Q_OBJECT

private slots:
    void readsTheSourceAndTheAvailableOnes()
    {
        QTemporaryDir dir;
        write(dir, "current_clocksource", "tsc\n");
        write(dir, "available_clocksource", "tsc hpet acpi_pm \n");
        const Info info = read(dir.path().toStdString());
        QVERIFY(info.read);
        QCOMPARE(info.current, std::string("tsc"));
        QCOMPARE(info.available, (std::vector<std::string>{"tsc", "hpet", "acpi_pm"}));
        QVERIFY(problemOf(info, true) == Problem::None);
    }

    void anotherSourceThoughTheTscIsThere()
    {
        QTemporaryDir dir;
        write(dir, "current_clocksource", "hpet\n");
        write(dir, "available_clocksource", "tsc hpet acpi_pm\n");
        const Info info = read(dir.path().toStdString());
        QVERIFY(problemOf(info, true) == Problem::NotTsc);
        // Elsewhere the TSC is not the fast source to look for.
        QVERIFY(problemOf(info, false) == Problem::None);
    }

    void aTscMarkedUnstableIsGone()
    {
        QTemporaryDir dir;
        write(dir, "current_clocksource", "hpet\n");
        write(dir, "available_clocksource", "hpet acpi_pm\n");
        QVERIFY(problemOf(read(dir.path().toStdString()), true) == Problem::TscUnstable);
    }

    void noFilesNoProblem()
    {
        QTemporaryDir dir;
        const Info info = read(dir.path().toStdString());
        QVERIFY(!info.read);
        QVERIFY(problemOf(info, true) == Problem::None);
    }
};

QTEST_GUILESS_MAIN(TestClockSource)
#include "test_clocksource.moc"
