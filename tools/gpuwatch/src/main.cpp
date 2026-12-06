// SPDX-License-Identifier: MIT
// gpuwatch: live view of NVIDIA GPU sensors and the ogkm driver counters.

#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSettings>

#include "accentstyle.h"
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setStyle(new AccentStyle);
    QApplication::setOrganizationName(QStringLiteral("ogkm"));
    QApplication::setApplicationName(QStringLiteral("gpuwatch"));
    QApplication::setApplicationVersion(QStringLiteral(GPUWATCH_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("gpuwatch"));
    {
        // The Media page is called Video now: keep its chosen reference.
        QSettings settings;
        const QString oldKey = QStringLiteral("reference/Media"), newKey = QStringLiteral("reference/Video");
        if (settings.contains(oldKey)) {
            if (!settings.contains(newKey))
                settings.setValue(newKey, settings.value(oldKey));
            settings.remove(oldKey);
        }
    }
    // Prefer an icon theme's version, fall back to the built-in one.
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("gpuwatch"),
                                                 QIcon(QStringLiteral(":/gpuwatch.svg"))));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QApplication::translate("main", "Live view of NVIDIA GPU sensors and driver counters"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption hwmon(QStringLiteral("hwmon"),
                             QApplication::translate("main", "hwmon directory to read (default: the first named nvidia)"),
                             QStringLiteral("dir"));
    QCommandLineOption proc(QStringLiteral("proc"),
                            QApplication::translate("main", "directory of vram_pressure and fix_hits"),
                            QStringLiteral("dir"), QStringLiteral("/proc/driver/nvidia"));
    QCommandLineOption page(QStringLiteral("page"),
                            QApplication::translate("main", "page to start on, by its name in the sidebar (default: Overview)"),
                            QStringLiteral("name"));
    QCommandLineOption sys(QStringLiteral("sys"),
                           QApplication::translate("main", "sysfs to read the GPUs, CPU and fans from, e.g. a copy of "
                                                           "another machine's files (default: /sys)"),
                           QStringLiteral("dir"), QStringLiteral("/sys"));
    parser.addOption(hwmon);
    parser.addOption(proc);
    parser.addOption(sys);
    QCommandLineOption serverDecorations(QStringLiteral("server-decorations"),
        QApplication::translate("main", "use the window manager's title bar and frame"));
    parser.addOption(page);
    parser.addOption(serverDecorations);
    parser.process(app);

    MainWindow::Options options;
    options.hwmonDir = parser.value(hwmon).toStdString();
    options.procDir = parser.value(proc).toStdString();
    options.sysDir = parser.value(sys).toStdString();
    options.page = parser.value(page);
    options.serverDecorations = parser.isSet(serverDecorations);

    MainWindow window(options);
    window.show();

    return app.exec();
}
