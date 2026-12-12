#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>

#include <optional>

class QKeySequence;

// System-wide hotkey backed by Win32 RegisterHotKey. WM_HOTKEY is posted to the
// GUI thread's message queue, so it is picked up through Qt's native event filter.
class GlobalHotkey : public QObject, public QAbstractNativeEventFilter
{
    Q_OBJECT

public:
    struct Key
    {
        unsigned modifiers = 0;     // MOD_ALT / MOD_CONTROL / MOD_SHIFT / MOD_WIN
        unsigned virtualKey = 0;    // VK_*
    };

    // The Win32 form of a one-combination sequence. Fails (with a message for the
    // user) on keys RegisterHotKey cannot take, and on plain keys such as a lone
    // letter, which would stop that key from typing anywhere.
    static std::optional<Key> fromKeySequence(const QKeySequence &sequence, QString *error = nullptr);

    // Whether RegisterHotKey would succeed now, i.e. no program (this one included)
    // holds the combination and Windows does not reserve it.
    static bool isAvailable(const Key &key);

    explicit GlobalHotkey(const Key &key, QObject *parent = nullptr);
    ~GlobalHotkey() override;

    bool isRegistered() const { return m_registered; }
    // Frees the key for other programs (and windows of this one) at once, for when
    // the object itself cannot be deleted right away.
    void unregister();

    bool nativeEventFilter(const QByteArray &eventType, void *message, qintptr *result) override;

signals:
    void activated();

private:
    int m_id;
    bool m_registered = false;
};
