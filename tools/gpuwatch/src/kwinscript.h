// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

class QObject;

// KWin scripts over D-Bus (org.kde.KWin /Scripting), for what xdg-shell
// gives a Wayland client no way to ask for.
namespace KWinScript {

// Whether KWin's scripting service is on the session bus.
bool isAvailable();

// Loads the script text under the name, replacing a script of that name,
// and runs it. KWin reads the file after run() returns, so its temporary
// file lives on as a child of owner for a while. False if KWin refused it.
bool load(const QString &name, const QString &text, QObject *owner);

// Stops and removes the script of the name, if one is loaded.
void unload(const QString &name);

} // namespace KWinScript
