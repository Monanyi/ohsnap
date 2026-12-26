#pragma once

#include <QImage>
#include <QRect>
#include <QRegion>
#include <QWidget>

class QScreen;

// Full-screen window covering one monitor. It shows the frozen screenshot of that
// monitor and lets the user pick a region. Selection math is done in the
// screenshot's physical pixels, so fractional DPI scaling (125%, 150%, ...) still
// allows pixel-exact selections.
class CaptureOverlay : public QWidget
{
    Q_OBJECT

public:
    CaptureOverlay(QScreen *screen, QImage shot, QWidget *parent = nullptr);

    void clearSelection();

signals:
    void selectionStarted();
    void copyRequested(const QImage &image);
    void saveRequested(const QImage &image);
    // logicalGeometry: where the selection is on the desktop, in Qt coordinates;
    // nativeTopLeft: the physical pixel of its top-left corner.
    void pinRequested(const QImage &image, const QRect &logicalGeometry, const QPoint &nativeTopLeft);
    // Start a scrolling capture of the selection: nativeRect in physical pixels,
    // logicalRect the same area in Qt coordinates.
    void scrollRequested(const QRect &nativeRect, const QRect &logicalRect);
    void cancelled();

protected:
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    enum class State { Idle, Creating, Selected, Adjusting };
    enum class Handle { None, Move, TopLeft, Top, TopRight, Right, BottomRight, Bottom, BottomLeft, Left };

    QPoint toPixel(const QPointF &logical) const;
    QRectF toLogical(const QRect &pixels) const;

    Handle handleAt(const QPointF &logical) const;
    void updateCursor(const QPointF &logical);
    void updateDrag(const QPointF &pos);
    void applyAdjustment(const QPoint &pixel);
    void moveSelectionBy(const QPoint &delta);

    QString sizeLabelText() const;
    QRectF sizeLabelRect() const;
    QRectF magnifierRect() const;
    bool magnifierVisible() const;
    QRegion decorationRegion() const;
    void refresh();

    void paintSelectionChrome(QPainter &painter);
    void paintSizeLabel(QPainter &painter);
    void paintMagnifier(QPainter &painter);

    void createToolbar();
    void showToolbar();

    void requestCopy();
    void requestSave();
    void requestPin();
    void requestScroll();
    QImage selectedImage() const;
    QRect nativeSelection() const;
    QRect logicalSelection() const;

    QImage m_shot;          // physical pixels, devicePixelRatio 1
    qreal m_scale = 1.0;    // physical pixels per logical pixel
    bool m_showMagnifier = true;
    QColor m_maskColor;

    State m_state = State::Idle;
    QRect m_selection;      // physical pixels; invalid when nothing is selected
    QRect m_selectionAtPress;
    Handle m_activeHandle = Handle::None;
    QPoint m_pressPixel;
    QPointF m_pressLogical;
    bool m_dragged = false;

    QPointF m_cursor;       // logical
    bool m_cursorInside = false;
    QRegion m_lastDecoration;
    QRect m_lastSelectionArea;

    QWidget *m_toolbar = nullptr;
};
