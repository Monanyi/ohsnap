#pragma once

#include "settings/Settings.h"

#include <QDialog>

#include <functional>
#include <vector>

class QCheckBox;
class QFormLayout;
class QKeySequenceEdit;
class QLabel;
class QSpinBox;

// The settings window. Every control writes its setting as soon as it changes;
// there is nothing to confirm.
class SettingsDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget *parent = nullptr);
    ~SettingsDialog() override;

signals:
    // True while the hotkey editor has the focus. Global hotkeys must pause then,
    // or pressing the current hotkey would start a capture instead of being recorded.
    void hotkeyRecording(bool recording);

private:
    enum class Status { Neutral, Ok, Error };

    QWidget *createGeneralPage();
    QWidget *createHotkeyPage();
    QWidget *createCapturePage();
    QWidget *createPinPage();

    QCheckBox *addCheckBox(QFormLayout *form, const QString &text, Setting setting);
    QSpinBox *addPercentBox(QFormLayout *form, const QString &label, Setting setting, int minimum, int maximum);

    void applyRecordedHotkey();
    void showHotkeyStatus(const QString &text, Status status);
    void resetAll();
    void reload();

    // Each one puts a control back in line with the stored settings.
    std::vector<std::function<void()>> m_reloaders;
    QMetaObject::Connection m_focusConnection;
    QKeySequenceEdit *m_hotkeyEdit = nullptr;
    QLabel *m_hotkeyStatus = nullptr;
};
