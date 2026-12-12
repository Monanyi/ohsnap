#include "settings/Autostart.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <string>

#include <windows.h>

namespace {

const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// Task Manager records "disabled" here without touching the Run entry.
const wchar_t kApprovedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
const QString kEntryName = QStringLiteral("ohsnap");

QString ownCommand()
{
    return QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
}

} // namespace

namespace Autostart {

bool isAvailable()
{
    return QFileInfo::exists(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("Qt6Core.dll")));
}

bool isEnabled()
{
    return isEnabled(kEntryName, ownCommand());
}

bool setEnabled(bool enabled)
{
    return setEnabled(kEntryName, ownCommand(), enabled);
}

bool isEnabled(const QString &entryName, const QString &command)
{
    const std::wstring name = entryName.toStdWString();

    wchar_t value[2048];
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, name.c_str(), RRF_RT_REG_SZ, nullptr, value, &size) != ERROR_SUCCESS)
        return false;
    // An entry for another copy of ohsnap does not start this one.
    if (QString::fromWCharArray(value).compare(command, Qt::CaseInsensitive) != 0)
        return false;

    BYTE approved[16];
    DWORD approvedSize = sizeof(approved);
    if (RegGetValueW(HKEY_CURRENT_USER, kApprovedKey, name.c_str(), RRF_RT_REG_BINARY, nullptr, approved,
                     &approvedSize) == ERROR_SUCCESS
        && approvedSize > 0 && (approved[0] & 1)) {
        return false; // odd first byte: switched off in Task Manager
    }
    return true;
}

bool setEnabled(const QString &entryName, const QString &command, bool enabled)
{
    const std::wstring name = entryName.toStdWString();
    // Clearing Task Manager's record makes a fresh entry count as enabled.
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kApprovedKey, name.c_str());

    if (!enabled) {
        const LSTATUS status = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, name.c_str());
        return status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;
    }
    const std::wstring value = command.toStdWString();
    return RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, name.c_str(), REG_SZ, value.c_str(),
                           DWORD((value.size() + 1) * sizeof(wchar_t)))
        == ERROR_SUCCESS;
}

} // namespace Autostart
