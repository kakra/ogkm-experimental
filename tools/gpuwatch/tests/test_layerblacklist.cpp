// SPDX-License-Identifier: MIT
#include <QTest>

#include "blacklist.h"

using namespace gpuwatch_layer;

class TestLayerBlacklist : public QObject
{
    Q_OBJECT

private slots:
    void leavesOutKnownLaunchers()
    {
        const auto names = blacklistFrom(std::string());
        QVERIFY(leftOut(names, "EDLaunch.exe", "EDLaunch.exe"));
        QVERIFY(leftOut(names, "wine64-preload", "epicgameslauncher.exe"));    // any case
        QVERIFY(leftOut(names, "steamwebhelper", ""));
        QVERIFY(!leftOut(names, "EliteDangerous6", "EliteDangerous64.exe"));
    }
    void leavesOutEditors()
    {
        const auto names = blacklistFrom(std::string());
        QVERIFY(leftOut(names, "zed-editor", "zed-editor"));
        QVERIFY(!leftOut(blacklistFrom("allow=zed-editor\n"), "zed-editor", "zed-editor"));
        // comm is cut to 15 characters; the executable's name still matches.
        QVERIFY(leftOut(names, "kscreenlocker_g", "kscreenlocker_greet"));
    }
    void readsTheConfiguration()
    {
        const auto names = blacklistFrom("# mine\n"
                                         "blacklist=SomeLauncher.exe\n"
                                         "  allow = edlaunch.exe \n"
                                         "blacklist=\n");
        QVERIFY(leftOut(names, "x", "SomeLauncher.exe"));
        QVERIFY(!leftOut(names, "x", "EDLaunch.exe"));              // allowed again
        QVERIFY(leftOut(names, "gpuwatch", "gpuwatch"));             // the rest stays
        QCOMPARE(names.size(), builtInBlacklist().size());           // one out, one in
    }
};

QTEST_GUILESS_MAIN(TestLayerBlacklist)
#include "test_layerblacklist.moc"
