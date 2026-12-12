#pragma once

#include <QObject>
#include <QPointer>

#include <memory>

class CaptureSession;
class GlobalHotkey;
class QAction;
class QMenu;
class QSystemTrayIcon;
class SettingsDialog;

// Lives for the whole process: tray icon, global hotkeys, and the active capture.
class App : public QObject
{
    Q_OBJECT

public:
    explicit App(QObject *parent = nullptr);
    ~App() override;

    void startCapture();
    void showSettings();

private:
    void setupTray();
    // (Re)registers the capture hotkey from the settings, unless hotkeys are paused.
    void applyCaptureHotkey();
    void setHotkeysPaused(bool paused);

    QSystemTrayIcon *m_tray = nullptr;
    std::unique_ptr<QMenu> m_trayMenu;
    QAction *m_captureAction = nullptr;
    GlobalHotkey *m_captureHotkey = nullptr;
    bool m_hotkeysPaused = false;
    QString m_warnedHotkey;     // the taken hotkey the user was last told about
    QPointer<CaptureSession> m_session;
    QPointer<SettingsDialog> m_settingsDialog;
};
