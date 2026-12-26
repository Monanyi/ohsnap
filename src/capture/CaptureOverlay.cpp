#include "CaptureOverlay.h"

#include "Appearance.h"
#include "scroll/Stitcher.h"
#include "settings/Settings.h"

#include <QCursor>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QToolButton>
#include <QToolTip>
#include <QWindow>
#include <QtMath>

#include <utility>
#include <windows.h>

namespace {

const QColor kAccent("#5187ff");
constexpr qreal kDragThreshold = 4.0;   // logical px before a press counts as a drag
constexpr qreal kHandleHit = 6.0;       // logical px
constexpr qreal kHandleSize = 6.0;      // logical px
constexpr int kMagCells = 15;           // odd, so there is a center pixel
constexpr int kMagZoom = 8;             // logical px per magnified pixel
constexpr qreal kMagInfoHeight = 48.0;
constexpr qreal kCursorOffset = 18.0;
constexpr int kToolbarGap = 10;

QRect rectFromPoints(const QPoint &a, const QPoint &b)
{
    return QRect(QPoint(qMin(a.x(), b.x()), qMin(a.y(), b.y())),
                 QPoint(qMax(a.x(), b.x()), qMax(a.y(), b.y())));
}

QRect keepInside(QRect rect, const QRect &bounds)
{
    if (rect.left() < bounds.left())
        rect.moveLeft(bounds.left());
    if (rect.top() < bounds.top())
        rect.moveTop(bounds.top());
    if (rect.right() > bounds.right())
        rect.moveRight(bounds.right());
    if (rect.bottom() > bounds.bottom())
        rect.moveBottom(bounds.bottom());
    return rect;
}

} // namespace

CaptureOverlay::CaptureOverlay(QScreen *screen, QImage shot, QWidget *parent)
    : QWidget(parent, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
                          | Qt::NoDropShadowWindowHint)
    , m_shot(std::move(shot))
{
    m_shot.setDevicePixelRatio(1.0);
    const QRect geometry = screen->geometry();
    // Logical screen dimensions are rounded at fractional DPI. Windows mouse
    // positions come from native pixels divided by the actual monitor scale.
    m_scale = screen->devicePixelRatio();

    const Settings &settings = Settings::instance();
    m_showMagnifier = settings.get(Setting::ShowMagnifier).toBool();
    m_maskColor = QColor(0, 0, 0, qRound(settings.get(Setting::MaskOpacity).toInt() * 255 / 100.0));

    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);

    // Bind the native window to its monitor before showing, so it picks up that monitor's DPI.
    winId();
    windowHandle()->setScreen(screen);
    setGeometry(geometry);

    createToolbar();
}

void CaptureOverlay::createToolbar()
{
    m_toolbar = new QWidget(this);
    m_toolbar->setObjectName(QStringLiteral("toolbar"));
    m_toolbar->setAttribute(Qt::WA_StyledBackground);
    m_toolbar->setCursor(Qt::ArrowCursor);
    m_toolbar->setStyleSheet(Appearance::panelStyle());
    auto *layout = new QHBoxLayout(m_toolbar);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(3);

    using Appearance::Symbol;
    const auto addButton = [&](Symbol symbol, const QString &text, const QString &tip, auto slot) {
        auto *button = new QToolButton(m_toolbar);
        button->setIcon(Appearance::icon(symbol, QColor("#f2f4ff")));
        button->setIconSize(QSize(17, 17));
        button->setText(text);
        button->setToolTip(tip);
        button->setAccessibleName(text);
        if (symbol == Symbol::Copy)
            button->setObjectName(QStringLiteral("primary"));
        if (symbol == Symbol::Close)
            button->setObjectName(QStringLiteral("cancel"));
        else if (width() >= 430)
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QToolButton::clicked, this, slot);
        layout->addWidget(button);
    };
    addButton(Symbol::Scroll, tr("滚动截图"), tr("滚动截图  Ctrl+L"), &CaptureOverlay::requestScroll);
    addButton(Symbol::Pin, tr("贴图"), tr("贴图到桌面  Ctrl+T"), &CaptureOverlay::requestPin);
    addButton(Symbol::Save, tr("保存"), tr("保存到文件  Ctrl+S"), &CaptureOverlay::requestSave);
    auto *divider = new QWidget;
    divider->setFixedSize(1, 18);
    divider->setStyleSheet(QStringLiteral("background: #434b62;"));
    layout->addWidget(divider);
    addButton(Symbol::Close, tr("取消"), tr("退出截图  Esc"), &CaptureOverlay::cancelled);
    addButton(Symbol::Copy, tr("复制"), tr("复制到剪贴板  Enter / Ctrl+C"), &CaptureOverlay::requestCopy);

    m_toolbar->hide();
}

void CaptureOverlay::clearSelection()
{
    m_selection = QRect();
    m_state = State::Idle;
    m_activeHandle = Handle::None;
    m_dragged = false;
    m_toolbar->hide();
    setCursor(Qt::CrossCursor);
    refresh();
}

QPoint CaptureOverlay::toPixel(const QPointF &logical) const
{
    const int x = qBound(0, qRound(logical.x() * m_scale), m_shot.width() - 1);
    const int y = qBound(0, qRound(logical.y() * m_scale), m_shot.height() - 1);
    return QPoint(x, y);
}

QRectF CaptureOverlay::toLogical(const QRect &pixels) const
{
    return QRectF(pixels.x() / m_scale, pixels.y() / m_scale,
                  pixels.width() / m_scale, pixels.height() / m_scale);
}

CaptureOverlay::Handle CaptureOverlay::handleAt(const QPointF &p) const
{
    if (!m_selection.isValid())
        return Handle::None;

    const QRectF r = toLogical(m_selection);
    const bool nearLeft = qAbs(p.x() - r.left()) <= kHandleHit;
    const bool nearRight = qAbs(p.x() - r.right()) <= kHandleHit;
    const bool nearTop = qAbs(p.y() - r.top()) <= kHandleHit;
    const bool nearBottom = qAbs(p.y() - r.bottom()) <= kHandleHit;
    const bool withinX = p.x() >= r.left() - kHandleHit && p.x() <= r.right() + kHandleHit;
    const bool withinY = p.y() >= r.top() - kHandleHit && p.y() <= r.bottom() + kHandleHit;

    if (nearTop && nearLeft)
        return Handle::TopLeft;
    if (nearTop && nearRight)
        return Handle::TopRight;
    if (nearBottom && nearLeft)
        return Handle::BottomLeft;
    if (nearBottom && nearRight)
        return Handle::BottomRight;
    if (nearTop && withinX)
        return Handle::Top;
    if (nearBottom && withinX)
        return Handle::Bottom;
    if (nearLeft && withinY)
        return Handle::Left;
    if (nearRight && withinY)
        return Handle::Right;
    if (r.contains(p))
        return Handle::Move;
    return Handle::None;
}

void CaptureOverlay::updateCursor(const QPointF &logical)
{
    Qt::CursorShape shape = Qt::CrossCursor;
    if (m_state == State::Selected) {
        switch (handleAt(logical)) {
        case Handle::TopLeft:
        case Handle::BottomRight:
            shape = Qt::SizeFDiagCursor;
            break;
        case Handle::TopRight:
        case Handle::BottomLeft:
            shape = Qt::SizeBDiagCursor;
            break;
        case Handle::Top:
        case Handle::Bottom:
            shape = Qt::SizeVerCursor;
            break;
        case Handle::Left:
        case Handle::Right:
            shape = Qt::SizeHorCursor;
            break;
        case Handle::Move:
            shape = Qt::SizeAllCursor;
            break;
        case Handle::None:
            break;
        }
    }
    if (cursor().shape() != shape)
        setCursor(shape);
}

void CaptureOverlay::applyAdjustment(const QPoint &pixel)
{
    const QPoint delta = pixel - m_pressPixel;
    const QRect bounds = m_shot.rect();

    if (m_activeHandle == Handle::Move) {
        m_selection = keepInside(m_selectionAtPress.translated(delta), bounds);
        return;
    }

    int left = m_selectionAtPress.left();
    int top = m_selectionAtPress.top();
    int right = m_selectionAtPress.right();
    int bottom = m_selectionAtPress.bottom();
    switch (m_activeHandle) {
    case Handle::TopLeft:
        left += delta.x();
        top += delta.y();
        break;
    case Handle::Top:
        top += delta.y();
        break;
    case Handle::TopRight:
        right += delta.x();
        top += delta.y();
        break;
    case Handle::Right:
        right += delta.x();
        break;
    case Handle::BottomRight:
        right += delta.x();
        bottom += delta.y();
        break;
    case Handle::Bottom:
        bottom += delta.y();
        break;
    case Handle::BottomLeft:
        left += delta.x();
        bottom += delta.y();
        break;
    case Handle::Left:
        left += delta.x();
        break;
    case Handle::None:
    case Handle::Move:
        break;
    }

    const auto clampX = [&](int x) { return qBound(bounds.left(), x, bounds.right()); };
    const auto clampY = [&](int y) { return qBound(bounds.top(), y, bounds.bottom()); };
    // rectFromPoints lets an edge be dragged past the opposite one.
    m_selection = rectFromPoints(QPoint(clampX(left), clampY(top)),
                                 QPoint(clampX(right), clampY(bottom)));
}

void CaptureOverlay::moveSelectionBy(const QPoint &delta)
{
    m_selection = keepInside(m_selection.translated(delta), m_shot.rect());
    showToolbar();
    refresh();
}

QString CaptureOverlay::sizeLabelText() const
{
    return QStringLiteral("%1 × %2").arg(m_selection.width()).arg(m_selection.height());
}

QRectF CaptureOverlay::sizeLabelRect() const
{
    const QRectF selection = toLogical(m_selection);
    const QFontMetricsF metrics(font());
    const QSizeF size(metrics.horizontalAdvance(sizeLabelText()) + 20, metrics.height() + 10);

    QPointF topLeft(selection.left(), selection.top() - size.height() - 8);
    if (topLeft.y() < 0)
        topLeft = selection.topLeft() + QPointF(4, 4);
    topLeft.setX(qBound(0.0, topLeft.x(), width() - size.width()));
    return QRectF(topLeft, size);
}

QRectF CaptureOverlay::magnifierRect() const
{
    const qreal side = kMagCells * kMagZoom;
    const QSizeF size(side, side + kMagInfoHeight);

    qreal x = m_cursor.x() + kCursorOffset;
    qreal y = m_cursor.y() + kCursorOffset;
    if (x + size.width() > width())
        x = m_cursor.x() - kCursorOffset - size.width();
    if (y + size.height() > height())
        y = m_cursor.y() - kCursorOffset - size.height();
    return QRectF(QPointF(x, y), size);
}

bool CaptureOverlay::magnifierVisible() const
{
    if (!m_showMagnifier || !m_cursorInside || m_state == State::Selected)
        return false;
    return !(m_state == State::Adjusting && m_activeHandle == Handle::Move);
}

QRegion CaptureOverlay::decorationRegion() const
{
    QRegion region;
    if (m_selection.isValid()) {
        const qreal margin = kHandleSize + 2;
        const QRectF box = toLogical(m_selection);
        region += box.adjusted(-margin, -margin, margin, margin).toAlignedRect();
        const QRectF inner = box.adjusted(margin, margin, -margin, -margin);
        if (inner.isValid())
            region -= inner.toAlignedRect();
        region += sizeLabelRect().adjusted(-1, -1, 1, 1).toAlignedRect();
    }
    if (magnifierVisible())
        region += magnifierRect().adjusted(-2, -2, 2, 2).toAlignedRect();
    return region;
}

// Pixels inside both selections stay unchanged. A one-pixel adjustment
// of a large region only needs its edges, labels and newly exposed area.
void CaptureOverlay::refresh()
{
    const QRegion now = decorationRegion();
    const QRect area = m_selection.isValid() ? toLogical(m_selection).toAlignedRect() : QRect();
    update(now + m_lastDecoration + (QRegion(area) ^ QRegion(m_lastSelectionArea)));
    m_lastDecoration = now;
    m_lastSelectionArea = area;
}

void CaptureOverlay::paintEvent(QPaintEvent *event)
{
    QPainter painter(this);

    // Physical-pixel space: one unit is one screenshot pixel.
    painter.save();
    painter.scale(1.0 / m_scale, 1.0 / m_scale);
    const QRectF exposed(event->rect());
    const QRect source = QRectF(exposed.topLeft() * m_scale, exposed.size() * m_scale)
                             .toAlignedRect()
                             .intersected(m_shot.rect());
    painter.drawImage(source, m_shot, source);
    paintSelectionChrome(painter);
    painter.restore();

    if (m_selection.isValid())
        paintSizeLabel(painter);
    if (magnifierVisible())
        paintMagnifier(painter);
}

void CaptureOverlay::paintSelectionChrome(QPainter &painter)
{
    const int w = m_shot.width();
    const int h = m_shot.height();
    if (!m_selection.isValid()) {
        painter.fillRect(QRect(0, 0, w, h), m_maskColor);
        return;
    }

    const QRect s = m_selection;
    painter.fillRect(QRect(0, 0, w, s.top()), m_maskColor);
    painter.fillRect(QRect(0, s.bottom() + 1, w, h - s.bottom() - 1), m_maskColor);
    painter.fillRect(QRect(0, s.top(), s.left(), s.height()), m_maskColor);
    painter.fillRect(QRect(s.right() + 1, s.top(), w - s.right() - 1, s.height()), m_maskColor);

    // The border sits just outside the selected pixels, so it never covers them.
    const int bw = qMax(1, qRound(m_scale));
    painter.fillRect(QRect(s.left() - bw, s.top() - bw, s.width() + 2 * bw, bw), kAccent);
    painter.fillRect(QRect(s.left() - bw, s.bottom() + 1, s.width() + 2 * bw, bw), kAccent);
    painter.fillRect(QRect(s.left() - bw, s.top(), bw, s.height()), kAccent);
    painter.fillRect(QRect(s.right() + 1, s.top(), bw, s.height()), kAccent);

    if (m_state != State::Selected && m_state != State::Adjusting)
        return;

    const QRectF line = QRectF(s).adjusted(-bw / 2.0, -bw / 2.0, bw / 2.0, bw / 2.0);
    const qreal xs[] = {line.left(), line.center().x(), line.right()};
    const qreal ys[] = {line.top(), line.center().y(), line.bottom()};
    const qreal size = kHandleSize * m_scale;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            if (i == 1 && j == 1)
                continue;
            const QRectF handle(xs[i] - size / 2, ys[j] - size / 2, size, size);
            painter.fillRect(handle.adjusted(-1, -1, 1, 1), Qt::white);
            painter.fillRect(handle, kAccent);
        }
    }
}

void CaptureOverlay::paintSizeLabel(QPainter &painter)
{
    const QRectF rect = sizeLabelRect();
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(27, 32, 50, 238));
    painter.drawRoundedRect(rect, 6, 6);
    painter.setPen(Qt::white);
    painter.drawText(rect, Qt::AlignCenter, sizeLabelText());
    painter.restore();
}

void CaptureOverlay::paintMagnifier(QPainter &painter)
{
    const QRectF box = magnifierRect();
    const qreal side = kMagCells * kMagZoom;
    const QRectF zoomRect(box.topLeft(), QSizeF(side, side));
    const QRectF infoRect(box.left(), box.top() + side, side, kMagInfoHeight);

    const QPoint center = toPixel(m_cursor);
    const int half = kMagCells / 2;
    const QImage cells = m_shot.copy(center.x() - half, center.y() - half, kMagCells, kMagCells);

    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(box, 9, 9);
    painter.setClipPath(clip, Qt::IntersectClip);
    painter.fillRect(zoomRect, Qt::black);
    painter.drawImage(zoomRect, cells);

    // Tinted cross through the center pixel.
    const QColor band(kAccent.red(), kAccent.green(), kAccent.blue(), 80);
    const qreal offset = half * kMagZoom;
    painter.fillRect(QRectF(zoomRect.left(), zoomRect.top() + offset, offset, kMagZoom), band);
    painter.fillRect(QRectF(zoomRect.left() + offset + kMagZoom, zoomRect.top() + offset,
                            offset, kMagZoom), band);
    painter.fillRect(QRectF(zoomRect.left() + offset, zoomRect.top(), kMagZoom, offset), band);
    painter.fillRect(QRectF(zoomRect.left() + offset, zoomRect.top() + offset + kMagZoom,
                            kMagZoom, offset), band);
    painter.setPen(QPen(Qt::white, 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(zoomRect.left() + offset, zoomRect.top() + offset, kMagZoom, kMagZoom));

    painter.fillRect(infoRect, QColor("#1b2032"));
    painter.setPen(QPen(QColor(255, 255, 255, 150), 1));
    painter.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 9, 9);

    const QColor color = m_shot.pixelColor(center);
    const qreal lineHeight = kMagInfoHeight / 2;
    const QRectF positionLine(infoRect.left() + 6, infoRect.top() + 1, side - 12, lineHeight);
    const QRectF colorLine(infoRect.left() + 6, infoRect.top() + lineHeight - 1, side - 12, lineHeight);
    painter.setPen(Qt::white);
    painter.drawText(positionLine, Qt::AlignVCenter | Qt::AlignLeft,
                     QStringLiteral("(%1, %2)").arg(center.x()).arg(center.y()));
    const QRectF swatch(colorLine.left(), colorLine.center().y() - 5, 10, 10);
    painter.fillRect(swatch, color);
    painter.drawText(colorLine.adjusted(16, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
                     color.name(QColor::HexRgb).toUpper());
    painter.restore();
}

void CaptureOverlay::showToolbar()
{
    if (!m_selection.isValid())
        return;

    m_toolbar->adjustSize();
    const QSize size = m_toolbar->size();
    const QRectF selection = toLogical(m_selection);

    // Below the selection's right end; above it when there is no room below, and then
    // above the size label too if the two would overlap; inside it as a last resort.
    const int x = qBound(0, qRound(selection.right()) - size.width(), qMax(0, width() - size.width()));
    int y = qRound(selection.bottom()) + kToolbarGap;
    if (y + size.height() > height()) {
        y = qRound(selection.top()) - kToolbarGap - size.height();
        const QRectF label = sizeLabelRect();
        if (QRectF(x, y, size.width(), size.height()).intersects(label))
            y = qFloor(label.top()) - kToolbarGap - size.height();
        if (y < 0)
            y = qRound(selection.bottom()) - kToolbarGap - size.height();
    }
    y = qBound(0, y, qMax(0, height() - size.height()));

    m_toolbar->move(x, y);
    m_toolbar->show();
    m_toolbar->raise();
}

QImage CaptureOverlay::selectedImage() const
{
    return m_selection == m_shot.rect() ? m_shot : m_shot.copy(m_selection);
}

void CaptureOverlay::requestCopy()
{
    if (m_selection.isValid())
        emit copyRequested(selectedImage());
}

void CaptureOverlay::requestSave()
{
    if (m_selection.isValid())
        emit saveRequested(selectedImage());
}

// The selection on the desktop in physical pixels. The overlay covers its monitor
// exactly, so its physical origin is the shot's pixel (0, 0).
QRect CaptureOverlay::nativeSelection() const
{
    RECT window = {};
    GetWindowRect(reinterpret_cast<HWND>(winId()), &window);
    return m_selection.translated(window.left, window.top);
}

QRect CaptureOverlay::logicalSelection() const
{
    return toLogical(m_selection).translated(geometry().topLeft()).toAlignedRect();
}

void CaptureOverlay::requestPin()
{
    if (m_selection.isValid())
        emit pinRequested(selectedImage(), logicalSelection(), nativeSelection().topLeft());
}

void CaptureOverlay::requestScroll()
{
    if (!m_selection.isValid())
        return;
    if (m_selection.width() < Stitcher::kMinChangedColumns || m_selection.height() < Stitcher::kMinChangedRows) {
        QToolTip::showText(mapToGlobal(toLogical(m_selection).center().toPoint()),
                           tr("选区太小，无法判断滚动距离。请扩大选区。"), this);
        return;
    }
    emit scrollRequested(nativeSelection(), logicalSelection());
}

void CaptureOverlay::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_cursor = mapFromGlobal(QCursor::pos());
    m_cursorInside = rect().contains(m_cursor.toPoint());
    refresh();
}

void CaptureOverlay::mousePressEvent(QMouseEvent *event)
{
    const QPointF pos = event->position();

    if (event->button() == Qt::RightButton) {
        // Right click steps back: first drop the selection, then leave capture.
        if (m_selection.isValid() || m_state == State::Creating)
            clearSelection();
        else
            emit cancelled();
        return;
    }
    if (event->button() != Qt::LeftButton)
        return;

    m_pressLogical = pos;
    m_pressPixel = toPixel(pos);
    m_dragged = false;
    m_selectionAtPress = m_selection;

    const Handle handle = m_state == State::Selected ? handleAt(pos) : Handle::None;
    if (handle != Handle::None) {
        m_state = State::Adjusting;
        m_activeHandle = handle;
    } else {
        // The previous selection stays until the press turns into a drag.
        m_state = State::Creating;
    }
    m_toolbar->hide();
    refresh();
}

void CaptureOverlay::updateDrag(const QPointF &pos)
{
    m_cursor = pos;
    m_cursorInside = true;

    if (m_state == State::Creating) {
        if (!m_dragged && (pos - m_pressLogical).manhattanLength() >= kDragThreshold) {
            m_dragged = true;
            emit selectionStarted();
        }
        if (m_dragged)
            m_selection = rectFromPoints(m_pressPixel, toPixel(pos));
    } else if (m_state == State::Adjusting) {
        applyAdjustment(toPixel(pos));
    } else {
        updateCursor(pos);
    }
}

void CaptureOverlay::mouseMoveEvent(QMouseEvent *event)
{
    updateDrag(event->position());
    if (m_state != State::Selected)
        refresh();
}

void CaptureOverlay::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;

    // Windows can coalesce the last move, or deliver no move at all on a fast drag.
    updateDrag(event->position());
    if (m_state == State::Creating) {
        if (!m_dragged) {
            // A plain click keeps the current selection, or takes the whole monitor.
            if (m_selectionAtPress.isValid()) {
                m_selection = m_selectionAtPress;
            } else {
                m_selection = m_shot.rect();
                emit selectionStarted();
            }
        }
        m_state = State::Selected;
    } else if (m_state == State::Adjusting) {
        m_state = State::Selected;
        m_activeHandle = Handle::None;
    } else {
        return;
    }

    showToolbar();
    updateCursor(event->position());
    refresh();
}

void CaptureOverlay::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && m_state == State::Selected
        && toLogical(m_selection).contains(event->position())) {
        requestCopy();
        return;
    }
    mousePressEvent(event);
}

void CaptureOverlay::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        emit cancelled();
        return;
    }
    if (event->matches(QKeySequence::Copy) || event->key() == Qt::Key_Return
        || event->key() == Qt::Key_Enter) {
        requestCopy();
        return;
    }
    if (event->matches(QKeySequence::Save)) {
        requestSave();
        return;
    }
    if (event->key() == Qt::Key_T && event->modifiers() == Qt::ControlModifier) {
        requestPin();
        return;
    }
    if (event->key() == Qt::Key_L && event->modifiers() == Qt::ControlModifier) {
        requestScroll();
        return;
    }

    if (m_state == State::Selected) {
        const int step = (event->modifiers() & Qt::ShiftModifier) ? 10 : 1;
        switch (event->key()) {
        case Qt::Key_Left:
            moveSelectionBy(QPoint(-step, 0));
            return;
        case Qt::Key_Right:
            moveSelectionBy(QPoint(step, 0));
            return;
        case Qt::Key_Up:
            moveSelectionBy(QPoint(0, -step));
            return;
        case Qt::Key_Down:
            moveSelectionBy(QPoint(0, step));
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

void CaptureOverlay::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    m_cursorInside = false;
    refresh();
}
