// Measures what the windows cost: memory, GDI/USER handles and CPU, with real windows
// on the real screen but no synthetic mouse or keyboard input. The windows are made
// click-through and unable to take the focus. The scrolling test briefly shows
// a generated document. Not part of ctest. Run tests\probe.bat separately.

#include "pin/PinWindow.h"
#include "scroll/ScreenGrabber.h"
#include "scroll/ScrollCapture.h"
#include "scroll/Stitcher.h"

#include <QApplication>
#include <QLabel>
#include <QLoggingCategory>
#include <QPainter>
#include <QPixmapCache>
#include <QRegularExpression>
#include <QScreen>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>

#include <windows.h>
#include <psapi.h>

namespace {

// What the scrolling capture's debug log ("push: <outcome> in <n> ms") reported.
QMap<QString, int> g_pushes;
qint64 g_pushMs = 0;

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
    void pinsDoNotLeak();
    void scrollCapturesDoNotLeak();
    void realScrollingViewport();
    void scrollCaptureCost_data();
    void scrollCaptureCost();
    void fullScreenStepCosts();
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
    QLoggingCategory::setFilterRules(QStringLiteral("ohsnap.scroll.debug=true"));
    auto *capture = new ScrollCapture(screen, native, logical);
    capture->start();
    settle(1500);   // past the fast-polling hold
    g_pushes.clear();
    g_pushMs = 0;
    const double cpu0 = cpuMs();
    QElapsedTimer clock;
    clock.start();
    QTest::qWait(4000);
    const double cpu = (cpuMs() - cpu0) / clock.elapsed() * 100;
    QLoggingCategory::setFilterRules(QString());
    QStringList pushes;
    for (auto it = g_pushes.cbegin(); it != g_pushes.cend(); ++it)
        pushes.append(QStringLiteral("%1 %2").arg(it.value()).arg(it.key()));
    qInfo("%s scrolling capture left open: %.1f%% of one core, private memory %+.1f MB; "
          "in 4 s stitched %s, %lld ms stitching",
          QTest::currentDataTag(), cpu, privateMb() - before, qPrintable(pushes.isEmpty() ? QStringLiteral("nothing") : pushes.join(", ")),
          g_pushMs);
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

int main(int argc, char *argv[])
{
    // The probe's pins refuse the focus on purpose; Qt warns at every activateWindow().
    // The scrolling capture's debug lines are counted instead of printed.
    static const QtMessageHandler defaultHandler = qInstallMessageHandler(nullptr);
    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &context, const QString &message) {
        if (context.category && qstrcmp(context.category, "ohsnap.scroll") == 0) {
            static const QRegularExpression push(QStringLiteral("^push: (\\S+) in (\\d+) ms"));
            const QRegularExpressionMatch match = push.match(message);
            if (match.hasMatch()) {
                ++g_pushes[match.captured(1)];
                g_pushMs += match.captured(2).toLongLong();
            }
            return;
        }
        if (!message.contains(QLatin1String("which has Qt::WindowDoesNotAcceptFocus set")))
            defaultHandler(type, context, message);
    });

    QApplication app(argc, argv);
    QApplication::setQuitOnLastWindowClosed(false);
    QPixmapCache::setCacheLimit(2 * 1024);  // as main.cpp does
    ProbeUi probe;
    return QTest::qExec(&probe, argc, argv);
}

#include "probe_ui.moc"
