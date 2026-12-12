#include "GlobalHotkey.h"

#include <QCoreApplication>
#include <QDebug>
#include <QKeySequence>

#include <windows.h>

namespace {

int g_nextHotkeyId = 1;
constexpr int kProbeId = 0xBFFF;   // the last id an application may use

QString tr(const char *text)
{
    return QCoreApplication::translate("GlobalHotkey", text);
}

} // namespace

std::optional<GlobalHotkey::Key> GlobalHotkey::fromKeySequence(const QKeySequence &sequence, QString *error)
{
    const auto fail = [error](const QString &message) -> std::optional<Key> {
        if (error)
            *error = message;
        return std::nullopt;
    };
    if (sequence.count() != 1)
        return fail(sequence.isEmpty() ? tr("没有设置快捷键") : tr("只能用一个组合键"));

    const QKeyCombination combination = sequence[0];
    const Qt::KeyboardModifiers modifiers = combination.keyboardModifiers();
    const int key = combination.key();

    Key result;
    if (modifiers & Qt::ControlModifier)
        result.modifiers |= MOD_CONTROL;
    if (modifiers & Qt::AltModifier)
        result.modifiers |= MOD_ALT;
    if (modifiers & Qt::ShiftModifier)
        result.modifiers |= MOD_SHIFT;
    if (modifiers & Qt::MetaModifier)
        result.modifiers |= MOD_WIN;

    bool worksAlone = false;   // keys that type nothing, so they may go without modifiers
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) {
        result.virtualKey = VK_F1 + (key - Qt::Key_F1);
        worksAlone = true;
    } else if ((key >= Qt::Key_A && key <= Qt::Key_Z) || (key >= Qt::Key_0 && key <= Qt::Key_9)) {
        result.virtualKey = unsigned(key);   // VK codes of letters and digits are their ASCII codes
    } else {
        switch (key) {
        case Qt::Key_Print: result.virtualKey = VK_SNAPSHOT; worksAlone = true; break;
        case Qt::Key_Pause: result.virtualKey = VK_PAUSE; worksAlone = true; break;
        case Qt::Key_ScrollLock: result.virtualKey = VK_SCROLL; worksAlone = true; break;
        case Qt::Key_Insert: result.virtualKey = VK_INSERT; break;
        case Qt::Key_Delete: result.virtualKey = VK_DELETE; break;
        case Qt::Key_Home: result.virtualKey = VK_HOME; break;
        case Qt::Key_End: result.virtualKey = VK_END; break;
        case Qt::Key_PageUp: result.virtualKey = VK_PRIOR; break;
        case Qt::Key_PageDown: result.virtualKey = VK_NEXT; break;
        case Qt::Key_Left: result.virtualKey = VK_LEFT; break;
        case Qt::Key_Right: result.virtualKey = VK_RIGHT; break;
        case Qt::Key_Up: result.virtualKey = VK_UP; break;
        case Qt::Key_Down: result.virtualKey = VK_DOWN; break;
        case Qt::Key_Space: result.virtualKey = VK_SPACE; break;
        case Qt::Key_Tab: result.virtualKey = VK_TAB; break;
        case Qt::Key_Return:
        case Qt::Key_Enter: result.virtualKey = VK_RETURN; break;
        case Qt::Key_Backspace: result.virtualKey = VK_BACK; break;
        case Qt::Key_Escape: result.virtualKey = VK_ESCAPE; break;
        default:
            // Punctuation sits on different keys per layout: ask the current one.
            if (key > 0x20 && key < 0x7f) {
                const SHORT scan = VkKeyScanW(wchar_t(key));
                if (scan != -1)
                    result.virtualKey = unsigned(scan & 0xff);
            }
            break;
        }
    }

    const QString text = sequence.toString(QKeySequence::NativeText);
    if (result.virtualKey == 0)
        return fail(tr("%1 不能用作全局快捷键").arg(text));
    if (result.modifiers == 0 && !worksAlone)
        return fail(tr("单独的 %1 不能用作全局快捷键，请加上 Ctrl、Alt、Shift 或 Win").arg(text));
    return result;
}

bool GlobalHotkey::isAvailable(const Key &key)
{
    if (!RegisterHotKey(nullptr, kProbeId, key.modifiers | MOD_NOREPEAT, key.virtualKey))
        return false;
    UnregisterHotKey(nullptr, kProbeId);
    return true;
}

GlobalHotkey::GlobalHotkey(const Key &key, QObject *parent)
    : QObject(parent)
    , m_id(g_nextHotkeyId++)
{
    m_registered = RegisterHotKey(nullptr, m_id, key.modifiers | MOD_NOREPEAT, key.virtualKey);
    if (!m_registered)
        qWarning() << "RegisterHotKey failed, error" << GetLastError();

    QCoreApplication::instance()->installNativeEventFilter(this);
}

GlobalHotkey::~GlobalHotkey()
{
    QCoreApplication::instance()->removeNativeEventFilter(this);
    unregister();
}

void GlobalHotkey::unregister()
{
    if (m_registered)
        UnregisterHotKey(nullptr, m_id);
    m_registered = false;
}

bool GlobalHotkey::nativeEventFilter(const QByteArray &eventType, void *message, qintptr *)
{
    if (!m_registered || (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG"))
        return false;

    const MSG *msg = static_cast<const MSG *>(message);
    if (msg->message == WM_HOTKEY && static_cast<int>(msg->wParam) == m_id) {
        emit activated();
        return true;
    }
    return false;
}
