#include "ScrollCapture.h"

#include "Appearance.h"
#include "GlobalHotkey.h"
#include "ImageActions.h"
#include "pin/PinWindow.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QLoggingCategory>
#include <QPainter>
#include <QScreen>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <QtMath>

#include <windows.h>

// Why a frame could not be placed ("没接上"), logged with --log. Every stitched frame
// and what came of it is debug output, off unless enabled, e.g. with
// QT_LOGGING_RULES="ohsnap.scroll.debug=true" together with --log.
Q_LOGGING_CATEGORY(lcScroll, "ohsnap.scroll", QtInfoMsg)

namespace {

const QColor kAccent("#5187ff");
// The region is looked at often while the user is doing something (any mouse, wheel or
// key input, the earliest sign that scrolling starts) or its content moves, and seldom
// otherwise, so a capture left open costs little.
constexpr int kTickMs = 16;
constexpr int kIdleTickMs = 40;
constexpr int kPollActiveMs = 32;
constexpr int kPollIdleMs = 500;
constexpr int kActiveHoldMs = 700;
// A grab costs about 4 ms plus 9 ms per million pixels (a whole 2560x1440 screen:
// 28 ms), nearly all of it Windows copying the screen. So for large regions the
// intervals stretch: grabbing takes at most a third of the time while the content
// scrolls. At rest, check for user input independently of the expensive screen
// reads, with a fallback poll at least once a second. The stitcher compares each frame with
// the last one stitched, so a longer interval loses nothing unless the content
// scrolls by nearly a whole region in between.
constexpr int kActiveCostFactor = 3;
constexpr int kIdleCostFactor = 40;
// Right after a big step, or when a frame could not be placed, the content is likely
// still moving fast (a fling on a touchpad, a fast spin of the wheel): grab back to
// back for a moment, so consecutive frames still overlap.
constexpr int kPollFastMs = 16;
constexpr int kFastHoldMs = 400;
constexpr qreal kFastCostFactor = 1.2;
constexpr int kBigStepDivisor = 4;      // a step of more than a quarter of the region is big
// Prefer a repeated frame after each change. A continuously animating page
// gets periodic samples too. Keep a midpoint for jumps during this wait.
constexpr int kSettlePollMs = 40;
constexpr int kMaxSamples = 4;
constexpr int kBurstMs = 150;
constexpr int kResumeMs = 300;          // after a cancelled save dialog
constexpr int kPanelGap = 8;            // logical px between the region and the panel
constexpr int kPreviewWidth = 244;

#ifndef WDA_EXCLUDEFROMCAPTURE
constexpr DWORD WDA_EXCLUDEFROMCAPTURE = 0x00000011;
#endif

HWND hwndOf(QWidget *widget)
{
    return reinterpret_cast<HWND>(widget->winId());
}

} // namespace

ScrollCapture::ScrollCapture(QScreen *screen, const QRect &nativeRect, const QRect &logicalRect, QObject *parent)
    : QObject(parent)
    , m_screen(screen)
    , m_nativeRect(nativeRect)
    , m_logicalRect(logicalRect)
    , m_grabber(nativeRect)
{
    m_tickTimer.setInterval(kTickMs);
    m_tickTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_tickTimer, &QTimer::timeout, this, &ScrollCapture::tick);
    // Transient hover effects can last a few frames. Continue matching at
    // full speed, but flag a gap only if it persists, even on a still page.
    m_lostNotice.setSingleShot(true);
    connect(&m_queue, &StitchQueue::updated, this, &ScrollCapture::applyUpdate);
    connect(&m_queue, &StitchQueue::exported, this, &ScrollCapture::finishExport);
    if (screen) {
        connect(screen, &QScreen::geometryChanged, this, &ScrollCapture::stopForScreenChange);
        connect(screen, &QScreen::logicalDotsPerInchChanged, this, &ScrollCapture::stopForScreenChange);
        connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen *removed) {
            if (!m_screen || removed == m_screen)
                stopForScreenChange();
        });
    }
    m_lostNotice.setInterval(600);
    connect(&m_lostNotice, &QTimer::timeout, this, [this] {
        if (m_lost && !m_finishing && !m_paused && !m_grabFailed)
            showStatus(tr("未接上，长图已保留。\n请滚回预览中的位置，再慢慢滚动。"), true);
    });
}

ScrollCapture::~ScrollCapture() = default;

void ScrollCapture::stopForScreenChange()
{
    if (!m_panel || m_full)
        return;
    // The native coordinates may now refer to an entirely different window.
    // Keep the existing capture available for export and stop screen reads.
    m_tickTimer.stop();
    m_lostNotice.stop();
    flushFrames();
    m_full = true;
    m_pause->setEnabled(false);
    if (m_frame)
        m_frame->hide();
    showStatus(tr("显示器已变化，采集已停止。可以导出已截取的部分。"), true);
}

void ScrollCapture::start()
{
    createFrame();
    createPanel();
    setEscapeEnabled(true);

    showStatus(tr("将鼠标移到蓝框内，向上或向下滚动。"));
    m_sinceGrab.start();
    m_sinceMovement.start();
    m_sincePlaced.start();
    poll();
    m_tickTimer.start();
}

void ScrollCapture::createFrame()
{
    // A ring just outside the region, cut out with a window region: the inside is not
    // part of the window at all, so it can neither cover the page nor take its input.
    m_frame = std::make_unique<QWidget>(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
                                                     | Qt::WindowDoesNotAcceptFocus | Qt::NoDropShadowWindowHint);
    m_frame->setAttribute(Qt::WA_ShowWithoutActivating);
    m_frame->setAutoFillBackground(true);
    QPalette palette = m_frame->palette();
    palette.setColor(QPalette::Window, kAccent);
    m_frame->setPalette(palette);

    const int border = qMax(2, qRound(2 * (m_screen ? m_screen->devicePixelRatio() : 1.0)));
    m_frame->winId();
    if (m_screen)
        m_frame->windowHandle()->setScreen(m_screen);
    m_frame->setGeometry(m_logicalRect.adjusted(-2, -2, 2, 2));
    m_frame->show();

    const QRect outer = m_nativeRect.adjusted(-border, -border, border, border);
    const HWND hwnd = hwndOf(m_frame.get());
    SetWindowPos(hwnd, HWND_TOPMOST, outer.x(), outer.y(), outer.width(), outer.height(), SWP_NOACTIVATE);
    HRGN ring = CreateRectRgn(0, 0, outer.width(), outer.height());
    HRGN inside = CreateRectRgn(border, border, outer.width() - border, outer.height() - border);
    CombineRgn(ring, ring, inside, RGN_DIFF);
    DeleteObject(inside);
    if (!SetWindowRgn(hwnd, ring, TRUE)) {
        DeleteObject(ring);
        m_frame->hide();     // never cover the target if Windows rejected the cutout
    }
}

void ScrollCapture::createPanel()
{
    m_panel = std::make_unique<QWidget>(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool
                                                     | Qt::WindowDoesNotAcceptFocus);
    QWidget *panel = m_panel.get();
    panel->setAttribute(Qt::WA_ShowWithoutActivating);
    panel->setAttribute(Qt::WA_TranslucentBackground);
    panel->setWindowTitle(QStringLiteral("ohsnap scroll"));
    panel->setStyleSheet(Appearance::panelStyle());
    auto *container = new QVBoxLayout(panel);
    container->setContentsMargins(0, 0, 0, 0);
    auto *surface = new QFrame;
    surface->setObjectName(QStringLiteral("scrollPanel"));
    container->addWidget(surface);

    auto *layout = new QVBoxLayout(surface);
    layout->setContentsMargins(14, 12, 14, 14);
    layout->setSpacing(10);
    auto *header = new QHBoxLayout;
    auto *glyph = new QLabel;
    glyph->setPixmap(Appearance::icon(Appearance::Symbol::Scroll, QColor("#aab6ff")).pixmap(20, 20));
    header->addWidget(glyph);
    auto *title = new QLabel(tr("滚动截图"));
    title->setObjectName(QStringLiteral("title"));
    header->addWidget(title, 1);

    auto *pause = new QToolButton;
    pause->setText(tr("暂停"));
    pause->setToolTip(tr("暂停采集，保留已拼好的内容"));
    pause->setIcon(Appearance::icon(Appearance::Symbol::Pause, Qt::white));
    pause->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    pause->setCheckable(true);
    pause->setFocusPolicy(Qt::NoFocus);
    pause->setCursor(Qt::PointingHandCursor);
    connect(pause, &QToolButton::toggled, this, [this, pause](bool paused) {
        m_paused = paused;
        pause->setText(paused ? tr("继续") : tr("暂停"));
        pause->setToolTip(paused ? tr("继续采集") : tr("暂停采集，保留已拼好的内容"));
        pause->setIcon(Appearance::icon(paused ? Appearance::Symbol::Play : Appearance::Symbol::Pause, Qt::white));
        if (paused) {
            m_tickTimer.stop();
            flushFrames();
            showStatus(tr("已暂停。回到预览中的位置，再点「继续」。"));
        } else {
            showStatus(m_lost ? tr("请滚回预览中的位置，再慢慢滚动。")
                              : tr("在蓝框内上下滚动，继续拼接。"), m_lost);
            if (!m_resuming)
                m_tickTimer.start();
        }
    });
    header->addWidget(pause);
    m_pause = pause;
    pause->setEnabled(false);
    layout->addLayout(header);

    const int available = m_screen ? m_screen->availableGeometry().height() : 600;
    m_preview = new QLabel;
    m_preview->setObjectName(QStringLiteral("preview"));
    m_preview->setFixedSize(kPreviewWidth, qBound(64, available - 220, 248));
    m_preview->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    layout->addWidget(m_preview);

    m_dimensions = new QLabel(tr("等待画面稳定…"));
    m_dimensions->setObjectName(QStringLiteral("dimensions"));
    layout->addWidget(m_dimensions);
    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("status"));
    m_status->setWordWrap(true);
    m_status->setFixedWidth(kPreviewWidth);
    m_status->setFixedHeight(44);
    m_status->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addWidget(m_status);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(4);
    const auto addButton = [&](const QString &text, const QString &tip, Finish how) {
        auto *button = new QToolButton;
        button->setText(text);
        button->setAccessibleName(text);
        button->setToolTip(tip);
        button->setCursor(Qt::PointingHandCursor);
        button->setFocusPolicy(Qt::NoFocus);
        if (how == Finish::Cancel) {
            button->setObjectName(QStringLiteral("cancel"));
        } else {
            button->setEnabled(false);
            m_actions.append(button);
        }
        if (how == Finish::Copy) {
            button->setObjectName(QStringLiteral("primary"));
            button->setIcon(Appearance::icon(Appearance::Symbol::Copy, Qt::white));
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        }
        connect(button, &QToolButton::clicked, this, [this, how] { finishWith(how); });
        buttons->addWidget(button);
    };
    addButton(tr("取消"), tr("放弃本次截图  Esc"), Finish::Cancel);
    buttons->addStretch();
    addButton(tr("贴图"), tr("把长图钉在桌面上"), Finish::Pin);
    addButton(tr("保存"), tr("保存长图到文件"), Finish::Save);
    addButton(tr("复制"), tr("复制长图到剪贴板"), Finish::Copy);
    layout->addLayout(buttons);

    panel->winId();
    if (m_screen)
        panel->windowHandle()->setScreen(m_screen);
    placePanel();
    panel->show();
}

void ScrollCapture::placePanel()
{
    QWidget *panel = m_panel.get();
    panel->adjustSize();
    const QSize size = panel->size();
    const QRect area = m_screen ? m_screen->availableGeometry() : QRect(m_logicalRect.topLeft(), size);
    const QRect region = m_logicalRect.adjusted(-3, -3, 3, 3);

    const auto fits = [&](const QPoint &topLeft) { return area.contains(QRect(topLeft, size)); };
    const int maxY = qMax(area.top(), area.bottom() - size.height() + 1);
    const int maxX = qMax(area.left(), area.right() - size.width() + 1);
    const int alignedY = qBound(area.top(), region.top(), maxY);
    const int alignedX = qBound(area.left(), region.right() - size.width() + 1, maxX);
    const QPoint candidates[] = {
        {region.right() + kPanelGap, alignedY},                     // right
        {region.left() - kPanelGap - size.width(), alignedY},       // left
        {alignedX, region.bottom() + kPanelGap},                    // below
        {alignedX, region.top() - kPanelGap - size.height()},       // above
    };
    for (const QPoint &topLeft : candidates) {
        if (fits(topLeft)) {
            panel->move(topLeft);
            return;
        }
    }

    // No room outside: sit in the region's bottom-right corner, invisible to captures
    // (ours included), so the stitched image shows the page underneath.
    const QRect inside = region.intersected(area);
    panel->move(qBound(area.left(), inside.right() - kPanelGap - size.width(), maxX),
                qBound(area.top(), inside.bottom() - kPanelGap - size.height(), maxY));
    if (!SetWindowDisplayAffinity(hwndOf(panel), WDA_EXCLUDEFROMCAPTURE))
        qCWarning(lcScroll) << "Cannot exclude scroll panel from screen capture" << GetLastError();
}

QImage ScrollCapture::grab()
{
    QElapsedTimer timing;
    timing.start();
    QImage frame = m_grabber.grab(m_samples ? m_candidate : m_lastPushed);
    const qreal ms = timing.nsecsElapsed() / 1e6;
    m_grabMs = m_grabMs > 0 ? 0.8 * m_grabMs + 0.2 * ms : ms;     // smoothed
    return frame;
}

void ScrollCapture::tick()
{
    // Input anywhere in the session (the wheel over the page, keys, the mouse) is the
    // earliest sign that scrolling starts: it switches to fast polling before a single
    // frame has moved. A clock or an animation in the region changes pixels too, but
    // does not keep it fast.
    LASTINPUTINFO input = {};
    input.cbSize = sizeof(input);
    const bool recentInput = GetLastInputInfo(&input) && GetTickCount() - input.dwTime <= DWORD(kActiveHoldMs);
    const bool active = recentInput || m_sinceMovement.elapsed() <= kActiveHoldMs;
    const bool fast = active && (!m_lost || recentInput) && m_sinceBigStep.isValid()
                      && m_sinceBigStep.elapsed() <= kFastHoldMs;
    const bool idle = !fast && !m_samples && (!active || (m_lost && !recentInput));
    const int tickMs = idle ? kIdleTickMs : kTickMs;
    if (m_tickTimer.interval() != tickMs)
        m_tickTimer.setInterval(tickMs);
    // Animations on an unrelated page must not trigger an expensive whole-
    // image search at the active frame rate indefinitely after a jump.
    const int interval = fast ? qMax(kPollFastMs, qRound(m_grabMs * kFastCostFactor))
                         : m_samples ? kSettlePollMs
                         : idle ? qBound(kPollIdleMs, qRound(m_grabMs * kIdleCostFactor), 1000)
                                : qMax(kPollActiveMs, qRound(m_grabMs * kActiveCostFactor));
    if (interval != m_interval) {
        qCDebug(lcScroll, "polling every %d ms (a grab takes %.1f ms)", interval, m_grabMs);
        m_interval = interval;
    }
    if (m_sinceGrab.elapsed() < interval)
        return;
    m_sinceGrab.restart();
    poll();
    // A ticking clock or playing video must not start a burst of expensive
    // screen reads every idle poll. Actual movement switches back to fast polling.
    if (idle && !m_lastPushed.isNull())
        flushFrames();
}

void ScrollCapture::poll()
{
    acceptFrame(grab());
}

void ScrollCapture::acceptFrame(const QImage &frame)
{
    if (m_paused || m_resuming || m_full)
        return;
    if (frame.isNull()) {
        if (!m_grabFailed)
            showStatus(tr("暂时无法读取屏幕，正在重试。"), true);
        m_grabFailed = true;
        return;
    }
    if (m_grabFailed) {
        m_grabFailed = false;
        showStatus(tr("屏幕已恢复，可继续滚动。"));
    }
    // Discard a transient repaint only when the submitted view was placed.
    // After a gap, a brief reverse scroll can be the only overlapping view
    // before the user returns to the exact same (still unplaced) pixels.
    if (frame == m_lastPushed) {
        if (m_samples && (m_lost || !m_queue.idle()))
            submit(m_lastPushed, m_candidate);
        m_candidate = m_bridge = {};
        m_samples = 0;
        return;
    }
    if (!m_samples) {
        m_burst.start();
        m_candidate = frame;
        m_samples = 1;
        return;
    }
    if (frame == m_candidate) {
        flushFrames();
        return;
    }
    if (m_lastPushed.isNull()) {
        // A real first scroll before the second poll must retain its start.
        // The worker checks for actual motion before using this early frame.
        if (m_bridge.isNull())
            m_bridge = m_candidate;
    } else if (m_samples <= kMaxSamples / 2) {
        // At most four successive changes. The second is the midpoint,
        // even when the third frame has already scrolled out of overlap.
        m_bridge = m_candidate;
    }
    m_candidate = frame;
    ++m_samples;
    if (m_lastPushed.isNull() || m_samples >= kMaxSamples || m_burst.elapsed() >= kBurstMs
        || (m_sinceBigStep.isValid() && m_sinceBigStep.elapsed() < kFastHoldMs && m_samples >= 3))
        flushFrames();
}

void ScrollCapture::flushFrames()
{
    if (m_samples && !m_full)
        submit(m_candidate, m_bridge);
    m_candidate = m_bridge = {};
    m_samples = 0;
}

void ScrollCapture::submit(const QImage &frame, const QImage &bridge)
{
    m_lastPushed = frame;
    const QSize pixels = (m_preview->size() - QSize(2, 2)) * m_preview->devicePixelRatioF();
    static const bool diagnostics = QCoreApplication::arguments().contains(QStringLiteral("--log"))
                                    || lcScroll().isDebugEnabled();
    m_queue.submit({frame, bridge, pixels, diagnostics});
}

void ScrollCapture::applyUpdate(const StitchQueue::Update &update)
{
    using Outcome = ScrollStitcher::Outcome;
    const Outcome outcome = update.outcome;
    const bool first = !m_latest.height && update.height;
    m_latest = update;
    qCDebug(lcScroll, "push: %s in %lld ms, image height %d, position %d", ScrollStitcher::outcomeName(outcome),
            update.elapsed, update.height, update.position);
    if (first) {
        m_pause->setEnabled(!m_full && !m_finishing);
        for (auto *button : std::as_const(m_actions))
            button->setEnabled(!m_finishing);
    }
    if (!update.preview.isNull()) {
        showSize();
        updatePreview();
    }
    if (outcome == Outcome::GrewDown || outcome == Outcome::GrewUp || outcome == Outcome::Inside)
        m_sinceMovement.restart();
    const bool wasLost = m_lost;
    const bool warningShown = wasLost && !m_lostNotice.isActive();
    m_lost = outcome == Outcome::Lost;
    if (!m_lost)
        m_lostNotice.stop();
    if (!m_lost && outcome != Outcome::WrongSize && outcome != Outcome::Full)
        m_sincePlaced.restart();
    if ((m_lost && !wasLost) || update.added * kBigStepDivisor > m_nativeRect.height())
        m_sinceBigStep.start();
    if (outcome == Outcome::Full) {
        m_full = true;
        m_tickTimer.stop();
        m_pause->setEnabled(false);
        showStatus(!update.height ? tr("选区过大，请取消后缩小选区。") : tr("已达长图上限，请保存或复制。"), true);
        return;
    }
    if (m_paused || m_finishing || m_full)
        return;
    switch (outcome) {
    case Outcome::Started:
        showStatus(tr("在蓝框内上下滚动，完成后点「复制」。"));
        break;
    case Outcome::Refreshed:
        showStatus(tr("已补全加载的内容。"));
        break;
    case Outcome::GrewDown:
    case Outcome::GrewUp:
        showStatus(outcome == Outcome::GrewUp ? tr("已接到顶部，可继续向上滚动。")
                                               : tr("已接到底部，可继续向下滚动。"));
        break;
    case Outcome::Inside:
        showStatus(tr("这段已截过，滚到新内容时会继续拼接。"));
        break;
    case Outcome::Unchanged:
        if (warningShown)
            showStatus(tr("已找回位置，可以继续滚动。"));
        break;
    case Outcome::Lost:
        if (!wasLost)
            m_lostNotice.start();
        if (!update.diagnostic.isEmpty()) {
            qCInfo(lcScroll).noquote() << QStringLiteral("lost, %1 ms after the last frame that fit (polling every %2 ms, a grab takes %3 ms): %4")
                                              .arg(m_sincePlaced.elapsed())
                                              .arg(m_interval)
                                              .arg(m_grabMs, 0, 'f', 1)
                                              .arg(update.diagnostic);
        }
        break;
    case Outcome::Full:
    case Outcome::WrongSize:
        break;
    }
}

void ScrollCapture::showSize()
{
    const QLocale locale;
    m_dimensions->setText(QStringLiteral("%1 × %2 px").arg(locale.toString(m_latest.width),
                                                            locale.toString(m_latest.height)));
}

void ScrollCapture::updatePreview()
{
    QPixmap shown = QPixmap::fromImage(m_latest.preview);
    const qreal ratio = m_preview->devicePixelRatioF();
    if (m_latest.height > m_nativeRect.height()) {
        const qreal scale = qreal(shown.height()) / m_latest.previewRows;
        const int start = qRound((m_latest.position - m_latest.previewStart) * scale);
        const int end = qMin(shown.height(), start + qRound(m_nativeRect.height() * scale));
        QPainter painter(&shown);
        const QColor shade(10, 16, 36, 75);
        painter.fillRect(0, 0, shown.width(), start, shade);
        painter.fillRect(0, end, shown.width(), shown.height() - end, shade);
        const int border = qMax(1, qRound(2 * ratio));
        painter.setPen(QPen(kAccent, border));
        const qreal half = border / 2.0;
        painter.drawRect(QRectF(half, start + half, shown.width() - border, end - start - border));
    }
    shown.setDevicePixelRatio(ratio);
    m_preview->setAlignment(Qt::AlignCenter);
    m_preview->setPixmap(shown);
}

void ScrollCapture::showStatus(const QString &text, bool warning)
{
    m_status->setStyleSheet(warning ? QStringLiteral("QLabel#status { color: #ffbe78; }") : QString());
    m_status->setText(text);
}

void ScrollCapture::setEscapeEnabled(bool enabled)
{
    if (enabled && !m_escape) {
        m_escape = new GlobalHotkey(GlobalHotkey::Key{0, VK_ESCAPE}, this);
        connect(m_escape, &GlobalHotkey::activated, this, [this] { finishWith(Finish::Cancel); });
    } else if (!enabled && m_escape) {
        // This may run inside the hotkey's own signal: free the key now, delete later.
        m_escape->unregister();
        m_escape->deleteLater();
        m_escape = nullptr;
    }
}

void ScrollCapture::finishWith(Finish how)
{
    if (m_finishing && how != Finish::Cancel)
        return;
    m_gapKnown = (m_lost && !m_lostNotice.isActive()) || m_grabFailed;
    m_finishing = true;
    m_finish = how;
    m_tickTimer.stop();
    m_lostNotice.stop();
    setEscapeEnabled(false);
    if (how == Finish::Cancel) {
        m_queue.cancel();
        closeWindows();
        emit finished();
        return;
    }
    m_pause->setEnabled(false);
    for (auto *button : std::as_const(m_actions))
        button->setEnabled(false);
    if (!m_paused && !m_full && !m_resuming)
        poll();
    flushFrames();
    m_queue.drain();
}

void ScrollCapture::finishExport(const QImage &image)
{
    const Finish how = m_finish;
    if (image.isNull()) {
        resumeCapture(tr("无法生成长图，请释放内存后重试。"), true);
        return;
    }
    // A gap can be discovered while draining the very last frame, before
    // the user saw the warning. Do not silently export a truncated capture.
    if (!m_gapKnown && (m_lost || m_grabFailed)) {
        resumeCapture(tr("最后一段未接上。请回滚重试，或再点一次导出已拼部分。"), true);
        return;
    }
    if (how == Finish::Save) {
        saveOrResume(image);
        return;
    }
    if (how == Finish::Copy && !ImageActions::copyToClipboard(image)) {
        resumeCapture(tr("剪贴板写入失败。长图已保留，请重试或保存到文件。"), true);
        return;
    }
    closeWindows();
    if (how == Finish::Pin) {
        // Starts on the region's top-left corner, or where its kept columns begin if
        // a band at the left was left out; PinWindow shrinks it to fit the screen.
        const int left = m_latest.left;
        const qreal ratio = m_screen ? m_screen->devicePixelRatio() : 1.0;
        auto *pin = new PinWindow(image);
        pin->showAt(m_logicalRect.adjusted(qRound(left / ratio), 0, 0, 0), m_nativeRect.topLeft() + QPoint(left, 0));
    }
    emit finished();
}

void ScrollCapture::resumeCapture(const QString &message, bool warning)
{
    m_finishing = false;
    setEscapeEnabled(true);
    m_pause->setEnabled(!m_full);
    for (auto *button : std::as_const(m_actions))
        button->setEnabled(true);
    showStatus(message, warning);
    if (!m_paused && !m_full && !m_resuming) {
        m_sinceGrab.restart();
        m_tickTimer.start();
    }
}

void ScrollCapture::saveOrResume(const QImage &image)
{
    // The capture stays as it is while the dialog is open (polling stopped, Esc
    // free for the dialog), so cancelling it or failing to write loses nothing.
    if (ImageActions::saveWithDialog(image, m_panel.get())) {
        closeWindows();
        emit finished();
        return;
    }
    m_resuming = true;
    resumeCapture(m_paused ? tr("没有保存，长图仍处于暂停状态。") : tr("没有保存，长图已保留。"), false);
    // Grab again only once the closing dialog has left the screen.
    QTimer::singleShot(kResumeMs, this, [this] {
        m_resuming = false;
        if (!m_finishing && !m_full && !m_paused) {
            m_sinceGrab.restart();
            m_tickTimer.start();
        }
    });
}

void ScrollCapture::closeWindows()
{
    for (QWidget *window : {m_frame.release(), m_panel.release()}) {
        if (!window)
            continue;
        window->hide();
        window->deleteLater();
    }
    m_preview = nullptr;
    m_status = nullptr;
}
