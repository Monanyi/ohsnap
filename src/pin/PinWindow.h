#pragma once

#include <QImage>
#include <QRect>
#include <QTimer>
#include <QWidget>

// A screenshot pinned on the desktop: a frameless topmost window showing one image.
// Geometry is handled in physical pixels through Win32, so at 100% zoom every image
// pixel lands on exactly one screen pixel, even with fractional DPI scaling.
class PinWindow : public QWidget
{
    Q_OBJECT

public:
    explicit PinWindow(const QImage &image);

    // logicalGeometry lets Qt create the window on the right monitor; the window then
    // moves onto the exact physical pixels starting at nativeTopLeft. An image bigger
    // than the monitor's work area starts zoomed out to fit it.
    void showAt(const QRect &logicalGeometry, const QPoint &nativeTopLeft);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    QRect nativeGeometry() const;
    void setNativeGeometry(const QRect &rect);
    void moveNative(const QPoint &topLeft);

    qreal currentZoom() const;
    qreal minimumZoom() const;
    // Limited so the window stays within a few screens' worth of pixels (see kMaxScreens).
    qreal maximumZoom() const;
    void zoomBy(int steps);
    void zoomAround(qreal zoom, const QPoint &nativeAnchor);
    void resetZoom();
    void adjustOpacity(int steps);
    QRectF hintRect() const;
    void showHint(const QString &text);

    void copyImage();
    void saveImage();

    QImage m_image;         // physical pixels, devicePixelRatio 1
    QImage m_thumbnail;     // area-filtered copy only when shrinking below 50%

    bool m_dragging = false;
    QPoint m_dragStartCursor;   // physical
    QPoint m_dragStartTopLeft;  // physical
    int m_wheelRemainder = 0;
    int m_opacityRemainder = 0;

    QString m_hint;
    QTimer m_hintTimer;
};
