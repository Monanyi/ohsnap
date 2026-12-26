#include "PinWindow.h"

#include "Appearance.h"
#include "ImageActions.h"
#include "settings/Settings.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <QtMath>

#include <windows.h>

namespace {

const QColor kActiveBorder(0x1e, 0x90, 0xff);
const QColor kInactiveBorder(0x80, 0x80, 0x80);
constexpr qreal kMaxZoom = 4.0;
constexpr int kMinSide = 30;            // physical px; a pin never shrinks below this
// Zooming in makes the window itself bigger, and Qt keeps a buffer as big as the whole
// window, parts beyond the screen included. So a pin
// covers at most this many screens' worth of pixels: a full-screen pin zooms to 200%,
// a quarter-screen one still to 400%. Without the limit, a full-screen pin at 400%
// took about 470 MB.
constexpr qreal kMaxScreens = 4.0;
constexpr int kMaxSide = 16384;         // physical px
constexpr int kHintMs = 1000;

qreal percentSetting(Setting setting)
{
    return Settings::instance().get(setting).toInt() / 100.0;
}

QPoint nativeCursorPos()
{
    POINT point = {};
    GetCursorPos(&point);
    return QPoint(point.x, point.y);
}

} // namespace

PinWindow::PinWindow(const QImage &image)
    : QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool)
    , m_image(image)
{
    m_image.setDevicePixelRatio(1.0);

    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    setWindowTitle(QStringLiteral("ohsnap pin"));

    m_hintTimer.setSingleShot(true);
    m_hintTimer.setInterval(kHintMs);
    connect(&m_hintTimer, &QTimer::timeout, this, [this] {
        const QRect dirty = hintRect().toAlignedRect();
        m_hint.clear();
        update(dirty);
    });
}

void PinWindow::showAt(const QRect &logicalGeometry, const QPoint &nativeTopLeft)
{
    setGeometry(logicalGeometry);
    show();

    // A pin normally covers its selection pixel for pixel. Images bigger than the
    // screen (long screenshots) are zoomed out to fit the work area and moved onto it.
    QRect target(nativeTopLeft, m_image.size());
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (GetMonitorInfoW(MonitorFromPoint(POINT{nativeTopLeft.x(), nativeTopLeft.y()}, MONITOR_DEFAULTTONEAREST),
                        &monitor)) {
        const QRect work(QPoint(monitor.rcWork.left, monitor.rcWork.top),
                         QPoint(monitor.rcWork.right - 1, monitor.rcWork.bottom - 1));
        if (target.width() > work.width() || target.height() > work.height()) {
            const qreal zoom = qMax(minimumZoom(), qMin(qreal(work.width()) / m_image.width(),
                                                        qreal(work.height()) / m_image.height()));
            target.setSize(QSize(qMax(1, qFloor(m_image.width() * zoom)), qMax(1, qFloor(m_image.height() * zoom))));
            // The minimum pin size can still leave a very thin, very long image taller
            // than the screen; it then starts at the top.
            target.moveLeft(target.width() >= work.width()
                                ? work.left()
                                : qBound(work.left(), target.left(), work.right() - target.width() + 1));
            target.moveTop(target.height() >= work.height()
                               ? work.top()
                               : qBound(work.top(), target.top(), work.bottom() - target.height() + 1));
            showHint(QStringLiteral("%1%").arg(qRound(zoom * 100)));
        }
    }
    setNativeGeometry(target);
    raise();
    if (!(windowFlags() & Qt::WindowDoesNotAcceptFocus))
        activateWindow();
}

QRect PinWindow::nativeGeometry() const
{
    RECT rect = {};
    if (!GetWindowRect(reinterpret_cast<HWND>(winId()), &rect))
        return QRect(pos() * devicePixelRatioF(), size() * devicePixelRatioF());
    return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
}

void PinWindow::setNativeGeometry(const QRect &rect)
{
    SetWindowPos(reinterpret_cast<HWND>(winId()), nullptr, rect.x(), rect.y(), rect.width(), rect.height(),
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

// Moving alone leaves the size to Windows, which rescales the window when it
// crosses onto a monitor with another DPI.
void PinWindow::moveNative(const QPoint &topLeft)
{
    SetWindowPos(reinterpret_cast<HWND>(winId()), nullptr, topLeft.x(), topLeft.y(), 0, 0,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
}

// Read back from the window rather than stored, so it stays right after Windows rescales it.
qreal PinWindow::currentZoom() const
{
    const QSize size = nativeGeometry().size();
    return m_image.width() >= m_image.height() ? qreal(size.width()) / m_image.width()
                                               : qreal(size.height()) / m_image.height();
}

qreal PinWindow::minimumZoom() const
{
    // Do not let a narrow strip force a 30,000-pixel-tall native window.
    const qreal shortest = qMin(m_image.width(), m_image.height());
    const qreal longest = qMax(m_image.width(), m_image.height());
    return qMin(1.0, qMin(kMinSide / shortest, 640.0 / longest));
}

qreal PinWindow::maximumZoom() const
{
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    qreal screenPixels = qreal(GetSystemMetrics(SM_CXSCREEN)) * GetSystemMetrics(SM_CYSCREEN);
    if (GetMonitorInfoW(MonitorFromWindow(reinterpret_cast<HWND>(winId()), MONITOR_DEFAULTTONEAREST), &monitor)) {
        screenPixels = qreal(monitor.rcMonitor.right - monitor.rcMonitor.left)
                       * (monitor.rcMonitor.bottom - monitor.rcMonitor.top);
    }
    const qreal byArea = qSqrt(kMaxScreens * screenPixels / (qreal(m_image.width()) * m_image.height()));
    const qreal bySide = qMin(qreal(kMaxSide) / m_image.width(), qreal(kMaxSide) / m_image.height());
    return qMax(minimumZoom(), qMin(kMaxZoom, qMin(byArea, bySide)));
}

void PinWindow::zoomBy(int steps)
{
    const qreal step = percentSetting(Setting::PinZoomStep);
    const qreal current = currentZoom();
    // Snap onto a grid through 100%, so zooming in and back out returns to exactly 100%.
    const qreal next = qBound(minimumZoom(), 1.0 + (qRound((current - 1.0) / step) + steps) * step, maximumZoom());
    if (qAbs(next - current) < 1e-6)
        return;
    zoomAround(next, nativeCursorPos());
}

// Keeps the image point under nativeAnchor where it is.
void PinWindow::zoomAround(qreal zoom, const QPoint &nativeAnchor)
{
    const QRect current = nativeGeometry();
    const qreal fx = qBound(0.0, qreal(nativeAnchor.x() - current.x()) / current.width(), 1.0);
    const qreal fy = qBound(0.0, qreal(nativeAnchor.y() - current.y()) / current.height(), 1.0);

    // Always from the original size, so rounding never accumulates.
    const QSize size(qMax(1, qRound(m_image.width() * zoom)), qMax(1, qRound(m_image.height() * zoom)));
    const QPoint topLeft(qRound(nativeAnchor.x() - fx * size.width()),
                         qRound(nativeAnchor.y() - fy * size.height()));
    setNativeGeometry(QRect(topLeft, size));
    showHint(QStringLiteral("%1%").arg(qRound(zoom * 100)));
}

// 100%, or as close as the size limit allows (very long screenshots).
void PinWindow::resetZoom()
{
    const qreal zoom = qMin(1.0, maximumZoom());
    const QSize size = zoom < 1.0 ? QSize(qMax(1, qFloor(m_image.width() * zoom)), qMax(1, qFloor(m_image.height() * zoom)))
                                  : m_image.size();
    setNativeGeometry(QRect(nativeGeometry().topLeft(), size));
    showHint(QStringLiteral("%1%").arg(qRound(zoom * 100)));
}

void PinWindow::adjustOpacity(int steps)
{
    const qreal step = percentSetting(Setting::PinOpacityStep);
    // A grid through 100%, as for zooming. The minimum keeps the pin findable.
    const qreal next = qBound(percentSetting(Setting::PinMinOpacity),
                              1.0 - (qRound((1.0 - windowOpacity()) / step) - steps) * step, 1.0);
    setWindowOpacity(next);
    showHint(tr("不透明度 %1%").arg(qRound(next * 100)));
}

QRectF PinWindow::hintRect() const
{
    if (m_hint.isEmpty())
        return {};
    const QFontMetricsF metrics(font());
    return QRectF(6, 6, metrics.horizontalAdvance(m_hint) + 12, metrics.height() + 6);
}

void PinWindow::showHint(const QString &text)
{
    const QRectF old = hintRect();
    m_hint = text;
    m_hintTimer.start();
    update(old.united(hintRect()).toAlignedRect());
}

void PinWindow::copyImage()
{
    showHint(ImageActions::copyToClipboard(m_image) ? tr("已复制") : tr("复制失败，请重试"));
}

void PinWindow::saveImage()
{
    ImageActions::saveWithDialog(m_image, this);
}

void PinWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);

    // Physical-pixel space: the image is drawn onto the window's real pixels.
    const QSize device = nativeGeometry().size();
    painter.save();
    painter.scale(1.0 / devicePixelRatioF(), 1.0 / devicePixelRatioF());
    // Draw directly into Qt's backing store. A second full-size scaled image
    // at 200% can cost more than 50 MiB by itself. Keep area filtering for
    // small thumbnails so fine text does not disappear between samples.
    if (device.width() * 2 < m_image.width() || device.height() * 2 < m_image.height()) {
        if (m_thumbnail.size() != device)
            m_thumbnail = m_image.scaled(device, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        painter.drawImage(QPoint(0, 0), m_thumbnail);
    } else {
        m_thumbnail = {};
        // Preserve pixel edges at exact multiples. Interpolate fractional
        // scales to avoid uneven character strokes.
        const bool exact = device.width() % m_image.width() == 0 && device.height() % m_image.height() == 0;
        painter.setRenderHint(QPainter::SmoothPixmapTransform, !exact);
        painter.drawImage(QRect(QPoint(), device), m_image);
    }

    // Without a border a pinned white area would vanish into a white page behind it.
    const QColor border = isActiveWindow() ? kActiveBorder : kInactiveBorder;
    const int bw = qMax(1, qRound(devicePixelRatioF()));
    const int w = device.width();
    const int h = device.height();
    painter.fillRect(QRect(0, 0, w, bw), border);
    painter.fillRect(QRect(0, h - bw, w, bw), border);
    painter.fillRect(QRect(0, bw, bw, h - 2 * bw), border);
    painter.fillRect(QRect(w - bw, bw, bw, h - 2 * bw), border);
    painter.restore();

    if (!m_hint.isEmpty()) {
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF box = hintRect();
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(27, 32, 50, 230));
        painter.drawRoundedRect(box, 6, 6);
        painter.setPen(Qt::white);
        painter.drawText(box, Qt::AlignCenter, m_hint);
    }
}

void PinWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    m_dragging = true;
    m_dragStartCursor = nativeCursorPos();
    m_dragStartTopLeft = nativeGeometry().topLeft();
    setCursor(Qt::SizeAllCursor);
}

void PinWindow::mouseMoveEvent(QMouseEvent *)
{
    if (m_dragging)
        moveNative(m_dragStartTopLeft + (nativeCursorPos() - m_dragStartCursor));
}

void PinWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    m_dragging = false;
    unsetCursor();
}

void PinWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && Settings::instance().get(Setting::PinCloseOnDoubleClick).toBool())
        close();
}

void PinWindow::wheelEvent(QWheelEvent *event)
{
    // Touchpads send many small deltas; act once per full notch (120).
    const bool opacity = event->modifiers() & Qt::ControlModifier;
    int &remainder = opacity ? m_opacityRemainder : m_wheelRemainder;
    remainder += event->angleDelta().y();
    const int steps = remainder / QWheelEvent::DefaultDeltasPerStep;
    if (steps == 0)
        return;
    remainder -= steps * QWheelEvent::DefaultDeltasPerStep;

    if (opacity)
        adjustOpacity(steps);
    else
        zoomBy(steps);
}

void PinWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape)
        close();
    else if (event->matches(QKeySequence::Copy))
        copyImage();
    else if (event->matches(QKeySequence::Save))
        saveImage();
    else
        QWidget::keyPressEvent(event);
}

void PinWindow::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    Appearance::styleMenu(&menu);
    QAction *copy = menu.addAction(Appearance::icon(Appearance::Symbol::Copy), tr("复制"));
    copy->setShortcut(QKeySequence::Copy);
    QAction *save = menu.addAction(Appearance::icon(Appearance::Symbol::Save), tr("另存为…"));
    save->setShortcut(QKeySequence::Save);
    menu.addSeparator();
    const qreal largest = qMin(1.0, maximumZoom());
    QAction *actualSize = menu.addAction(largest < 1.0 ? tr("放到最大（%1%）").arg(qRound(largest * 100))
                                                       : tr("原始大小"));
    actualSize->setEnabled(qAbs(currentZoom() - largest) > 0.005);
    QAction *opaque = menu.addAction(tr("取消透明"));
    opaque->setEnabled(windowOpacity() < 1.0);
    menu.addSeparator();
    QAction *closeAction = menu.addAction(tr("关闭"));
    closeAction->setShortcut(QKeySequence(Qt::Key_Escape));

    QAction *chosen = menu.exec(event->globalPos());
    if (chosen == copy)
        copyImage();
    else if (chosen == save)
        saveImage();
    else if (chosen == actualSize)
        resetZoom();
    else if (chosen == opaque)
        setWindowOpacity(1.0);
    else if (chosen == closeAction)
        close();
}

void PinWindow::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::ActivationChange)
        update();
}
