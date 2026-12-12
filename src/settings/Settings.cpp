#include "settings/Settings.h"

#include <QCoreApplication>
#include <QDir>
#include <QStandardPaths>
#include <QTemporaryFile>

namespace {

struct Entry
{
    Setting setting;
    const char *key;
    QVariant defaultValue;
    int minimum = 0;
    int maximum = 0;
};

const Entry kEntries[] = {
    {Setting::CaptureHotkey, "hotkeys/capture", QStringLiteral("F1")},
    {Setting::SaveDir, "capture/saveDir", QString()},
    {Setting::RememberSaveDir, "capture/rememberSaveDir", true},
    {Setting::ShowMagnifier, "capture/showMagnifier", true},
    {Setting::MaskOpacity, "capture/maskOpacity", 43, 0, 90},
    {Setting::PinZoomStep, "pin/zoomStep", 10, 1, 50},
    {Setting::PinOpacityStep, "pin/opacityStep", 10, 1, 50},
    {Setting::PinMinOpacity, "pin/minOpacity", 15, 5, 90},
    {Setting::PinCloseOnDoubleClick, "pin/closeOnDoubleClick", true},
};

const Entry &entry(Setting setting)
{
    for (const Entry &e : kEntries) {
        if (e.setting == setting)
            return e;
    }
    Q_UNREACHABLE();
}

QString defaultFilePath()
{
    const QString appDir = QCoreApplication::applicationDirPath();
    QTemporaryFile probe(QDir(appDir).filePath(QStringLiteral("ohsnap-XXXXXX.tmp")));
    if (probe.open())
        return QDir(appDir).filePath(QStringLiteral("ohsnap.ini"));

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(dataDir);
    return QDir(dataDir).filePath(QStringLiteral("ohsnap.ini"));
}

} // namespace

Settings &Settings::instance()
{
    static Settings settings(defaultFilePath());
    // Only the app's own file takes over the old registry values.
    static const bool migrated = (settings.migrateFromRegistry(), true);
    Q_UNUSED(migrated);
    return settings;
}

Settings::Settings(const QString &filePath)
    : m_store(filePath, QSettings::IniFormat)
{
}

QVariant Settings::get(Setting setting) const
{
    const Entry &e = entry(setting);
    QVariant value = m_store.value(QLatin1String(e.key), e.defaultValue);
    // INI stores everything as text; hand back the type of the default.
    if (!value.convert(e.defaultValue.metaType()))
        return e.defaultValue;
    if (e.maximum && (value.toInt() < e.minimum || value.toInt() > e.maximum))
        return e.defaultValue;
    return value;
}

void Settings::set(Setting setting, const QVariant &value)
{
    if (get(setting) == value)
        return;
    m_store.setValue(QLatin1String(entry(setting).key), value);
    m_store.sync();
    emit changed(setting);
}

void Settings::resetToDefaults()
{
    for (const Entry &e : kEntries)
        set(e.setting, e.defaultValue);
}

QString Settings::saveDir() const
{
    const QString dir = get(Setting::SaveDir).toString();
    return dir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : dir;
}

// Only migrate our own value, and only after the INI file has been written.
void Settings::migrateFromRegistry()
{
    const QLatin1String dirKey(entry(Setting::SaveDir).key);
    if (m_store.contains(dirKey))
        return;
    QSettings legacy(QStringLiteral("HKEY_CURRENT_USER\\Software\\ohsnap\\ohsnap"), QSettings::NativeFormat);
    const QString oldKey = QStringLiteral("capture/lastSaveDir");
    const QString lastSaveDir = legacy.value(oldKey).toString();
    if (lastSaveDir.isEmpty())
        return;
    m_store.setValue(dirKey, lastSaveDir);
    m_store.sync();
    if (m_store.status() == QSettings::NoError)
        legacy.remove(oldKey);
}
