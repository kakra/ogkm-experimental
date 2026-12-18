// SPDX-License-Identifier: MIT
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTest>

#include "windowplacement.h"

using WindowPlacement::Rect;

namespace {

// Two screens side by side, the right one smaller and lower.
const std::vector<Rect> kScreens = {{0, 0, 2560, 1440}, {2560, 200, 1920, 1080}};

// A stand-in for KWin's scripting API, enough for kwinScript(); the
// script's text goes after it, then the moves of a window.
const char *kHarness = R"(
const calls = [];
function callDBus(...args) { calls.push(args); }
function signal() {
    const slots = [];
    return {
        connect: f => slots.push(f),
        disconnect: f => { const i = slots.indexOf(f); if (i >= 0) slots.splice(i, 1); },
        emit: (...a) => slots.slice().forEach(f => f(...a)),
        count: () => slots.length,
    };
}
function window(pid, normal) {
    return {pid: pid, normalWindow: normal, frameGeometry: {x: 5, y: 6, width: 800, height: 600},
            frameGeometryChanged: signal()};
}
const other = window(1, true);
const tooltip = window(4242, false);
const mine = window(4242, true);
let list = [other, tooltip];
const workspace = {windowAdded: signal(), windowList: () => list};
)";

} // namespace

class TestWindowPlacement : public QObject
{
    Q_OBJECT

private:
    // Runs the script for pid 4242 in node with the harness; mine shows up
    // after the start or is there already. Empty where there is no node.
    QJsonObject runScript(const std::optional<Rect> &moveTo, bool alreadyThere)
    {
        const QByteArray node = qgetenv("NODE");
        if (node.isEmpty())
            return {};
        const WindowPlacement::ScriptTarget target{":1.42", "/org/ogkm/gpuwatch/Window",
                                                   "org.ogkm.gpuwatch.Window", "framePosition"};
        QByteArray js = kHarness;
        if (alreadyThere)
            js += "list.push(mine);\n";
        js += QByteArray::fromStdString(WindowPlacement::kwinScript(4242, moveTo, target));
        js += R"(
workspace.windowAdded.emit(other);
workspace.windowAdded.emit(mine);
const placed = Object.assign({}, mine.frameGeometry);
mine.frameGeometry = {x: 100, y: 200, width: 900, height: 700};
mine.frameGeometryChanged.emit();
console.log(JSON.stringify({calls: calls, placed: placed, listeners: workspace.windowAdded.count(),
                            otherListeners: other.frameGeometryChanged.count()}));
)";
        QProcess p;
        p.start(QString::fromLocal8Bit(node), {QStringLiteral("-")});
        p.write(js);
        p.closeWriteChannel();
        if (!p.waitForFinished(10000) || p.exitCode() != 0) {
            qWarning().noquote() << p.readAllStandardError();
            return {{QStringLiteral("failed"), true}};
        }
        return QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    }

    // Runs the keep-above script for pid 4242 like runScript(); reports
    // each window's keepAbove (null where the script left it alone).
    QJsonObject runKeepAbove(bool on, bool alreadyThere)
    {
        const QByteArray node = qgetenv("NODE");
        if (node.isEmpty())
            return {};
        QByteArray js = kHarness;
        if (alreadyThere)
            js += "list.push(mine);\n";
        js += QByteArray::fromStdString(WindowPlacement::keepAboveScript(4242, on));
        js += R"(
workspace.windowAdded.emit(other);
workspace.windowAdded.emit(tooltip);
workspace.windowAdded.emit(mine);
const above = w => w.keepAbove === undefined ? null : w.keepAbove;
console.log(JSON.stringify({mine: above(mine), other: above(other), tooltip: above(tooltip),
                            listeners: workspace.windowAdded.count()}));
)";
        QProcess p;
        p.start(QString::fromLocal8Bit(node), {QStringLiteral("-")});
        p.write(js);
        p.closeWriteChannel();
        if (!p.waitForFinished(10000) || p.exitCode() != 0) {
            qWarning().noquote() << p.readAllStandardError();
            return {{QStringLiteral("failed"), true}};
        }
        return QJsonDocument::fromJson(p.readAllStandardOutput()).object();
    }

    void checkScript(const QJsonObject &r, const QString &firstReport, const Rect &placed)
    {
        QVERIFY(!r.contains(QStringLiteral("failed")));
        // Done looking for the window: no handler left for new ones, none
        // on the other process's window.
        QCOMPARE(r.value(QStringLiteral("listeners")).toInt(), 0);
        QCOMPARE(r.value(QStringLiteral("otherListeners")).toInt(), 0);
        const QJsonObject g = r.value(QStringLiteral("placed")).toObject();
        QCOMPARE((Rect{g.value(QStringLiteral("x")).toInt(), g.value(QStringLiteral("y")).toInt(),
                       g.value(QStringLiteral("width")).toInt(), g.value(QStringLiteral("height")).toInt()}),
                 placed);
        // A report at the start and one at the move, each the frame's
        // position to the one method.
        const QJsonArray calls = r.value(QStringLiteral("calls")).toArray();
        QCOMPARE(calls.size(), 2);
        const QJsonArray first = calls.at(0).toArray();
        QCOMPARE(first.size(), 5);
        QCOMPARE(first.at(0).toString(), QStringLiteral(":1.42"));
        QCOMPARE(first.at(1).toString(), QStringLiteral("/org/ogkm/gpuwatch/Window"));
        QCOMPARE(first.at(2).toString(), QStringLiteral("org.ogkm.gpuwatch.Window"));
        QCOMPARE(first.at(3).toString(), QStringLiteral("framePosition"));
        QCOMPARE(first.at(4).toString(), firstReport);
        QCOMPARE(calls.at(1).toArray().at(4).toString(), QStringLiteral("100 200"));
    }

private slots:
    void sizeFitsTheLargestScreen()
    {
        QCOMPARE(WindowPlacement::fitSize(1280, 860, kScreens), (Rect{0, 0, 1280, 860}));
        QCOMPARE(WindowPlacement::fitSize(5000, 3000, kScreens), (Rect{0, 0, 2560, 1440}));
        QVERIFY(!WindowPlacement::fitSize(0, 860, kScreens));
        QVERIFY(!WindowPlacement::fitSize(1280, 860, {}));
    }

    void keptPlaceStaysWhereItFits()
    {
        const Rect onRight{3000, 300, 1280, 860};
        QCOMPARE(WindowPlacement::fitOnScreen(onRight, kScreens), onRight);
        const Rect onLeft{-10, 0, 1280, 860};
        QCOMPARE(WindowPlacement::fitOnScreen(onLeft, kScreens), (Rect{0, 0, 1280, 860}));
    }

    void keptPlaceMovesIntoItsScreen()
    {
        // Hanging out at the bottom right of the right screen.
        QCOMPARE(WindowPlacement::fitOnScreen({3800, 900, 1280, 860}, kScreens),
                 (Rect{3200, 420, 1280, 860}));
        // Larger than the right screen: shrunk to it.
        QCOMPARE(WindowPlacement::fitOnScreen({3000, 300, 2400, 1400}, kScreens),
                 (Rect{2560, 200, 1920, 1080}));
    }

    void keptPlaceOffAllScreensIsDropped()
    {
        // The middle of the top edge is where the title bar is grabbed.
        QVERIFY(!WindowPlacement::fitOnScreen({5000, 300, 1280, 860}, kScreens));
        // Above the right screen, which starts lower.
        QVERIFY(!WindowPlacement::fitOnScreen({3000, 100, 1280, 860}, kScreens));
        QVERIFY(!WindowPlacement::fitOnScreen({0, 0, 1280, 860}, {}));
        QVERIFY(!WindowPlacement::fitOnScreen({0, 0, 0, 860}, kScreens));
    }

    void positionRoundTrips()
    {
        int x = 0;
        int y = 0;
        QVERIFY(WindowPlacement::parsePosition(WindowPlacement::formatPosition(-1920, 37), x, y));
        QCOMPARE(x, -1920);
        QCOMPARE(y, 37);
        QVERIFY(WindowPlacement::parsePosition(" 12 34 ", x, y));
        QCOMPARE(x, 12);
        for (const char *bad : {"", "12", "12 x", "12 34 56", "1.5 2"})
            QVERIFY2(!WindowPlacement::parsePosition(bad, x, y), bad);
        QCOMPARE(x, 12);
    }

    void scriptMovesAndReportsTheWindow()
    {
        const QJsonObject r = runScript(Rect{3000, 300, 1280, 860}, false);
        if (r.isEmpty())
            QSKIP("node not found");
        checkScript(r, QStringLiteral("3000 300"), {3000, 300, 800, 600});
    }

    void scriptFindsAWindowThereAlready()
    {
        const QJsonObject r = runScript(Rect{3000, 300, 1280, 860}, true);
        if (r.isEmpty())
            QSKIP("node not found");
        checkScript(r, QStringLiteral("3000 300"), {3000, 300, 800, 600});
    }

    void scriptWithoutPlaceOnlyReports()
    {
        const QJsonObject r = runScript(std::nullopt, false);
        if (r.isEmpty())
            QSKIP("node not found");
        checkScript(r, QStringLiteral("5 6"), {5, 6, 800, 600});
    }

    void keepAboveWaitsForTheWindow()
    {
        // At a start under load the window shows up only after the script
        // ran: it must still be kept above.
        const QJsonObject r = runKeepAbove(true, false);
        if (r.isEmpty())
            QSKIP("node not found");
        QVERIFY(!r.contains(QStringLiteral("failed")));
        QCOMPARE(r.value(QStringLiteral("mine")), QJsonValue(true));
        QCOMPARE(r.value(QStringLiteral("other")), QJsonValue(QJsonValue::Null));
        QCOMPARE(r.value(QStringLiteral("tooltip")), QJsonValue(QJsonValue::Null));
        QCOMPARE(r.value(QStringLiteral("listeners")).toInt(), 0);
    }

    void keepAboveSetsAWindowThereAlready()
    {
        for (const bool on : {true, false}) {
            const QJsonObject r = runKeepAbove(on, true);
            if (r.isEmpty())
                QSKIP("node not found");
            QVERIFY(!r.contains(QStringLiteral("failed")));
            QCOMPARE(r.value(QStringLiteral("mine")), QJsonValue(on));
            QCOMPARE(r.value(QStringLiteral("other")), QJsonValue(QJsonValue::Null));
            QCOMPARE(r.value(QStringLiteral("listeners")).toInt(), 0);
        }
    }

    void outputsScriptReportsTheWindowsOutputs()
    {
        const QByteArray node = qgetenv("NODE");
        if (node.isEmpty())
            QSKIP("node not found");
        const WindowPlacement::ScriptTarget target{":1.42", "/org/ogkm/gpuwatch/Outputs",
                                                   "org.ogkm.gpuwatch.Outputs", "windowOutputs"};
        QByteArray js = kHarness;
        js += R"(
mine.output = {name: "DP-2"};
mine.fullScreen = true;
mine.frameGeometry = {x: 0, y: 0, width: 3840, height: 2160};
tooltip.output = {name: "DP-3"};
other.output = {name: "DP-3"};
list.push(mine);
)";
        js += QByteArray::fromStdString(WindowPlacement::outputsScript({4242}, target));
        js += "console.log(JSON.stringify(calls));\n";
        QProcess p;
        p.start(QString::fromLocal8Bit(node), {QStringLiteral("-")});
        p.write(js);
        p.closeWriteChannel();
        QVERIFY(p.waitForFinished(10000));
        QCOMPARE(p.exitCode(), 0);
        const QJsonArray calls = QJsonDocument::fromJson(p.readAllStandardOutput()).array();
        QCOMPARE(calls.size(), 1);
        const QJsonArray call = calls.at(0).toArray();
        QCOMPARE(call.at(3).toString(), QStringLiteral("windowOutputs"));
        // The tooltip of the process is no window of its own; the other
        // process is not asked for.
        QCOMPARE(call.at(4).toString(), QStringLiteral("4242 1 8294400 DP-2"));
    }

    void scriptQuotesItsStrings()
    {
        const std::string js = WindowPlacement::kwinScript(
            1, std::nullopt, {"a\"b", "c\\d", "e\nf", "m"});
        QVERIFY(js.find("\"a\\\"b\"") != std::string::npos);
        QVERIFY(js.find("\"c\\\\d\"") != std::string::npos);
        QVERIFY(js.find("\"e\\x0af\"") != std::string::npos);
    }
};

QTEST_GUILESS_MAIN(TestWindowPlacement)
#include "test_windowplacement.moc"
