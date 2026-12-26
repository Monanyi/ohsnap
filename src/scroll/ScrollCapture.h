#pragma once

#include "scroll/ScreenGrabber.h"
#include "scroll/StitchQueue.h"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <QTimer>

#include <memory>

class GlobalHotkey;
class QLabel;
class QScreen;
class QToolButton;
class QWidget;

// A scrolling capture: watches a screen region while the user scrolls the content
// under it, up or down, and stitches what scrolls past into one tall image.
//
// The region gets a frame around its outside; the inside stays free, so the page
// below still takes the wheel, clicks and keys. A panel next to the region shows the
// stitched result and the buttons to finish. Esc cancels from anywhere.
class ScrollCapture : public QObject
{
    Q_OBJECT

public:
    // nativeRect: the region in physical screen pixels; logicalRect: the same area in
    // Qt coordinates, to place the windows on the right monitor.
    ScrollCapture(QScreen *screen, const QRect &nativeRect, const QRect &logicalRect, QObject *parent = nullptr);
    ~ScrollCapture() override;

    void start();

signals:
    void finished();

private:
    friend class TestWidgets;
    friend class ProbeUi;
    enum class Finish { Copy, Save, Pin, Cancel };

    void createFrame();
    void createPanel();
    // Next to the region if there is room on its monitor; otherwise inside it, kept
    // out of the captures.
    void placePanel();

    // A frame of the region, timing the grab for the polling intervals.
    QImage grab();
    // Runs often and cheaply; grabs when the current polling interval has passed.
    void tick();
    void poll();
    void acceptFrame(const QImage &frame);
    void flushFrames();
    void submit(const QImage &frame, const QImage &bridge = {});
    void applyUpdate(const StitchQueue::Update &update);
    void stopForScreenChange();
    void updatePreview();
    void showStatus(const QString &text, bool warning = false);
    void showSize();
    // Esc cancels from anywhere, except while a dialog of ours needs the key.
    void setEscapeEnabled(bool enabled);
    void finishWith(Finish how);
    void finishExport(const QImage &image);
    void resumeCapture(const QString &message, bool warning);
    // Saves, or goes on capturing if the dialog is cancelled or the file not written.
    void saveOrResume(const QImage &image);
    void closeWindows();

    QPointer<QScreen> m_screen;
    QRect m_nativeRect;
    QRect m_logicalRect;

    ScreenGrabber m_grabber;
    StitchQueue m_queue;
    StitchQueue::Update m_latest;
    QTimer m_tickTimer;
    QTimer m_lostNotice;
    QElapsedTimer m_sinceGrab;
    QElapsedTimer m_sinceMovement;
    QElapsedTimer m_sincePlaced;    // since a frame last found its place
    QElapsedTimer m_sinceBigStep;   // since a big step or a lost frame: grab fast for a moment
    QImage m_candidate;
    QImage m_bridge;
    int m_samples = 0;
    QElapsedTimer m_burst;
    qreal m_grabMs = 0;     // how long a grab of the region takes, smoothed
    int m_interval = 0;     // the polling interval in use, in ms
    QImage m_lastPushed;
    bool m_lost = false;        // the last frame pushed could not be placed
    bool m_full = false;        // sealed at the size limit or when the monitor changed
    bool m_finishing = false;
    bool m_gapKnown = false;
    Finish m_finish = Finish::Cancel;
    bool m_paused = false;
    bool m_resuming = false;
    bool m_grabFailed = false;

    std::unique_ptr<QWidget> m_frame;
    std::unique_ptr<QWidget> m_panel;
    QLabel *m_preview = nullptr;
    QLabel *m_dimensions = nullptr;
    QToolButton *m_pause = nullptr;
    QList<QToolButton *> m_actions;
    QLabel *m_status = nullptr;
    GlobalHotkey *m_escape = nullptr;
};
