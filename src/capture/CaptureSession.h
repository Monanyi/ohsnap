#pragma once

#include <QList>
#include <QObject>

class CaptureOverlay;
class QImage;
class QPoint;
class QRect;
class QScreen;

// One screenshot, from the hotkey press to copy/save/cancel.
// Freezes every monitor first, then shows one overlay per monitor.
class CaptureSession : public QObject
{
    Q_OBJECT

public:
    explicit CaptureSession(QObject *parent = nullptr);
    ~CaptureSession() override;

    void start();

signals:
    void finished();

private:
    void onSelectionStarted(CaptureOverlay *source);
    void copyToClipboard(const QImage &image);
    void saveToFile(CaptureOverlay *source, const QImage &image);
    void pinImage(const QImage &image, const QRect &logicalGeometry, const QPoint &nativeTopLeft);
    // The overlays go away and the session lives on until the scrolling capture ends.
    void startScrollCapture(QScreen *screen, const QRect &nativeRect, const QRect &logicalRect);
    void closeOverlays();
    void finish();

    QList<CaptureOverlay *> m_overlays;
    bool m_finished = false;
    bool m_saving = false;      // the save dialog is open
};
