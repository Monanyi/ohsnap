// Measures what the windows cost: memory, GDI/USER handles and CPU, with real windows
// on the real screen but no synthetic mouse or keyboard input. The windows are made
// click-through and unable to take the focus. The scrolling test briefly shows
// a generated document. Not part of ctest. Run tests\probe.bat separately.

#include "CommentFeed.h"
#include "pin/PinWindow.h"
#include "scroll/ScreenGrabber.h"
#include "scroll/ScrollCapture.h"
#include "scroll/Stitcher.h"

#include <QApplication>
#include <QLabel>
#include <QPainter>
#include <QPixmapCache>
#include <QRandomGenerator>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>
#include <QtMath>

#include <utility>
#include <windows.h>
#include <psapi.h>

namespace {

double privateMb()
{
    PROCESS_MEMORY_COUNTERS_EX counters = {};
    counters.cb = sizeof(counters);
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                         sizeof(counters));
    return counters.PrivateUsage / (1024.0 * 1024.0);
}

struct Handles
{
    DWORD gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD user = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
};

double cpuMs()
{
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    const auto ms = [](const FILETIME &t) {
        return (qint64(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10000.0;
    };
    return ms(kernel) + ms(user);
}

void settle(int ms = 50)
{
    QTest::qWait(ms);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCoreApplication::processEvents();
}

QRect nativeRect(QWidget *window)
{
    RECT r;
    GetWindowRect(reinterpret_cast<HWND>(window->winId()), &r);
    return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
}

QImage noise(int width, int height)
{
    QImage image(width, height, QImage::Format_RGB32);
    for (int y = 0; y < height; ++y) {
        auto *row = reinterpret_cast<quint32 *>(image.scanLine(y));
        for (int x = 0; x < width; ++x)
            row[x] = 0xff000000u | quint32((x * 2654435761u) ^ (y * 40503u));
    }
    return image;
}

// A pin that can be measured without disturbing the desktop.
PinWindow *quietPin(const QImage &image, const QPoint &nativeTopLeft)
{
    auto *pin = new PinWindow(image);
    pin->setWindowFlag(Qt::WindowTransparentForInput);
    pin->setWindowFlag(Qt::WindowDoesNotAcceptFocus);
    pin->setAttribute(Qt::WA_ShowWithoutActivating);
    pin->setWindowOpacity(0.01);
    const qreal ratio = QGuiApplication::primaryScreen()->devicePixelRatio();
    pin->showAt(QRect(QPointF(nativeTopLeft / ratio).toPoint(), QSizeF(image.size() / ratio).toSize()),
                nativeTopLeft);
    return pin;
}

void wheel(QWidget *widget, int notches)
{
    for (int i = 0; i < qAbs(notches); ++i) {
        const QPointF center(widget->width() / 2.0, widget->height() / 2.0);
        QWheelEvent event(center, widget->mapToGlobal(center), QPoint(), QPoint(0, notches > 0 ? 120 : -120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(widget, &event);
        settle(30);     // let it repaint at every size, as a user would see it
    }
}

QToolButton *panelButton(const QString &text)
{
    for (QWidget *window : QApplication::topLevelWidgets()) {
        if (window->isVisible() && window->windowTitle() == QLatin1String("ohsnap scroll")) {
            for (QToolButton *button : window->findChildren<QToolButton *>()) {
                if (button->text() == text)
                    return button;
            }
        }
    }
    return nullptr;
}

} // namespace

class ProbeUi : public QObject
{
    Q_OBJECT

private slots:
    void pinZoomMemoryIsBounded();
    void integerZoomPreservesPixels();
    void pinsDoNotLeak();
    void scrollCapturesDoNotLeak();
    void realScrollingViewport();
    void playingVideoViewport();
    void commentFeedSweep();
    void scrollCaptureCost_data();
    void scrollCaptureCost();
    void fullScreenStepCosts();
    void longDocumentCost();
};

void ProbeUi::pinZoomMemoryIsBounded()
{
    const QSize screen(GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    const double before = privateMb();
    PinWindow *pin = quietPin(noise(screen.width(), screen.height()), QPoint(0, 0));
    settle(200);
    const double atFull = privateMb();

    double peak = atFull;
    QRect largest = nativeRect(pin);
    for (int i = 0; i < 40; ++i) {
        wheel(pin, 1);
        peak = qMax(peak, privateMb());
        const QRect now = nativeRect(pin);
        if (qint64(now.width()) * now.height() > qint64(largest.width()) * largest.height())
            largest = now;
    }
    wheel(pin, -40);
    const double zoomedOut = privateMb();
    pin->close();
    settle(200);
    const double after = privateMb();

    qInfo("screen-sized pin %dx%d: before %.1f MB, shown %.1f MB, largest window %dx%d, peak %.1f MB, "
          "zoomed out %.1f MB, closed %.1f MB",
          screen.width(), screen.height(), before, atFull, largest.width(), largest.height(), peak, zoomedOut,
          after);
    QVERIFY2(qint64(largest.width()) * largest.height() <= 4 * qint64(screen.width()) * screen.height(),
             "a pin window may cover at most four screens' worth of pixels");
    QVERIFY2(peak - before < 200, "zooming a pin must not take hundreds of megabytes");
    QVERIFY2(zoomedOut - before < 60, "zooming back out gives the zoom memory back");
}

void ProbeUi::integerZoomPreservesPixels()
{
    const QImage original = noise(180, 140);
    auto *pin = quietPin(original, QPoint(50, 50));
    const QSize doubled = original.size() * 2;
    SetWindowPos(reinterpret_cast<HWND>(pin->winId()), nullptr, 0, 0, doubled.width(), doubled.height(),
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    settle(80);
    const auto rendered = pin->grab().toImage();
    pin->close();
    settle();
    // Stay clear of the active/inactive outline and any DPI rounding at
    // the far edges. Each source pixel should occupy exactly a 2x2 block.
    QVERIFY(rendered.width() >= doubled.width() - 2 && rendered.height() >= doubled.height() - 2);
    for (int y = 6; y < doubled.height() - 6; ++y) {
        for (int x = 6; x < doubled.width() - 6; ++x)
            QCOMPARE(rendered.pixel(x, y), original.pixel(x / 2, y / 2));
    }
}

void ProbeUi::pinsDoNotLeak()
{
    const QImage image = noise(400, 300);
    const auto cycle = [&] {
        PinWindow *pin = quietPin(image, QPoint(100, 100));
        settle(30);
        wheel(pin, 2);
        pin->close();
        settle(30);
    };
    for (int i = 0; i < 5; ++i)
        cycle();
    const double memory = privateMb();
    const Handles handles;
    for (int i = 0; i < 40; ++i)
        cycle();
    const Handles after;
    qInfo("40 pins: private memory %+.2f MB, GDI objects %+ld, USER objects %+ld", privateMb() - memory,
          long(after.gdi) - long(handles.gdi), long(after.user) - long(handles.user));
    QVERIFY(after.gdi <= handles.gdi + 2);
    QVERIFY(after.user <= handles.user + 2);
    QVERIFY(privateMb() - memory < 4);
}

void ProbeUi::scrollCapturesDoNotLeak()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    const qreal ratio = screen->devicePixelRatio();
    const QRect native(200, 200, 600, 500);
    const QRect logical(QPointF(native.topLeft() / ratio).toPoint(), QSizeF(native.size() / ratio).toSize());
    const QString cancel = QString::fromUtf8("取消");

    const auto cycle = [&] {
        auto *capture = new ScrollCapture(screen, native, logical);
        bool finished = false;
        connect(capture, &ScrollCapture::finished, this, [&finished] { finished = true; });
        capture->start();
        settle(150);
        QToolButton *button = panelButton(cancel);
        QVERIFY(button);
        button->click();
        QTRY_VERIFY(finished);
        delete capture;
        settle(30);
    };
    // Caches (fonts, style sheets, the heap itself) fill up during the first cycles;
    // a leak keeps growing at the same rate to the end. Qt's pixmap cache (10 MB by
    // default) is emptied before each reading: it is bounded, so it is not a leak.
    for (int i = 0; i < 5; ++i)
        cycle();
    QPixmapCache::clear();
    const double start = privateMb();
    const Handles handles;
    QList<double> checkpoints;
    for (int i = 1; i <= 60; ++i) {
        cycle();
        if (i % 15 == 0) {
            QPixmapCache::clear();
            checkpoints.append(privateMb() - start);
        }
    }
    const Handles after;
    qInfo("60 scrolling captures: private memory after 15/30/45/60 (pixmap cache emptied): "
          "%+.2f / %+.2f / %+.2f / %+.2f MB, GDI objects %+ld, USER objects %+ld",
          checkpoints[0], checkpoints[1], checkpoints[2], checkpoints[3], long(after.gdi) - long(handles.gdi),
          long(after.user) - long(handles.user));
    QVERIFY(after.gdi <= handles.gdi + 2);
    QVERIFY(after.user <= handles.user + 2);
    QVERIFY2(checkpoints[3] - checkpoints[1] < 1.5, "the last 30 captures must not keep adding memory");
}

// A short-lived, non-activating target. Its viewport changes in native pixels,
// so the final comparison exercises GDI and the actual capture timer at any DPI.
void ProbeUi::realScrollingViewport()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    const qreal ratio = screen->devicePixelRatio();
    QLabel target(nullptr, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint
                              | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
    target.setAttribute(Qt::WA_ShowWithoutActivating);
    target.setAlignment(Qt::AlignTop | Qt::AlignLeft);
    target.setGeometry(72, 80, 480, 320);
    target.show();
    const QRect region = nativeRect(&target);
    const int h = region.height();
    const int w = region.width();
    QImage document(w, h * 6, QImage::Format_RGB32);
    document.fill(Qt::white);
    QPainter painter(&document);
    painter.setFont(QFont(QStringLiteral("Segoe UI"), 12));
    for (int i = 0; i * 32 < document.height(); ++i) {
        const int y = i * 32;
        painter.fillRect(0, y, w, 31, i % 2 ? QColor("#eef1fb") : QColor("#f9faff"));
        painter.fillRect(12, y + 7, 18, 18, QColor::fromHsv(i * 37 % 360, 110, 210));
        painter.drawText(44, y + 22, QStringLiteral("ohsnap    /    Section %1").arg(i));
        painter.fillRect(230, y + 11, 56 + (i * 29) % 145, 10, QColor("#adbce5"));
    }
    painter.end();
    const auto scroll = [&](int offset) {
        QPixmap frame = QPixmap::fromImage(document.copy(0, offset, w, h));
        frame.setDevicePixelRatio(ratio);
        target.setPixmap(frame);
        target.repaint();
    };
    scroll(h);
    settle(150);
    ScrollCapture capture(screen, region, target.geometry());
    capture.start();
    QTRY_COMPARE_WITH_TIMEOUT(capture.m_latest.height, h, 1200);
    QCOMPARE(capture.m_latest.position, 0);
    for (int offset : {h + 83, h + 211, h + 130, h - 31, h - 158}) {
        scroll(offset);
        settle(160);
    }
    QTRY_COMPARE_WITH_TIMEOUT(capture.m_latest.height, h + 369, 1200);
    QCOMPARE(capture.m_latest.position, 0);
    scroll(h * 4);
    QTRY_VERIFY_WITH_TIMEOUT(capture.m_lost, 1200);
    QCOMPARE(capture.m_latest.position, 0);
    QCOMPARE(capture.m_latest.height, h + 369);
    scroll(h + 114);
    QTRY_VERIFY_WITH_TIMEOUT(!capture.m_lost, 1200);
    scroll(h + 272);
    QTRY_COMPARE_WITH_TIMEOUT(capture.m_latest.height, h + 430, 1200);
    QCOMPARE(capture.m_latest.position, 430);
    capture.m_tickTimer.stop();
    disconnect(&capture.m_queue, &StitchQueue::exported, &capture, nullptr);
    QSignalSpy images(&capture.m_queue, &StitchQueue::exported);
    capture.m_queue.drain();
    QTRY_COMPARE_WITH_TIMEOUT(images.size(), 1, 1500);
    QCOMPARE(images.takeFirst().first().value<QImage>(), document.copy(0, h - 158, w, h + 430));
    qInfo("Verified native scrolling capture at %.2f scale, %d x %d pixels", ratio, w, h + 430);
}

// Exercise GDI, the settling timer, frame queue and both directions together.
// The player keeps running even when we pause on a comment.
void ProbeUi::playingVideoViewport()
{
    using namespace CommentFeed;
    QScreen *screen = QGuiApplication::primaryScreen();
    const qreal ratio = screen->devicePixelRatio();
    QLabel target(nullptr, Qt::FramelessWindowHint | Qt::Tool | Qt::WindowStaysOnTopHint
                              | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput);
    target.setAttribute(Qt::WA_ShowWithoutActivating);
    target.setAlignment(Qt::AlignTop | Qt::AlignLeft);
    target.setGeometry(48, 48, qCeil(kFeedWidth / ratio), qCeil(kFeedHeight / ratio));
    const auto page = commentPage(148, true);
    int position = 600;
    int phase = 0;
    const auto render = [&] {
        QImage image = videoFrame(page, position, ++phase, true);
        QPainter painter(&image);
        // Dim the player and add controls. A fixed playhead and changing
        // time label are common sources of false matches.
        const int y = 816 - position;
        painter.setClipRect(0, 46, kFeedWidth, kFeedHeight - 46);
        painter.fillRect(72, y, 528, 326, QColor(10, 20, 40, 149));
        painter.fillRect(72, y + 280, 528, 46, QColor("#172231"));
        painter.fillRect(80, y + 318, phase % 510, 3, QColor("#55baff"));
        painter.setPen(Qt::white);
        painter.drawText(96, y + 304, QStringLiteral("Playing  %1").arg(phase));
        painter.end();
        auto frame = QPixmap::fromImage(std::move(image));
        frame.setDevicePixelRatio(ratio);
        target.setPixmap(frame);
        target.repaint();
    };
    render();
    target.show();
    QTimer player;
    connect(&player, &QTimer::timeout, &target, render);
    player.start(34);
    settle(150);
    const QRect region(nativeRect(&target).topLeft(), QSize(kFeedWidth, kFeedHeight));
    if (!nativeRect(&target).contains(region))
        QSKIP("The test player does not fit on this screen.");
    ScrollCapture capture(screen, region, target.geometry());
    int lost = 0;
    connect(&capture.m_queue, &StitchQueue::updated, &capture, [&](const StitchQueue::Update &update) {
        lost += update.outcome == ScrollStitcher::Outcome::Lost;
    });
    capture.start();
    QTRY_COMPARE_WITH_TIMEOUT(capture.m_latest.height, kFeedHeight, 1300);
    int top = position;
    int bottom = position;
    for (int y : {601, 603, 615, 659, 731, 797, 860, 950, 891, 817, 740, 673, 600, 539, 601, 681, 763, 851, 932, 988}) {
        position = y;
        top = qMin(y, top);
        bottom = qMax(y, bottom);
        render();
        QTRY_VERIFY_WITH_TIMEOUT(capture.m_latest.position == position - top
                                 && capture.m_latest.height == kFeedHeight + bottom - top, 1800);
    }
    player.stop();
    capture.m_tickTimer.stop();
    capture.flushFrames();
    disconnect(&capture.m_queue, &StitchQueue::exported, &capture, nullptr);
    QSignalSpy images(&capture.m_queue, &StitchQueue::exported);
    capture.m_queue.drain();
    QTRY_COMPARE_WITH_TIMEOUT(images.size(), 1, 2000);
    const auto image = images.takeFirst().first().value<QImage>();
    QCOMPARE(image.size(), QSize(kFeedWidth, kFeedHeight + bottom - top));
    for (int y = 46; y < image.height(); ++y) {
        const int gray = qGray(image.pixel(8, y));
        QCOMPARE(gray > 100 && gray < 165, (top + y) % 136 == 135);
    }
    qInfo("Playing video, %d rendered frames, %d unmatched updates, %dx%d stitched pixels",
          phase, lost, image.width(), image.height());
    QVERIFY(!capture.m_lost);
}

// Try many phases of the repeating comment layout. Also swap the thread
// while retaining the exact same header and controls to catch false joins.
void ProbeUi::commentFeedSweep()
{
    using namespace CommentFeed;
    int pairs = 0;
    int bridges = 0;
    int unrelated = 0;
    for (bool dark : {false, true}) {
        const auto page = commentPage(148, dark);
        const auto other = commentPage(912, dark);
        for (int y = 465; y <= 1135; y += 13) {
            const auto first = videoFrame(page, y, y + 80, dark);
            for (int step : {0, 1, 10, 32, 55, 81, 92, 105, 123, 145, -1, -10, -41, -74, -96, -116}) {
                ScrollStitcher capture;
                capture.push(first);
                const auto next = videoFrame(page, y + step, y + 11, dark);
                auto result = capture.push(next);
                if (result == ScrollStitcher::Outcome::Lost) {
                    ++bridges;
                    result = capture.push(next, videoFrame(page, y + step / 2, y + 17, dark));
                }
                const auto context = QStringLiteral("start %1, step %2, dark %3").arg(y).arg(step).arg(dark);
                QVERIFY2(result != ScrollStitcher::Outcome::Lost, qPrintable(context));
                QCOMPARE(capture.position(), qMax(0, step));
                QCOMPARE(capture.height(), kFeedHeight + qAbs(step));
                ++pairs;
                if (step == 0 || step == 1 || step == 55 || step == 92 || step == -116 || step == 145) {
                    ScrollStitcher switched;
                    switched.push(first);
                    QCOMPARE(switched.push(videoFrame(other, y + step, y + 23, dark)), ScrollStitcher::Outcome::Lost);
                    ++unrelated;
                }
            }
        }
    }
    qInfo("Video sweep: %d placements, %d required a midpoint, %d unrelated views rejected",
          pairs, bridges, unrelated);
}

// A capture left open without scrolling: the whole screen (the most expensive case)
// and a browser-sized region
// (the screen still changes: clocks, cursors, other programs).
void ProbeUi::scrollCaptureCost_data()
{
    QTest::addColumn<QRect>("native");
    QTest::newRow("whole screen") << QRect(0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    QTest::newRow("1280x720") << QRect(100, 100, 1280, 720);
}

void ProbeUi::scrollCaptureCost()
{
    QFETCH(QRect, native);
    QScreen *screen = QGuiApplication::primaryScreen();
    const qreal ratio = screen->devicePixelRatio();
    const QRect logical(QPointF(native.topLeft() / ratio).toPoint(), QSizeF(native.size() / ratio).toSize());
    const double before = privateMb();
    auto *capture = new ScrollCapture(screen, native, logical);
    capture->start();
    settle(1500);   // past the fast-polling hold
    LASTINPUTINFO input = {sizeof(LASTINPUTINFO), 0};
    const bool haveInput = GetLastInputInfo(&input);
    const DWORD inputAtStart = input.dwTime;
    const int startHeight = capture->m_latest.height;
    QMap<QString, int> counts;
    qint64 pushMs = 0;
    connect(&capture->m_queue, &StitchQueue::updated, capture, [&](const StitchQueue::Update &update) {
        ++counts[QString::fromLatin1(ScrollStitcher::outcomeName(update.outcome))];
        pushMs += update.elapsed;
    });
    const double cpu0 = cpuMs();
    QElapsedTimer clock;
    clock.start();
    QTest::qWait(4000);
    const double cpu = (cpuMs() - cpu0) / clock.elapsed() * 100;
    const bool newInput = !haveInput || !GetLastInputInfo(&input) || input.dwTime != inputAtStart;
    QStringList pushes;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
        pushes.append(QStringLiteral("%1 %2").arg(it.value()).arg(it.key()));
    qInfo("%s open for 4 s: %.1f%% of one core, private %+.1f MiB, input %s, height %+d px, "
          "%s, %lld ms stitching",
          QTest::currentDataTag(), cpu, privateMb() - before, newInput ? "active/unknown" : "idle",
          capture->m_latest.height - startHeight,
          qPrintable(pushes.isEmpty() ? QStringLiteral("no changes") : pushes.join(", ")), pushMs);
    QToolButton *button = panelButton(QString::fromUtf8("取消"));
    QVERIFY(button);
    button->click();
    delete capture;
    settle(100);
}

// What one poll of a full-screen capture is made of, each step timed on its own.
void ProbeUi::fullScreenStepCosts()
{
    const QRect native(0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    ScreenGrabber grabber(native);
    constexpr int kRounds = 20;

    QElapsedTimer clock;
    clock.start();
    QImage frame;
    for (int i = 0; i < kRounds; ++i)
        frame = grabber.grab();
    const double grabMs = double(clock.nsecsElapsed()) / kRounds / 1e6;

    // The copy and BitBlt alone, without ScreenGrabber's own work on the pixels.
    HDC screenDc = GetDC(nullptr);
    HDC memoryDc = CreateCompatibleDC(screenDc);
    HBITMAP bitmap = CreateCompatibleBitmap(screenDc, native.width(), native.height());
    HGDIOBJ old = SelectObject(memoryDc, bitmap);
    clock.restart();
    for (int i = 0; i < kRounds; ++i) {
        BitBlt(memoryDc, 0, 0, native.width(), native.height(), screenDc, 0, 0, SRCCOPY);
        GdiFlush();
    }
    const double bitBltMs = double(clock.nsecsElapsed()) / kRounds / 1e6;
    SelectObject(memoryDc, old);
    DeleteObject(bitmap);
    DeleteDC(memoryDc);
    ReleaseDC(nullptr, screenDc);

    clock.restart();
    for (int i = 0; i < kRounds; ++i)
        QImage(native.size(), QImage::Format_RGB32).fill(0);
    const double allocateMs = double(clock.nsecsElapsed()) / kRounds / 1e6;

    QStringList bySize;
    for (const QSize size : {QSize(64, 1440), QSize(600, 500), QSize(1280, 720), QSize(1920, 1080)}) {
        ScreenGrabber part(QRect(QPoint(0, 0), size));
        clock.restart();
        for (int i = 0; i < kRounds; ++i)
            part.grab();
        bySize.append(QStringLiteral("%1x%2 %3 ms").arg(size.width()).arg(size.height())
                          .arg(double(clock.nsecsElapsed()) / kRounds / 1e6, 0, 'f', 1));
    }
    qInfo("grab by size: %s; full screen: BitBlt alone %.1f ms, allocating a frame %.1f ms",
          qPrintable(bySize.join(", ")), bitBltMs, allocateMs);

    QImage other = frame.copy();
    other.setPixel(other.width() - 1, other.height() - 1, 0xff123456);  // last pixel: == reads everything
    int equal = 0;
    clock.restart();
    for (int i = 0; i < kRounds; ++i)
        equal += frame == other;
    const double compareMs = double(clock.nsecsElapsed()) / kRounds / 1e6;

    // A small change (a ticking clock): the cheapest real outcome, "unchanged".
    QImage ticked = frame.copy();
    for (int y = 100; y < 120; ++y) {
        for (int x = 100; x < 160; ++x)
            ticked.setPixel(x, y, (x + y) % 2 ? 0xff000000 : 0xffffffff);
    }
    Stitcher stitcher;
    stitcher.push(frame);
    clock.restart();
    for (int i = 0; i < kRounds; ++i)
        stitcher.push(i % 2 ? frame : ticked);
    const double stitchMs = double(clock.nsecsElapsed()) / kRounds / 1e6;

    qInfo("full screen %dx%d: grab %.1f ms, compare two frames %.1f ms, stitch a frame with a small change %.1f ms",
          native.width(), native.height(), grabMs, compareMs, stitchMs);
    QCOMPARE(equal, 0);
}

// The document and all test frames are generated before timing the matcher.
void ProbeUi::longDocumentCost()
{
    using Result = ScrollStitcher::Outcome;
    constexpr int kWidth = 1280;
    constexpr int kHeight = 720;
    constexpr int kSteps = 40;
    constexpr int kStride = 288;
    QImage page(kWidth, kSteps * kStride + kHeight, QImage::Format_RGB32);
    QRandomGenerator random(444);
    for (int y = 0; y < page.height(); ++y) {
        auto *row = reinterpret_cast<quint32 *>(page.scanLine(y));
        for (int x = 0; x < page.width(); ++x)
            row[x] = 0xff000000 | random.generate();
    }
    const auto frame = [&](int y) { return page.copy(0, y, kWidth, kHeight); };
    const double before = privateMb();
    ScrollStitcher document;
    QCOMPARE(document.push(frame(0)), Result::Started);
    QElapsedTimer clock;
    qint64 ns = 0;
    for (int step = 1; step <= kSteps; ++step) {
        const QImage next = frame(step * kStride);
        clock.start();
        QCOMPARE(document.push(next), Result::GrewDown);
        ns += clock.nsecsElapsed();
    }
    QCOMPARE(document.height(), page.height());
    const double used = privateMb() - before;
    const double append = double(ns) / (kSteps * 1e6);
    ns = 0;
    for (int i = 0; i < 4; ++i) {
        QImage unrelated = frame(i * 51);
        unrelated.invertPixels();
        clock.start();
        QCOMPARE(document.push(unrelated), Result::Lost);
        ns += clock.nsecsElapsed();
    }
    const double miss = double(ns) / 4e6;
    ns = 0;
    for (int i : {3000, 8100, 4700, 8850}) {
        const QImage next = frame(i);
        clock.start();
        QCOMPARE(document.push(next), Result::Inside);
        ns += clock.nsecsElapsed();
        QCOMPARE(document.position(), i);
    }
    qInfo("1280x720, %d rows: append %.1f ms, no overlap %.1f ms, reacquire %.1f ms, private %+.1f MiB",
          page.height(), append, miss, double(ns) / 4e6, used);
    QCOMPARE(document.image(), page);
}

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    QPixmapCache::setCacheLimit(2 * 1024);  // as main.cpp does
    ProbeUi probe;
    return QTest::qExec(&probe, argc, argv);
}

#include "probe_ui.moc"
