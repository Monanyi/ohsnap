#pragma once

#include <QString>

// Start with Windows through HKCU\...\CurrentVersion\Run, the same entry Task
// Manager's Startup tab lists and can switch off.
namespace Autostart {

// False for a development build: without the Qt DLLs beside it, the executable
// cannot start on its own at sign-in.
bool isAvailable();

bool isEnabled();
bool setEnabled(bool enabled);

// The same, for any Run entry; tests use their own entry name and command.
bool isEnabled(const QString &entryName, const QString &command);
bool setEnabled(const QString &entryName, const QString &command, bool enabled);

} // namespace Autostart
