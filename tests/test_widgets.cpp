#include "capture/CaptureOverlay.h"
#include "scroll/ScrollCapture.h"
#include "settings/SettingsDialog.h"

#include <QApplication>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QScreen>
#include <QSignalSpy>
#include <QSlider>
#include <QTest>
#include <QToolButton>

namespace {

// Use synthetic content only, even when saving optional visual test artifacts.
QImage page()
{
    QImage image(800, 2000, QImage::Format_RGB32);
    image.fill(QColor("#f1f4fa"));
    QPainter p(&image);
    p.setFont(QFont(QStringLiteral("Segoe UI"), 13));
    for (int i = 0; i < 40; ++i) {
        const int y = 50 * i;
        p.fillRect(10, y + 1, 780, 46, Qt::white);
        p.fillRect(20, y + 10, 26, 26, QColor::fromHsv((i * 53) % 360, 120, 200));
        p.drawText(60, y + 30, QStringLiteral("Item %1").arg(i));
        p.fillRect(180, y + 17, 110 + (i * 37) % 230, 12, QColor("#c2cee5"));
    }
    return image;
}

void render(QWidget *widget, const QString &name)
{
    QApplication::processEvents();
    if (qEnvironmentVariableIsSet("OHSNAP_TEST_RENDER"))
        QVERIFY(widget->grab().save(name + QStringLiteral(".png")));
}

} // namespace

class TestWidgets : public QObject
{
    Q_OBJECT

private slots:
    void fastDragAndResize();
    void scrollWhileStartingAndPause();
    void drainPreservesFinalFrame();
    void continuousFlingKeepsOverlap();
    void cancelDropsCallbacks();
    void settingsPages();
};

void TestWidgets::fastDragAndResize()
{
    auto *screen = QApplication::primaryScreen();
    const qreal ratio = screen->devicePixelRatio();
    const QImage shot = page().copy(QRect(QPoint(), screen->size() * ratio));
    CaptureOverlay overlay(screen, shot);
    overlay.show();
    QSignalSpy copied(&overlay, &CaptureOverlay::copyRequested);
    const auto drag = [&](QPoint from, QPoint to) {
        QTest::mousePress(&overlay, Qt::LeftButton, {}, from);
        QTest::mouseRelease(&overlay, Qt::LeftButton, {}, to);
        QTest::keyClick(&overlay, Qt::Key_Return);
    };
    drag({70, 60}, {450, 320});
    QCOMPARE(copied.size(), 1);
    QCOMPARE(copied.takeFirst().first().value<QImage>(), shot.copy(QRect(QPoint(70, 60) * ratio,
                                                                        QPoint(450, 320) * ratio)));
    render(&overlay, QStringLiteral("selection"));
    drag({450, 320}, {480, 360});
    QCOMPARE(copied.takeFirst().first().value<QImage>(), shot.copy(QRect(QPoint(70, 60) * ratio,
                                                                        QPoint(480, 360) * ratio)));
    QTest::mouseClick(&overlay, Qt::RightButton, {}, QPoint(130, 100));
    QTest::keyClick(&overlay, Qt::Key_Return);
    QVERIFY(copied.isEmpty());
    QSignalSpy scrolling(&overlay, &CaptureOverlay::scrollRequested);
    drag({40, 40}, {80, 48});
    QTest::keyClick(&overlay, Qt::Key_L, Qt::ControlModifier);
    QVERIFY(scrolling.isEmpty());
    drag({120, 120}, {400, 270});
    QTest::keyClick(&overlay, Qt::Key_L, Qt::ControlModifier);
    QCOMPARE(scrolling.size(), 1);
}

void TestWidgets::scrollWhileStartingAndPause()
{
    const QImage document = page();
    const QRect region(10, 20, 480, 300);
    ScrollCapture capture(QApplication::primaryScreen(), region, region);
    capture.createPanel();
    capture.m_sincePlaced.start();
    capture.acceptFrame(document.copy(region));
    const auto scrollTo = [&](int offset) {
        const QImage frame = document.copy(region.translated(0, offset));
        capture.acceptFrame(frame);
        capture.acceptFrame(frame);
        QTRY_VERIFY_WITH_TIMEOUT(capture.m_queue.idle(), 1500);
    };
    scrollTo(76);
    QCOMPARE(capture.m_latest.height, 376);
    QVERIFY(capture.m_pause->isEnabled());
    const QSize original = capture.m_panel->size();
    capture.m_pause->click();
    scrollTo(165);
    QCOMPARE(capture.m_latest.height, 376);
    capture.m_pause->click();
    capture.m_tickTimer.stop();
    scrollTo(165);
    scrollTo(272);
    QCOMPARE(capture.m_latest.height, 572);
    scrollTo(140);
    QCOMPARE(capture.m_latest.position, 140);
    QCOMPARE(capture.m_latest.height, 572);
    scrollTo(272);
    QCOMPARE(capture.m_latest.position, 272);
    // A single transient repaint should not be submitted.
    capture.acceptFrame(document.copy(region.translated(0, 810)));
    capture.acceptFrame(document.copy(region.translated(0, 272)));
    QVERIFY(capture.m_queue.idle());
    QVERIFY(!capture.m_lost);
    render(capture.m_panel.get(), QStringLiteral("scroll"));
    const QString status = capture.m_status->text();
    capture.m_tickTimer.stop(); // only synthetic frames during the timed check
    scrollTo(900);
    QVERIFY(capture.m_lost);
    QCOMPARE(capture.m_status->text(), status);
    scrollTo(272);
    QVERIFY(!capture.m_lost);
    QVERIFY(!capture.m_lostNotice.isActive());
    QCOMPARE(capture.m_status->text(), status);
    scrollTo(900);
    QVERIFY(capture.m_lost);
    QTRY_VERIFY_WITH_TIMEOUT(capture.m_status->text().contains(QStringLiteral("未接上")), 1000);
    capture.m_pause->click();
    capture.m_pause->click();
    capture.m_tickTimer.stop();
    QVERIFY(capture.m_lost);
    render(capture.m_panel.get(), QStringLiteral("recover"));
    QCOMPARE(capture.m_panel->size(), original);
    scrollTo(370);
    QVERIFY(!capture.m_lost);
    QCOMPARE(capture.m_latest.height, 670);
    QCOMPARE(capture.m_latest.position, 370);
}

void TestWidgets::drainPreservesFinalFrame()
{
    const QImage document = page();
    const QRect region(10, 20, 480, 300);
    StitchQueue queue;
    QSignalSpy images(&queue, &StitchQueue::exported);
    // All three submissions precede the first GUI callback. The middle
    // view must bridge two views that do not overlap at all.
    for (int y : {0, 173, 346})
        queue.submit({document.copy(region.translated(0, y)), {}, QSize(244, 240)});
    queue.drain();
    QTRY_COMPARE_WITH_TIMEOUT(images.size(), 1, 2000);
    const QImage image = images.takeFirst().first().value<QImage>();
    QCOMPARE(image, document.copy(region.x(), region.y(), region.width(), 646));
    // Resuming after a cancelled save keeps the existing document.
    queue.submit({document.copy(region.translated(0, 395)), {}, QSize(244, 240)});
    queue.drain();
    QTRY_COMPARE_WITH_TIMEOUT(images.size(), 1, 2000);
    QCOMPARE(images.takeFirst().first().value<QImage>().height(), 695);
}

void TestWidgets::continuousFlingKeepsOverlap()
{
    const QImage document = page();
    const QRect region(10, 20, 480, 300);
    ScrollCapture capture(QApplication::primaryScreen(), region, region);
    capture.createPanel();
    const auto view = [&](int offset) { return document.copy(region.translated(0, offset)); };
    capture.acceptFrame(view(0));
    capture.acceptFrame(view(0));
    QTRY_COMPARE(capture.m_latest.height, region.height());
    QVERIFY(!capture.m_sinceBigStep.isValid());
    // 1.44 screens before the next stable view. Advancing to the last
    // intermediate view first would already leave no overlap.
    for (int offset : {108, 216, 324, 432, 432})
        capture.acceptFrame(view(offset));
    capture.flushFrames();
    QTRY_VERIFY(capture.m_queue.idle());
    QCOMPARE(capture.m_latest.height, 732);
    QCOMPARE(capture.m_latest.position, 432);
    QVERIFY(!capture.m_lost);
}

void TestWidgets::cancelDropsCallbacks()
{
    StitchQueue queue;
    QSignalSpy images(&queue, &StitchQueue::exported);
    int calls = 0;
    connect(&queue, &StitchQueue::updated, this, [&](const auto &) { ++calls; });
    queue.submit({page(), {}, QSize(244, 240)});
    queue.drain();
    queue.cancel();
    QTest::qWait(100);
    QCOMPARE(images.size(), 0);
    QCOMPARE(calls, 0);
}

void TestWidgets::settingsPages()
{
    SettingsDialog dialog;
    dialog.show();
    auto *navigation = dialog.findChild<QListWidget *>();
    QVERIFY(navigation);
    QCOMPARE(navigation->count(), 4);
    for (int i = 0; i < navigation->count(); ++i) {
        navigation->setCurrentRow(i);
        render(&dialog, QStringLiteral("settings%1").arg(i));
        for (auto *slider : dialog.findChildren<QSlider *>()) {
            if (slider->isVisible())
                QVERIFY(slider->width() > 80);
        }
    }
    navigation->setCurrentRow(1);
    auto *edit = dialog.findChild<QKeySequenceEdit *>();
    QVERIFY(edit);
    QSignalSpy recording(&dialog, &SettingsDialog::hotkeyRecording);
    const QKeySequence initial = edit->keySequence();
    edit->setFocus();
    QTest::keyClick(edit, Qt::Key_A);
    QTRY_VERIFY(!recording.isEmpty() && !recording.last().first().toBool());
    QCOMPARE(edit->keySequence(), initial);
}

QTEST_MAIN(TestWidgets)
#include "test_widgets.moc"
