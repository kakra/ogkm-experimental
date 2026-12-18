// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>

#include <cstdint>

namespace display {
class Outputs;
}

// Asks KWin which output an application's window is on, where the DRM
// outputs alone leave a choice (display::match()): a script loaded once
// per ask reports the windows of the process back over D-Bus, and the
// answer goes to the outputs (Outputs::setWindows()). Without KWin it
// does nothing.
class WindowOutputs : public QObject
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.ogkm.gpuwatch.Outputs")

public:
    explicit WindowOutputs(display::Outputs &outputs, QObject *parent = nullptr);
    ~WindowOutputs() override;
    // The one for the outputs, made at the first call as a child of the
    // application: there is one D-Bus path for it.
    static WindowOutputs *of(display::Outputs &outputs);

    // Asks for the process's window, at most every kIntervalMs: a window
    // moves to another output rarely.
    void ask(int64_t pid);
    static constexpr qint64 kIntervalMs = 5000;

public slots:
    // From the KWin script: display::parseWindows()'s lines.
    Q_SCRIPTABLE void windowOutputs(const QString &report);

private:
    display::Outputs &m_outputs;
    bool m_available = false;
    QString m_scriptName;
    qint64 m_askedMs = 0;
    int64_t m_askedPid = 0;
};
