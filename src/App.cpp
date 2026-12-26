#include "App.h"

#include "Appearance.h"
#include "GlobalHotkey.h"
#include "capture/CaptureSession.h"
#include "settings/Settings.h"
#include "settings/SettingsDialog.h"

#include <QApplication>
#include <QDebug>
#include <QIcon>
#include <QKeySequence>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QTimer>

App::App(QObject *parent)
    : QObject(parent)
{
    QApplication::setWindowIcon(Appearance::logo());
    setupTray();

    applyCaptureHotkey();
    connect(&Settings::instance(), &Settings::changed, this, [this](Setting setting) {
        if (setting == Setting::CaptureHotkey)
            applyCaptureHotkey();
    });
}

App::~App() = default;

void App::setupTray()
{
    m_tray = new QSystemTrayIcon(QApplication::windowIcon(), this);
    m_tray->setToolTip(tr("ohsnap %1 截图").arg(QApplication::applicationVersion()));

    m_trayMenu = std::make_unique<QMenu>();
    Appearance::styleMenu(m_trayMenu.get());
    m_captureAction = m_trayMenu->addAction(Appearance::icon(Appearance::Symbol::Capture), tr("截图"));
    connect(m_captureAction, &QAction::triggered, this, [this] {
        // Let the menu fade out before the screen is frozen.
        QTimer::singleShot(200, this, &App::startCapture);
    });
    m_trayMenu->addAction(Appearance::icon(Appearance::Symbol::General), tr("设置…"), this, &App::showSettings);
    m_trayMenu->addSeparator();
    m_trayMenu->addAction(Appearance::icon(Appearance::Symbol::Close), tr("退出"), qApp, &QCoreApplication::quit);
    m_tray->setContextMenu(m_trayMenu.get());

    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger)
            startCapture();
    });

    m_tray->show();
}

void App::applyCaptureHotkey()
{
    delete m_captureHotkey;
    m_captureHotkey = nullptr;

    const QKeySequence sequence = QKeySequence::fromString(
        Settings::instance().get(Setting::CaptureHotkey).toString(), QKeySequence::PortableText);
    const QString text = sequence.toString(QKeySequence::NativeText);
    m_captureAction->setText(sequence.isEmpty() ? tr("截图") : tr("截图\t%1").arg(text));
    if (m_hotkeysPaused || sequence.isEmpty())
        return;

    QString error;
    const auto key = GlobalHotkey::fromKeySequence(sequence, &error);
    if (!key) {
        m_tray->showMessage(QStringLiteral("ohsnap"), error, QSystemTrayIcon::Warning, 6000);
        return;
    }
    m_captureHotkey = new GlobalHotkey(*key, this);
    connect(m_captureHotkey, &GlobalHotkey::activated, this, &App::startCapture);

    if (m_captureHotkey->isRegistered()) {
        m_warnedHotkey.clear();
    } else if (m_warnedHotkey != text) {
        m_warnedHotkey = text;
        m_tray->showMessage(QStringLiteral("ohsnap"),
                            tr("截图快捷键 %1 已被其他程序占用（比如 Snipaste）。"
                               "可以先点托盘图标截图，或在设置里换一个快捷键。").arg(text),
                            QSystemTrayIcon::Warning, 6000);
    }
}

void App::setHotkeysPaused(bool paused)
{
    if (m_hotkeysPaused == paused)
        return;
    m_hotkeysPaused = paused;
    applyCaptureHotkey();
}

void App::startCapture()
{
    if (m_session)
        return;

    m_session = new CaptureSession(this);
    connect(m_session, &CaptureSession::finished, m_session, &QObject::deleteLater);
    m_session->start();
}

void App::showSettings()
{
    if (!m_settingsDialog) {
        m_settingsDialog = new SettingsDialog;
        connect(m_settingsDialog, &SettingsDialog::hotkeyRecording, this, &App::setHotkeysPaused);
    }
    m_settingsDialog->show();
    m_settingsDialog->raise();
    m_settingsDialog->activateWindow();
}
