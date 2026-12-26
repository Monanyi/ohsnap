#include "CaptureSession.h"

#include "ImageActions.h"
#include "capture/CaptureOverlay.h"
#include "pin/PinWindow.h"
#include "scroll/ScrollCapture.h"

#include <QCursor>
#include <QDebug>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPixmap>
#include <QPointer>
#include <QScreen>
#include <QTimer>

#include <utility>

namespace {
constexpr int kOverlayGoneMs = 150;
}

CaptureSession::CaptureSession(QObject *parent)
    : QObject(parent)
{
}

CaptureSession::~CaptureSession()
{
    closeOverlays();
}

void CaptureSession::start()
{
    // Grab every monitor before any overlay is shown, so no overlay ends up in a shot.
    struct Shot
    {
        QPointer<QScreen> screen;
        QImage image;
    };
    QList<Shot> shots;
    for (QScreen *screen : QGuiApplication::screens()) {
        const QPixmap pixmap = screen->grabWindow(0);
        if (pixmap.isNull()) {
            qWarning() << "Screen grab failed:" << screen->name();
            continue;
        }
        qInfo() << "Grabbed" << screen->name() << screen->geometry() << "->" << pixmap.size();
        shots.append({screen, pixmap.toImage()});
    }
    if (shots.isEmpty()) {
        finish();
        return;
    }

    QScreen *cursorScreen = QGuiApplication::screenAt(QCursor::pos());
    CaptureOverlay *focusOverlay = nullptr;
    for (Shot &shot : shots) {
        if (!shot.screen || shot.image.isNull())
            continue;
        auto *overlay = new CaptureOverlay(shot.screen, std::move(shot.image));
        connect(overlay, &CaptureOverlay::selectionStarted, this,
                [this, overlay] { onSelectionStarted(overlay); });
        connect(overlay, &CaptureOverlay::copyRequested, this, &CaptureSession::copyToClipboard);
        connect(overlay, &CaptureOverlay::saveRequested, this,
                [this, overlay](const QImage &image) { saveToFile(overlay, image); });
        connect(overlay, &CaptureOverlay::pinRequested, this, &CaptureSession::pinImage);
        connect(overlay, &CaptureOverlay::scrollRequested, this,
                [this, overlay, screen = shot.screen, geometry = shot.screen->geometry(),
                 ratio = shot.screen->devicePixelRatio()](const QRect &nativeRect, const QRect &logicalRect) {
                    if (!screen || geometry != screen->geometry() || ratio != screen->devicePixelRatio()) {
                        QMessageBox::warning(overlay, QStringLiteral("ohsnap"),
                                             tr("显示器已变化，请重新框选后再滚动截图。"));
                        return;
                    }
                    startScrollCapture(screen, nativeRect, logicalRect);
                });
        connect(overlay, &CaptureOverlay::cancelled, this, &CaptureSession::finish);
        m_overlays.append(overlay);
        if (!focusOverlay || shot.screen == cursorScreen)
            focusOverlay = overlay;
    }

    if (!focusOverlay) {
        finish();
        return;
    }
    for (CaptureOverlay *overlay : std::as_const(m_overlays))
        overlay->show();
    focusOverlay->raise();
    focusOverlay->activateWindow();
    focusOverlay->setFocus();
}

void CaptureSession::onSelectionStarted(CaptureOverlay *source)
{
    // Only one monitor holds a selection at a time.
    for (CaptureOverlay *overlay : std::as_const(m_overlays)) {
        if (overlay != source)
            overlay->clearSelection();
    }
}

void CaptureSession::copyToClipboard(const QImage &image)
{
    if (ImageActions::copyToClipboard(image)) {
        finish();
    } else {
        QMessageBox::warning(m_overlays.value(0), QStringLiteral("ohsnap"),
                             tr("无法写入剪贴板。已保留选区，请重试或另存为文件。"));
    }
}

void CaptureSession::saveToFile(CaptureOverlay *source, const QImage &image)
{
    // The dialog opens over the frozen screen. If it is cancelled or the file cannot
    // be written, the selection is still there to save again or copy instead.
    // (Opened after the overlay's event handler has returned.)
    if (m_saving)
        return;
    m_saving = true;
    QPointer<CaptureOverlay> overlay(source);
    QMetaObject::invokeMethod(this, [this, overlay, image] {
        const bool saved = overlay && ImageActions::saveWithDialog(image, overlay);
        m_saving = false;
        if (saved) {
            finish();
        } else if (overlay) {
            overlay->activateWindow();
            overlay->setFocus();
        }
    }, Qt::QueuedConnection);
}

void CaptureSession::pinImage(const QImage &image, const QRect &logicalGeometry, const QPoint &nativeTopLeft)
{
    if (image.isNull()) {
        QMessageBox::warning(m_overlays.value(0), QStringLiteral("ohsnap"), tr("无法生成贴图，请缩小选区后重试。"));
        return;
    }
    // Overlays go first: they are topmost too, and the new pin should take the focus.
    finish();
    auto *pin = new PinWindow(image);
    pin->showAt(logicalGeometry, nativeTopLeft);
}

void CaptureSession::startScrollCapture(QScreen *screen, const QRect &nativeRect, const QRect &logicalRect)
{
    closeOverlays();

    // Give the compositor a moment to take the frozen overlay off the screen before
    // the first frame is grabbed from it.
    QPointer<QScreen> target(screen);
    const QRect geometry = screen->geometry();
    const qreal ratio = screen->devicePixelRatio();
    QTimer::singleShot(kOverlayGoneMs, this, [this, target, nativeRect, logicalRect, geometry, ratio] {
        if (m_finished || !target || geometry != target->geometry() || ratio != target->devicePixelRatio()) {
            finish();
            return;
        }
        auto *capture = new ScrollCapture(target, nativeRect, logicalRect, this);
        connect(capture, &ScrollCapture::finished, this, &CaptureSession::finish);
        capture->start();
    });
}

void CaptureSession::closeOverlays()
{
    for (CaptureOverlay *overlay : std::as_const(m_overlays)) {
        overlay->hide();
        overlay->deleteLater();
    }
    m_overlays.clear();
}

void CaptureSession::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    closeOverlays();
    emit finished();
}
