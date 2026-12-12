#pragma once

#include <QObject>
#include <QSettings>
#include <QVariant>

enum class Setting {
    CaptureHotkey,          // QKeySequence in portable text; empty = no hotkey
    SaveDir,                // empty = the Windows Pictures folder
    RememberSaveDir,        // a save moves SaveDir to the folder chosen
    ShowMagnifier,
    MaskOpacity,            // percent
    PinZoomStep,            // percent
    PinOpacityStep,         // percent
    PinMinOpacity,          // percent
    PinCloseOnDoubleClick,
};

// All user settings, stored in ohsnap.ini. Every change is written at once and
// announced through changed(), so the app applies it without a restart.
class Settings : public QObject
{
    Q_OBJECT

public:
    // ohsnap.ini next to the executable (portable, stays on the program's drive);
    // the per-user app data folder when that folder is not writable.
    static Settings &instance();

    explicit Settings(const QString &filePath);

    QString filePath() const { return m_store.fileName(); }

    QVariant get(Setting setting) const;
    void set(Setting setting, const QVariant &value);
    void resetToDefaults();

    // SaveDir with the empty default resolved to the Pictures folder.
    QString saveDir() const;

signals:
    void changed(Setting setting);

private:
    void migrateFromRegistry();

    QSettings m_store;
};
