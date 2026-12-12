#include "GlobalHotkey.h"
#include "settings/Autostart.h"
#include "settings/Settings.h"

#include <QKeySequence>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <windows.h>

class TestCore : public QObject
{
    Q_OBJECT

private slots:
    void hotkeyFromKeySequence_data();
    void hotkeyFromKeySequence();
    void hotkeyRejectsUnusableKeys_data();
    void hotkeyRejectsUnusableKeys();
    void hotkeyPunctuationFollowsLayout();
    void hotkeyAvailability();

    void settingsDefaults();
    void settingsSetAnnouncesChanges();
    void settingsPersistWithTheirTypes();
    void settingsResetToDefaults();
    void invalidPercentagesUseDefaults();
    void settingsSaveDirFallsBackToPictures();

    void autostartRoundTrip();
    void cleanupTestCase();

private:
    QTemporaryDir m_dir;
};

namespace {
const QString kTestEntry = QStringLiteral("ohsnap-test-entry");
const QString kTestCommand = QStringLiteral("\"C:\\ohsnap-test\\does-not-exist.exe\"");
}

void TestCore::hotkeyFromKeySequence_data()
{
    QTest::addColumn<QString>("sequence");
    QTest::addColumn<unsigned>("modifiers");
    QTest::addColumn<unsigned>("virtualKey");

    QTest::newRow("F1 alone") << "F1" << 0u << unsigned(VK_F1);
    QTest::newRow("Ctrl+Shift+A") << "Ctrl+Shift+A" << unsigned(MOD_CONTROL | MOD_SHIFT) << unsigned('A');
    QTest::newRow("Alt+F4") << "Alt+F4" << unsigned(MOD_ALT) << unsigned(VK_F4);
    QTest::newRow("Win+Shift+S") << "Meta+Shift+S" << unsigned(MOD_WIN | MOD_SHIFT) << unsigned('S');
    QTest::newRow("Ctrl+1") << "Ctrl+1" << unsigned(MOD_CONTROL) << unsigned('1');
    QTest::newRow("Ctrl+Home") << "Ctrl+Home" << unsigned(MOD_CONTROL) << unsigned(VK_HOME);
    QTest::newRow("PrintScreen alone") << "Print" << 0u << unsigned(VK_SNAPSHOT);
    QTest::newRow("F24 alone") << "F24" << 0u << unsigned(VK_F24);
}

void TestCore::hotkeyFromKeySequence()
{
    QFETCH(QString, sequence);
    QFETCH(unsigned, modifiers);
    QFETCH(unsigned, virtualKey);

    QString error;
    const auto key = GlobalHotkey::fromKeySequence(QKeySequence::fromString(sequence, QKeySequence::PortableText),
                                                   &error);
    QVERIFY2(key.has_value(), qPrintable(error));
    QCOMPARE(key->modifiers, modifiers);
    QCOMPARE(key->virtualKey, virtualKey);
}

void TestCore::hotkeyRejectsUnusableKeys_data()
{
    QTest::addColumn<QString>("sequence");
    QTest::newRow("empty") << "";
    QTest::newRow("a lone letter would stop it typing everywhere") << "A";
    QTest::newRow("space alone") << "Space";
    QTest::newRow("Esc alone") << "Esc";
    QTest::newRow("two combinations") << "Ctrl+A, Ctrl+B";
}

void TestCore::hotkeyRejectsUnusableKeys()
{
    QFETCH(QString, sequence);
    QString error;
    QVERIFY(!GlobalHotkey::fromKeySequence(QKeySequence::fromString(sequence, QKeySequence::PortableText), &error));
    QVERIFY(!error.isEmpty());
}

void TestCore::hotkeyPunctuationFollowsLayout()
{
    const auto key = GlobalHotkey::fromKeySequence(QKeySequence::fromString(QStringLiteral("Ctrl+[")));
    QVERIFY(key.has_value());
    QCOMPARE(key->modifiers, unsigned(MOD_CONTROL));
    QCOMPARE(key->virtualKey, unsigned(VkKeyScanW(L'[') & 0xff));
}

void TestCore::hotkeyAvailability()
{
    const GlobalHotkey::Key key{MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F24};
    QVERIFY2(GlobalHotkey::isAvailable(key), "Ctrl+Alt+Shift+F24 is expected to be free");
    {
        GlobalHotkey held(key);
        QVERIFY(held.isRegistered());
        QVERIFY(!GlobalHotkey::isAvailable(key));
    }
    QVERIFY(GlobalHotkey::isAvailable(key));
}

void TestCore::settingsDefaults()
{
    Settings settings(m_dir.filePath(QStringLiteral("defaults.ini")));
    QCOMPARE(settings.get(Setting::CaptureHotkey).toString(), QStringLiteral("F1"));
    QCOMPARE(settings.get(Setting::ShowMagnifier).toBool(), true);
    QCOMPARE(settings.get(Setting::MaskOpacity).toInt(), 43);
    QCOMPARE(settings.get(Setting::PinMinOpacity).toInt(), 15);
}

void TestCore::settingsSetAnnouncesChanges()
{
    Settings settings(m_dir.filePath(QStringLiteral("announce.ini")));
    QSignalSpy spy(&settings, &Settings::changed);

    settings.set(Setting::PinZoomStep, 25);
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).value<Setting>(), Setting::PinZoomStep);
    QCOMPARE(settings.get(Setting::PinZoomStep).toInt(), 25);

    settings.set(Setting::PinZoomStep, 25);
    QCOMPARE(spy.count(), 1);   // unchanged values are not announced
}

void TestCore::settingsPersistWithTheirTypes()
{
    const QString path = m_dir.filePath(QStringLiteral("persist.ini"));
    {
        Settings settings(path);
        settings.set(Setting::ShowMagnifier, false);
        settings.set(Setting::MaskOpacity, 60);
        settings.set(Setting::CaptureHotkey, QStringLiteral("Ctrl+Shift+A"));
    }
    const Settings reopened(path);
    QCOMPARE(reopened.get(Setting::ShowMagnifier).metaType(), QMetaType::fromType<bool>());
    QCOMPARE(reopened.get(Setting::ShowMagnifier).toBool(), false);
    QCOMPARE(reopened.get(Setting::MaskOpacity).metaType(), QMetaType::fromType<int>());
    QCOMPARE(reopened.get(Setting::MaskOpacity).toInt(), 60);
    QCOMPARE(reopened.get(Setting::CaptureHotkey).toString(), QStringLiteral("Ctrl+Shift+A"));
}

void TestCore::invalidPercentagesUseDefaults()
{
    const QString path = m_dir.filePath(QStringLiteral("broken.ini"));
    {
        QSettings file(path, QSettings::IniFormat);
        file.setValue(QStringLiteral("capture/maskOpacity"), 300);
        file.setValue(QStringLiteral("pin/zoomStep"), 0);
        file.setValue(QStringLiteral("pin/opacityStep"), QStringLiteral("bad"));
        file.setValue(QStringLiteral("pin/minOpacity"), -5);
    }
    Settings settings(path);
    QCOMPARE(settings.get(Setting::MaskOpacity).toInt(), 43);
    QCOMPARE(settings.get(Setting::PinZoomStep).toInt(), 10);
    QCOMPARE(settings.get(Setting::PinOpacityStep).toInt(), 10);
    QCOMPARE(settings.get(Setting::PinMinOpacity).toInt(), 15);
}

void TestCore::settingsResetToDefaults()
{
    Settings settings(m_dir.filePath(QStringLiteral("reset.ini")));
    settings.set(Setting::PinOpacityStep, 30);
    settings.set(Setting::CaptureHotkey, QString());
    settings.resetToDefaults();
    QCOMPARE(settings.get(Setting::PinOpacityStep).toInt(), 10);
    QCOMPARE(settings.get(Setting::CaptureHotkey).toString(), QStringLiteral("F1"));
}

void TestCore::settingsSaveDirFallsBackToPictures()
{
    Settings settings(m_dir.filePath(QStringLiteral("savedir.ini")));
    QCOMPARE(settings.saveDir(), QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    settings.set(Setting::SaveDir, QStringLiteral("D:/Shots"));
    QCOMPARE(settings.saveDir(), QStringLiteral("D:/Shots"));
}

// Uses its own Run entry, pointing at a file that does not exist, and removes it again.
void TestCore::autostartRoundTrip()
{
    QVERIFY(Autostart::setEnabled(kTestEntry, kTestCommand, false));
    QVERIFY(!Autostart::isEnabled(kTestEntry, kTestCommand));

    QVERIFY(Autostart::setEnabled(kTestEntry, kTestCommand, true));
    QVERIFY(Autostart::isEnabled(kTestEntry, kTestCommand));
    QVERIFY2(!Autostart::isEnabled(kTestEntry, QStringLiteral("\"C:\\elsewhere\\ohsnap.exe\"")),
             "an entry for another copy does not count");

    // What Task Manager writes when the entry is switched off in its Startup tab.
    const BYTE disabled[12] = {0x03};
    const std::wstring name = kTestEntry.toStdWString();
    QCOMPARE(RegSetKeyValueW(HKEY_CURRENT_USER,
                             L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run",
                             name.c_str(), REG_BINARY, disabled, sizeof(disabled)),
             LSTATUS(ERROR_SUCCESS));
    QVERIFY(!Autostart::isEnabled(kTestEntry, kTestCommand));

    QVERIFY(Autostart::setEnabled(kTestEntry, kTestCommand, true));
    QVERIFY2(Autostart::isEnabled(kTestEntry, kTestCommand), "enabling again clears Task Manager's switch");

    QVERIFY(Autostart::setEnabled(kTestEntry, kTestCommand, false));
    QVERIFY(!Autostart::isEnabled(kTestEntry, kTestCommand));
    QVERIFY2(Autostart::setEnabled(kTestEntry, kTestCommand, false), "disabling twice is fine");
}

void TestCore::cleanupTestCase()
{
    Autostart::setEnabled(kTestEntry, kTestCommand, false);
}

QTEST_MAIN(TestCore)
#include "test_core.moc"
