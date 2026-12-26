#include "CommentFeed.h"
#include "scroll/ScreenGrabber.h"
#include "scroll/ScrollStitcher.h"
#include "scroll/Stitcher.h"

#include <QFont>
#include <QPainter>
#include <QRandomGenerator>
#include <QTest>

#include <cstring>

#include <windows.h>

using Outcome = Stitcher::Outcome;
using Both = ScrollStitcher::Outcome;

namespace {

constexpr int kWidth = 400;
constexpr int kView = 300;      // the captured region's height

// A long "document": lines of random dark specks 16 rows tall, with 8 white rows
// between them, like text. Every row of a line is different from every other row.
QImage makePage(int height, quint32 seed = 1)
{
    QImage page(kWidth, height, QImage::Format_RGB32);
    page.fill(Qt::white);
    QRandomGenerator random(seed);
    for (int y = 0; y < height; ++y) {
        if (y % 24 >= 16)
            continue;
        auto *row = reinterpret_cast<quint32 *>(page.scanLine(y));
        for (int i = 0; i < 12; ++i)
            row[random.bounded(kWidth)] = 0xff000000 | random.bounded(0x606060);
    }
    return page;
}

QImage band(int height, quint32 color)
{
    QImage image(kWidth, height, QImage::Format_RGB32);
    image.fill(color);
    // A few marks, so the band is not a flat color.
    for (int y = 0; y < height; ++y)
        reinterpret_cast<quint32 *>(image.scanLine(y))[5 + y % 7] = 0xff202020;
    return image;
}

void paste(QImage &target, const QImage &part, int y)
{
    for (int row = 0; row < part.height(); ++row)
        memcpy(target.scanLine(y + row), part.constScanLine(row), size_t(part.bytesPerLine()));
}

struct Chrome
{
    QImage header;
    QImage footer;
    QImage sidebar;     // fixed at the left, does not scroll
    bool scrollBar = false;
};

// What the region shows with the page scrolled down by `offset` rows.
QImage frameAt(const QImage &page, int offset, const Chrome &chrome = {})
{
    QImage frame = page.copy(0, offset, kWidth, kView);
    if (!chrome.header.isNull())
        paste(frame, chrome.header, 0);
    if (!chrome.footer.isNull())
        paste(frame, chrome.footer, kView - chrome.footer.height());
    if (!chrome.sidebar.isNull()) {
        for (int y = 0; y < kView; ++y)
            memcpy(frame.scanLine(y), chrome.sidebar.constScanLine(y), size_t(chrome.sidebar.width()) * 4);
    }
    if (chrome.scrollBar) {
        const int thumbTop = offset * (kView - 60) / (page.height() - kView);
        for (int y = 0; y < kView; ++y) {
            auto *row = reinterpret_cast<quint32 *>(frame.scanLine(y));
            const bool thumb = y >= thumbTop && y < thumbTop + 60;
            for (int x = kWidth - 16; x < kWidth; ++x)
                row[x] = thumb ? 0xff606060 : 0xffe0e0e0;
        }
    }
    return frame;
}

// A table of contents in columns [x, x + contents.width()) that stays put but
// highlights the section in view: 24 rows tinted, lower down as the page scrolls.
QImage withContents(QImage frame, const QImage &contents, int x, int offset)
{
    const int highlight = offset / 4 % (kView - 50);
    for (int y = 0; y < kView; ++y) {
        auto *row = reinterpret_cast<quint32 *>(frame.scanLine(y)) + x;
        const auto *source = reinterpret_cast<const quint32 *>(contents.constScanLine(y));
        const bool highlighted = y >= highlight && y < highlight + 24;
        for (int i = 0; i < contents.width(); ++i)
            row[i] = highlighted && source[i] != 0xff404040 ? 0xffd8e8ff : source[i];
    }
    return frame;
}

// Something in every column: dark marks on light gray, no two rows alike.
QImage denseImage(int width, int height, quint32 seed)
{
    QImage image(width, height, QImage::Format_RGB32);
    QRandomGenerator random(seed);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x)
            image.setPixel(x, y, random.bounded(4) == 0 ? 0xff404040 : 0xffd0d0d0);
    }
    return image;
}

QImage withoutRightColumns(const QImage &image, int columns)
{
    return image.copy(0, 0, image.width() - columns, image.height());
}

QImage withoutLeftColumns(const QImage &image, int columns)
{
    return image.copy(columns, 0, image.width() - columns, image.height());
}

} // namespace

class TestStitcher : public QObject
{
    Q_OBJECT

private slots:
    void scrollingDownJoinsTheFrames();
    void stickyHeaderStaysOnTopAndFooterMovesToTheEnd();
    void scrollBarDoesNotDisturbMatching();
    void fixedSidebarDoesNotDisturbMatching();
    void jumpingTooFarIsReportedAndRecovers();
    void scrollingUpChangesNothing();
    void blinkingCaretIsNotAScroll();
    void hoverAndSpinnerAreNotAScroll();
    void blankFramesAreUnchanged();
    void stopsAtTheSizeLimit();
    void rejectsFramesOfAnotherSize();
    void tailReturnsTheBottomRows();
    void lateDrawnRowsAreFilledIn();
    void floatingButtonEndsUpOnce();

    void bothWaysDownwardAsBefore();
    void bothWaysUpwardFromTheBottom();
    void wrappedPreviewUsesOriginalPixels();
    void bothWaysFromTheMiddle();
    void bothWaysInsideFarFromTheEnds();
    void bothWaysKeepsHeaderAndFooter();
    void bothWaysLeaveOutScrollBarAndSidebar();
    void bothWaysKeepRepeatingAndBlankColumns();
    void bothWaysJoinIsClearOfAChangingHeader();
    void explainNamesWhatChangesInPlace();
    void changingSidebarDoesNotStopMatching();
    void bothWaysWithRealText();
    void bothWaysFindTheViewAnywhereAfterLosingIt();
    void bothWaysStartOverWhenTheFirstFrameWasNoGood();
    void somethingPlayingInPlaceIsNotLost();
    void bothWaysLeaveOutAChangingSidebar();
    void bothWaysShareTheSizeLimit();
    void tracksViewAcrossBothEnds();
    void firstJumpPreservesOriginal();
    void lastFrameFinishesLoading();
    void changingBarsStayAtTheEnds();
    void slightColorChangesStillScroll();
    void repeatedRowsNeedDistinctEvidence();
    void commentFeed_data();
    void commentFeed();
    void scrollingPastVideo_data();
    void scrollingPastVideo();
    void videoWithIntermediateFrame();
    void fixedBrowserBarAroundVideo();
    void movingSceneWithSparseEdges();
    void cameraPanInsideComments();
    void unrelatedPlayingVideos();
    void unrelatedThreadsDoNotMatch();
    void tinyStepsKeepStickyTitleOnce();
    void changingTextRendering();
    void ambiguousLuminance();
    void brightnessPreservesIdentifiers();
    void framesMayHavePaddedRows();

    void grabberReturnsTheRequestedRegion();
    void grabberReleasesItsGdiObjects();
};

void TestStitcher::scrollingDownJoinsTheFrames()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 0)), Outcome::Started);
    QCOMPARE(stitcher.push(frameAt(page, 37)), Outcome::Appended);
    QCOMPARE(stitcher.lastAdded(), 37);
    QCOMPARE(stitcher.push(frameAt(page, 37)), Outcome::Unchanged);
    QCOMPARE(stitcher.push(frameAt(page, 150)), Outcome::Appended);
    QCOMPARE(stitcher.push(frameAt(page, 151)), Outcome::Appended);
    QCOMPARE(stitcher.lastAdded(), 1);
    QCOMPARE(stitcher.push(frameAt(page, 400)), Outcome::Appended);
    QCOMPARE(stitcher.push(frameAt(page, 660)), Outcome::Appended);   // only 40 rows overlap

    QCOMPARE(stitcher.height(), 660 + kView);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 660 + kView));
}

void TestStitcher::stickyHeaderStaysOnTopAndFooterMovesToTheEnd()
{
    const QImage page = makePage(2000);
    const Chrome chrome{band(30, 0xff3070c0), band(20, 0xffc07030)};
    Stitcher stitcher;
    for (int offset : {0, 90, 200, 330, 500})
        QVERIFY(stitcher.push(frameAt(page, offset, chrome)) != Outcome::Lost);

    QImage expected = page.copy(0, 0, kWidth, 500 + kView);
    paste(expected, chrome.header, 0);
    paste(expected, chrome.footer, expected.height() - chrome.footer.height());
    QCOMPARE(stitcher.height(), expected.height());
    QCOMPARE(stitcher.image(), expected);
}

void TestStitcher::scrollBarDoesNotDisturbMatching()
{
    const QImage page = makePage(3000);
    Chrome chrome;
    chrome.scrollBar = true;
    Stitcher stitcher;
    for (int offset : {0, 120, 240, 360, 480, 700})
        QVERIFY(stitcher.push(frameAt(page, offset, chrome)) != Outcome::Lost);

    QCOMPARE(stitcher.height(), 700 + kView);
    QCOMPARE(withoutRightColumns(stitcher.image(), 16), withoutRightColumns(page.copy(0, 0, kWidth, 700 + kView), 16));
}

// A selection wider than the scrolling part, e.g. a whole browser window with a
// navigation bar on the left that stays put.
void TestStitcher::fixedSidebarDoesNotDisturbMatching()
{
    const QImage page = makePage(2000);
    Chrome chrome;
    chrome.sidebar = makePage(kView, 7).copy(0, 0, 80, kView);
    Stitcher stitcher;
    for (int offset : {0, 70, 160, 300, 450})
        QCOMPARE(stitcher.push(frameAt(page, offset, chrome)), offset == 0 ? Outcome::Started : Outcome::Appended);

    QCOMPARE(stitcher.height(), 450 + kView);
    QCOMPARE(withoutLeftColumns(stitcher.image(), 80), withoutLeftColumns(page.copy(0, 0, kWidth, 450 + kView), 80));
}

void TestStitcher::jumpingTooFarIsReportedAndRecovers()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    stitcher.push(frameAt(page, 0));
    QCOMPARE(stitcher.push(frameAt(page, kView - 5)), Outcome::Lost);    // 5 rows of overlap
    QCOMPARE(stitcher.height(), kView);
    // Scrolling back a little picks up again from the last good frame.
    QCOMPARE(stitcher.push(frameAt(page, 200)), Outcome::Appended);
    QCOMPARE(stitcher.push(frameAt(page, kView - 5)), Outcome::Appended);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 2 * kView - 5));
}

void TestStitcher::scrollingUpChangesNothing()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    stitcher.push(frameAt(page, 0));
    stitcher.push(frameAt(page, 200));
    QCOMPARE(stitcher.push(frameAt(page, 100)), Outcome::ScrolledUp);
    QCOMPARE(stitcher.height(), 200 + kView);
    QCOMPARE(stitcher.push(frameAt(page, 350)), Outcome::Appended);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 350 + kView));
}

void TestStitcher::blinkingCaretIsNotAScroll()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    const QImage frame = frameAt(page, 0);
    stitcher.push(frame);
    QImage withCaret = frame;
    for (int y = 100; y < 116; ++y)
        reinterpret_cast<quint32 *>(withCaret.scanLine(y))[50] = 0xff000000;
    QCOMPARE(stitcher.push(withCaret), Outcome::Unchanged);
    QCOMPARE(stitcher.push(frame), Outcome::Unchanged);
    QCOMPARE(stitcher.height(), kView);
}

void TestStitcher::hoverAndSpinnerAreNotAScroll()
{
    const QImage page = makePage(2000);
    QImage frame = frameAt(page, 0);
    for (int y = 0; y < kView; ++y)     // a blank margin on the left
        memset(frame.scanLine(y), 0xff, 40 * 4);
    Stitcher stitcher;
    stitcher.push(frame);

    // The mouse over a list item: one band of rows changes color across the width.
    QImage hovered = frame;
    for (int y = 100; y < 124; ++y) {
        auto *row = reinterpret_cast<quint32 *>(hovered.scanLine(y));
        for (int x = 0; x < kWidth; ++x)
            row[x] ^= 0x00101010;
    }
    QCOMPARE(stitcher.push(hovered), Outcome::Unchanged);

    // A loading spinner in the blank margin, the only thing in its columns.
    for (int step = 0; step < 3; ++step) {
        QImage spinning = frame;
        for (int y = 140; y < 156; ++y) {
            auto *row = reinterpret_cast<quint32 *>(spinning.scanLine(y));
            for (int x = 10; x < 26; ++x)
                row[x] = ((x + y + step) % 3 == 0) ? 0xff2060c0 : 0xffffffff;
        }
        QCOMPARE(stitcher.push(spinning), Outcome::Unchanged);
    }
    QCOMPARE(stitcher.height(), kView);
}

void TestStitcher::blankFramesAreUnchanged()
{
    QImage white(kWidth, kView, QImage::Format_RGB32);
    white.fill(Qt::white);
    QImage grey = white;
    grey.fill(Qt::lightGray);
    Stitcher stitcher;
    QCOMPARE(stitcher.push(white), Outcome::Started);
    QCOMPARE(stitcher.push(grey), Outcome::Unchanged);   // nothing to tell a position by
    QCOMPARE(stitcher.height(), kView);
}

void TestStitcher::stopsAtTheSizeLimit()
{
    const QImage page = makePage(2000);
    Stitcher stitcher(500);
    stitcher.push(frameAt(page, 0));
    QCOMPARE(stitcher.push(frameAt(page, 150)), Outcome::Appended);    // 450 rows
    QCOMPARE(stitcher.push(frameAt(page, 300)), Outcome::Full);        // would be 600
    QCOMPARE(stitcher.push(frameAt(page, 160)), Outcome::Full);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 450));
}

void TestStitcher::rejectsFramesOfAnotherSize()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    stitcher.push(frameAt(page, 0));
    QCOMPARE(stitcher.push(page.copy(0, 50, kWidth - 1, kView)), Outcome::WrongSize);
    QCOMPARE(stitcher.push(QImage()), Outcome::WrongSize);
}

void TestStitcher::tailReturnsTheBottomRows()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    QVERIFY(stitcher.tail(10).isNull());
    stitcher.push(frameAt(page, 0));
    stitcher.push(frameAt(page, 100));
    QCOMPARE(stitcher.tail(50), page.copy(0, 100 + kView - 50, kWidth, 50));
    QCOMPARE(stitcher.tail(5000).height(), 100 + kView);
}

// A page still rendering while scrolling fast shows blank rows at the bottom for a
// moment; the next frame, which shows them drawn, replaces them.
void TestStitcher::lateDrawnRowsAreFilledIn()
{
    const QImage page = makePage(2000);
    Stitcher stitcher;
    stitcher.push(frameAt(page, 0));
    QImage halfDrawn = frameAt(page, 100);
    for (int y = kView - 40; y < kView; ++y)
        memset(halfDrawn.scanLine(y), 0xff, size_t(kWidth) * 4);
    QCOMPARE(stitcher.push(halfDrawn), Outcome::Appended);
    QCOMPARE(stitcher.push(frameAt(page, 150)), Outcome::Appended);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 150 + kView));
}

// A "back to top" button floats at the same screen spot while the page scrolls under
// it: it must not be stamped into the long image at every step.
void TestStitcher::floatingButtonEndsUpOnce()
{
    const QImage page = makePage(2000);
    const QImage button = band(30, 0xff3070c0).copy(0, 0, 30, 30);
    const auto withButton = [&](QImage frame) {
        for (int y = 0; y < 30; ++y)
            memcpy(frame.scanLine(250 + y) + 300 * 4, button.constScanLine(y), 30 * 4);
        return frame;
    };
    Stitcher stitcher;
    for (int offset : {0, 60, 120, 180})
        QVERIFY(stitcher.push(withButton(frameAt(page, offset))) != Outcome::Lost);

    QImage expected = page.copy(0, 0, kWidth, 180 + kView);
    for (int y = 0; y < 30; ++y)
        memcpy(expected.scanLine(180 + 250 + y) + 300 * 4, button.constScanLine(y), 30 * 4);
    QCOMPARE(stitcher.image(), expected);
}

void TestStitcher::bothWaysDownwardAsBefore()
{
    const QImage page = makePage(2000);
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 0)), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 120)), Both::GrewDown);
    QCOMPARE(stitcher.push(frameAt(page, 120)), Both::Unchanged);
    QCOMPARE(stitcher.push(frameAt(page, 380)), Both::GrewDown);
    QCOMPARE(stitcher.push(frameAt(page, 380 + kView - 5)), Both::Lost);
    QCOMPARE(stitcher.push(frameAt(page, 500)), Both::GrewDown);
    QCOMPARE(stitcher.height(), 500 + kView);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 500 + kView));
}

void TestStitcher::bothWaysUpwardFromTheBottom()
{
    const QImage page = makePage(2000);
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 900)), Both::Started);
    for (int offset : {820, 700, 560, 400})
        QCOMPARE(stitcher.push(frameAt(page, offset)), Both::GrewUp);
    QCOMPARE(stitcher.push(frameAt(page, 450)), Both::Inside);
    QCOMPARE(stitcher.image(), page.copy(0, 400, kWidth, 900 + kView - 400));

    bool atTop = false;
    QCOMPARE(stitcher.newestEnd(50, &atTop), page.copy(0, 400, kWidth, 50));
    QVERIFY(atTop);
}

void TestStitcher::wrappedPreviewUsesOriginalPixels()
{
    const QImage page = makePage(2000);
    ScrollStitcher capture;
    QCOMPARE(capture.push(frameAt(page, 800)), Both::Started);
    QCOMPARE(capture.push(frameAt(page, 680)), Both::GrewUp);
    const QImage source = page.copy(0, 680, kWidth, 420);
    const auto scaled = capture.preview(0, 420, QSize(200, 210));
    const auto original = capture.preview(0, 420, source.size());
    QCOMPARE(capture.push(frameAt(page, 580)), Both::GrewUp);
    QCOMPARE(capture.push(frameAt(page, 815)), Both::GrewDown);
    QCOMPARE(original, source);
    QCOMPARE(scaled, source.scaled(200, 210, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    QCOMPARE(capture.preview(40, 240, QSize(200, 200)),
             capture.slice(40, 240).scaled(200, 200, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    QVERIFY(capture.preview(20, 0, QSize(100, 100)).isNull());
}

void TestStitcher::bothWaysFromTheMiddle()
{
    const QImage page = makePage(2000);
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 600)), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 700)), Both::GrewDown);
    QCOMPARE(stitcher.push(frameAt(page, 850)), Both::GrewDown);
    QCOMPARE(stitcher.push(frameAt(page, 760)), Both::Inside);     // back up, still captured
    QCOMPARE(stitcher.push(frameAt(page, 650)), Both::Inside);
    QCOMPARE(stitcher.push(frameAt(page, 550)), Both::GrewUp);     // above where it started
    QCOMPARE(stitcher.push(frameAt(page, 420)), Both::GrewUp);
    QCOMPARE(stitcher.push(frameAt(page, 300)), Both::GrewUp);
    QCOMPARE(stitcher.push(frameAt(page, 330)), Both::Inside);
    QCOMPARE(stitcher.push(frameAt(page, 520)), Both::Inside);
    QCOMPARE(stitcher.push(frameAt(page, 800)), Both::Inside);
    QCOMPARE(stitcher.push(frameAt(page, 950)), Both::GrewDown);   // and below again

    QCOMPARE(stitcher.height(), 950 + kView - 300);
    QCOMPARE(stitcher.image(), page.copy(0, 300, kWidth, 950 + kView - 300));
    bool atTop = true;
    QCOMPARE(stitcher.newestEnd(40, &atTop), page.copy(0, 950 + kView - 40, kWidth, 40));
    QVERIFY(!atTop);
}

// Back in the middle of a long capture, neither end overlaps the view; it is followed
// frame by frame. A jump further than a view within what was captured is found in
// the long image; one past the end, where nothing was captured, is lost.
void TestStitcher::bothWaysInsideFarFromTheEnds()
{
    const QImage page = makePage(3000);
    ScrollStitcher stitcher;
    for (int offset = 0; offset <= 1500; offset += 150)
        QVERIFY(stitcher.push(frameAt(page, offset)) != Both::Lost);
    for (int offset = 1350; offset >= 800; offset -= 110)
        QCOMPARE(stitcher.push(frameAt(page, offset)), Both::Inside);
    QCOMPARE(stitcher.push(frameAt(page, 300)), Both::Inside);     // jumped further than a view
    QCOMPARE(stitcher.push(frameAt(page, 2200)), Both::Lost);      // past the end
    QCOMPARE(stitcher.push(frameAt(page, 1450)), Both::Inside);    // near the bottom end again
    QCOMPARE(stitcher.push(frameAt(page, 1600)), Both::GrewDown);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 1600 + kView));
}

void TestStitcher::bothWaysKeepsHeaderAndFooter()
{
    const QImage page = makePage(2000);
    const Chrome chrome{band(30, 0xff3070c0), band(20, 0xffc07030)};
    ScrollStitcher stitcher;
    for (int offset : {600, 700, 800, 690, 560, 400})
        QVERIFY(stitcher.push(frameAt(page, offset, chrome)) != Both::Lost);

    QImage expected = page.copy(0, 400, kWidth, 800 + kView - 400);
    paste(expected, chrome.header, 0);
    paste(expected, chrome.footer, expected.height() - chrome.footer.height());
    QCOMPARE(stitcher.height(), expected.height());
    QCOMPARE(stitcher.image(), expected);
}

// The long image leaves out a scroll bar at the right (its thumb moves, but not with
// the content) and a fixed sidebar at the left, which would otherwise leave a slice
// of themselves at every join; in both directions.
void TestStitcher::bothWaysLeaveOutScrollBarAndSidebar()
{
    const QImage page = makePage(3000);
    Chrome chrome;
    chrome.scrollBar = true;
    chrome.sidebar = QImage(80, kView, QImage::Format_RGB32);     // icons and text in every column
    QRandomGenerator random(7);
    for (int y = 0; y < kView; ++y) {
        for (int x = 0; x < 80; ++x)
            chrome.sidebar.setPixel(x, y, random.bounded(4) == 0 ? 0xff404040 : 0xffd0d0d0);
    }
    ScrollStitcher stitcher;
    for (int offset : {900, 1000, 1150, 1080, 900, 760, 600})
        QVERIFY(stitcher.push(frameAt(page, offset, chrome)) != Both::Lost);

    QCOMPARE(stitcher.firstColumn(), 80);
    QCOMPARE(stitcher.width(), kWidth - 80 - 16);
    QCOMPARE(stitcher.image(), page.copy(80, 600, kWidth - 80 - 16, 1150 + kView - 600));
}

// Columns that look the same after scrolling because every line has the same thing
// there (a bullet, the same first word at a fixed line pitch) and blank margins are
// content: nothing may be left out.
void TestStitcher::bothWaysKeepRepeatingAndBlankColumns()
{
    QImage page = makePage(2000);
    for (int y = 0; y < page.height(); ++y) {
        auto *row = reinterpret_cast<quint32 *>(page.scanLine(y));
        for (int x = 0; x < 40; ++x)    // a blank margin, then the same mark on every line
            row[x] = (x >= 20 && y % 24 >= 4 && y % 24 < 12 && (x + y) % 3 == 0) ? 0xff303030 : 0xffffffff;
        for (int x = kWidth - 30; x < kWidth; ++x)
            row[x] = 0xffffffff;
    }
    ScrollStitcher stitcher;
    for (int offset : {480, 552, 624, 552, 408, 336})      // whole lines of 24 rows
        QVERIFY(stitcher.push(frameAt(page, offset)) != Both::Lost);

    QCOMPARE(stitcher.width(), kWidth);
    QCOMPARE(stitcher.image(), page.copy(0, 336, kWidth, 624 + kView - 336));
}

// A table of contents beside the page stays put but highlights the section in view,
// so its columns change between frames. explain() names them as changed in place.
void TestStitcher::explainNamesWhatChangesInPlace()
{
    const QImage page = makePage(2000);
    const QImage contents = makePage(kView, 9).copy(240, 0, 80, kView);
    const auto frame = [&](int offset) { return withContents(frameAt(page, offset), contents, 240, offset); };
    const QString why = Stitcher::explain(frame(600), frame(700));
    QVERIFY2(why.contains(QStringLiteral("changed in place (left out on a second try): x 240-319")), qPrintable(why));
    QVERIFY2(why.contains(QStringLiteral("it fits")), qPrintable(why));
}

// Such a table of contents next to the text used to spoil every row it crosses, so
// no position fitted. Now it is left out of matching; the image's text is exact.
void TestStitcher::changingSidebarDoesNotStopMatching()
{
    const QImage page = makePage(2000);
    const QImage contents = makePage(kView, 9).copy(240, 0, 80, kView);
    Stitcher stitcher;
    for (int offset : {600, 700, 820, 900, 1000}) {
        QCOMPARE(stitcher.push(withContents(frameAt(page, offset), contents, 240, offset)),
                 offset == 600 ? Outcome::Started : Outcome::Appended);
    }
    QCOMPARE(stitcher.height(), 1000 + kView - 600);
    const QImage image = stitcher.image();
    const QImage expected = page.copy(0, 600, kWidth, 1000 + kView - 600);
    QCOMPARE(image.copy(0, 0, 240, image.height()), expected.copy(0, 0, 240, image.height()));
    QCOMPARE(image.copy(320, 0, kWidth - 320, image.height()), expected.copy(320, 0, kWidth - 320, image.height()));
}

// And at the edge of the region it is left out of the long image, both ways.
void TestStitcher::bothWaysLeaveOutAChangingSidebar()
{
    const QImage page = makePage(2000);
    const QImage contents = denseImage(80, kView, 11);
    ScrollStitcher stitcher;
    for (int offset : {900, 1000, 1150, 1080, 900, 760, 600})
        QVERIFY(stitcher.push(withContents(frameAt(page, offset), contents, kWidth - 80, offset)) != Both::Lost);
    QCOMPARE(stitcher.width(), kWidth - 80);
    QCOMPARE(stitcher.image(), page.copy(0, 600, kWidth - 80, 1150 + kView - 600));
}

// Real text, as tests\scroll-target.ps1 draws it: numbered lines 23 px apart whose
// words repeat, so parts of different lines look alike. Scrolled down, then up past
// the start, as tests\scroll-smoke.ps1 -Scenario Both does. A frame that no longer
// overlaps the bottom end once agreed with it in a few strips of a single line and
// was stitched there, 30 lines too many; it belongs at the top.
void TestStitcher::bothWaysWithRealText()
{
    static const char *const words[] = {"alpha", "bravo", "charlie", "delta", "echo",  "foxtrot", "golf",
                                        "hotel", "india", "juliett", "kilo",    "lima", "mike"};
    constexpr int lines = 300;
    constexpr int pitch = 23;
    QImage page(700, lines * pitch, QImage::Format_RGB32);
    page.fill(Qt::white);
    QPainter painter(&page);
    QFont font(QStringLiteral("Consolas"));
    font.setPixelSize(20);
    painter.setFont(font);
    for (int n = 1; n <= lines; ++n) {
        QString text = QStringLiteral("Line %1  ").arg(n, 4, 10, QLatin1Char('0'));
        for (int j = 0; j < 1 + n % 6; ++j)
            text += QLatin1String(words[(n * 7 + j * 3) % 13]) + QLatin1Char(' ');
        painter.drawText(2, (n - 1) * pitch + 18, text);
    }
    painter.end();
    const QRect region(40, 51, 660, 781);
    const auto frame = [&](int topLine) { return page.copy(region.translated(0, topLine * pitch)); };

    ScrollStitcher stitcher;
    for (int topLine : {150, 156, 165, 171, 162, 153, 144, 135, 126, 132})
        QVERIFY(stitcher.push(frame(topLine)) != Both::Lost);
    QCOMPARE(stitcher.height(), region.height() + (171 - 126) * pitch);
    QCOMPARE(stitcher.image(), page.copy(region.left(), region.top() + 126 * pitch, region.width(),
                                         region.height() + (171 - 126) * pitch));
}

// A fling far past the bottom end, then back into the middle, far from both ends and
// from the last frame placed: it is found in the long image, and scrolling on from
// there reaches the end and stitches on.
void TestStitcher::bothWaysFindTheViewAnywhereAfterLosingIt()
{
    const QImage page = makePage(4000);
    ScrollStitcher stitcher;
    for (int offset = 0; offset <= 1500; offset += 150)
        QVERIFY(stitcher.push(frameAt(page, offset)) != Both::Lost);
    QCOMPARE(stitcher.push(frameAt(page, 2400)), Both::Lost);
    QCOMPARE(stitcher.push(frameAt(page, 2650)), Both::Lost);
    QCOMPARE(stitcher.push(frameAt(page, 700)), Both::Inside);
    for (int offset = 850; offset <= 2500; offset += 150)
        QVERIFY(stitcher.push(frameAt(page, offset)) != Both::Lost);
    QCOMPARE(stitcher.push(frameAt(page, 2650)), Both::GrewDown);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 2650 + kView));
}

// The first frame was grabbed while the page was still being drawn: nothing after it
// fits, but as nothing was added yet the capture starts over from the next frame.
void TestStitcher::bothWaysStartOverWhenTheFirstFrameWasNoGood()
{
    const QImage page = makePage(2000);
    QImage halfDrawn = frameAt(page, 400);
    for (int y = 60; y < kView; ++y)
        std::memset(halfDrawn.scanLine(y), 0xff, size_t(halfDrawn.bytesPerLine()));
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(halfDrawn), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 400)), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 520)), Both::GrewDown);
    QCOMPARE(stitcher.image(), page.copy(0, 400, kWidth, 120 + kView));
}

// A video playing in part of the region changes it in place: no scroll, not lost.
// Scrolling with something smaller playing (a spinner) stitches as usual, everywhere
// but in its box: the rows it crosses may disagree.
void TestStitcher::somethingPlayingInPlaceIsNotLost()
{
    const QImage page = makePage(2000);
    const auto playing = [&](int offset, int rows, quint32 seed) {
        QImage frame = frameAt(page, offset);
        QRandomGenerator random(seed);
        for (int y = 100; y < 100 + rows; ++y) {
            auto *row = reinterpret_cast<quint32 *>(frame.scanLine(y));
            for (int x = 60; x < 120; ++x)
                row[x] = 0xff000000 | random.bounded(0x1000000);
        }
        return frame;
    };
    ScrollStitcher video;
    QCOMPARE(video.push(playing(400, 100, 1)), Both::Started);
    QCOMPARE(video.push(playing(400, 100, 2)), Both::Unchanged);
    QCOMPARE(video.push(playing(400, 100, 3)), Both::Unchanged);

    ScrollStitcher spinner;
    QCOMPARE(spinner.push(playing(400, 20, 1)), Both::Started);
    QCOMPARE(spinner.push(playing(400, 20, 2)), Both::Unchanged);
    QCOMPARE(spinner.push(playing(520, 20, 3)), Both::GrewDown);
    QCOMPARE(spinner.push(playing(640, 20, 4)), Both::GrewDown);
    const QImage image = spinner.image();
    QCOMPARE(image.height(), 240 + kView);
    const QImage expected = page.copy(0, 400, kWidth, 240 + kView);
    QCOMPARE(image.copy(120, 0, kWidth - 120, image.height()), expected.copy(120, 0, kWidth - 120, image.height()));
}

// The header's bottom rows change once the page has scrolled (a shadow appears), so
// the first upward step misjudges the header as shorter than it is. None of the first
// frame's header may end up inside the image.
void TestStitcher::bothWaysJoinIsClearOfAChangingHeader()
{
    const QImage page = makePage(2000);
    const QImage plain = band(30, 0xff3070c0);
    QImage shadowed = plain;
    for (int y = 22; y < 30; ++y)
        reinterpret_cast<quint32 *>(shadowed.scanLine(y))[200] = 0xff102040;
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 600, Chrome{plain})), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 500, Chrome{shadowed})), Both::GrewUp);
    QCOMPARE(stitcher.push(frameAt(page, 400, Chrome{shadowed})), Both::GrewUp);

    QImage expected = page.copy(0, 400, kWidth, 600 + kView - 400);
    paste(expected, shadowed, 0);
    QCOMPARE(stitcher.image(), expected);
}

void TestStitcher::tracksViewAcrossBothEnds()
{
    const QImage page = makePage(6000);
    ScrollStitcher capture;
    int first = 1800, last = first;
    for (int offset : {1800, 1650, 1510, 1380, 1210, 1090, 940, 760, 590, 405, 269, 113,
                       944, 1332, 1697, 1824, 1995, 2124, 2305, 2500, 2687, 529, 267, 102, 50}) {
        const auto result = capture.push(frameAt(page, offset));
        QVERIFY2(result != Both::Lost, qPrintable(QString::number(offset)));
        first = qMin(first, offset);
        last = qMax(last, offset);
        QCOMPARE(capture.position(), offset - first);
        QCOMPARE(capture.height(), last - first + kView);
        QCOMPARE(capture.slice(capture.position(), kView), frameAt(page, offset));
    }
    QCOMPARE(capture.push(frameAt(page, 5400)), Both::Lost);
    QCOMPARE(capture.position(), 0);
    QCOMPARE(capture.push(frameAt(page, 1831)), Both::Inside);
    QCOMPARE(capture.position(), 1831 - first);
    QCOMPARE(capture.image(), page.copy(0, first, kWidth, last - first + kView));
}

void TestStitcher::bothWaysShareTheSizeLimit()
{
    const QImage page = makePage(2000);
    ScrollStitcher stitcher(700);
    stitcher.push(frameAt(page, 500));
    QCOMPARE(stitcher.push(frameAt(page, 650)), Both::GrewDown);   // 450 rows
    QCOMPARE(stitcher.push(frameAt(page, 520)), Both::Inside);
    QCOMPARE(stitcher.push(frameAt(page, 400)), Both::GrewUp);     // 550
    QCOMPARE(stitcher.push(frameAt(page, 300)), Both::GrewUp);     // 650
    QCOMPARE(stitcher.push(frameAt(page, 200)), Both::Full);       // would be 750
    QCOMPARE(stitcher.height(), 650);
    QCOMPARE(stitcher.image(), page.copy(0, 300, kWidth, 650));
}

void TestStitcher::lastFrameFinishesLoading()
{
    const QImage page = makePage(2000);
    for (const int delta : {-120, 120}) {
        ScrollStitcher stitcher;
        stitcher.push(frameAt(page, 500));
        const QImage last = frameAt(page, 500 + delta);
        QImage partial = last;
        const int first = delta < 0 ? 0 : kView - 50;
        std::memset(partial.scanLine(first), 0xff, 50 * partial.bytesPerLine());
        QCOMPARE(stitcher.push(partial), delta < 0 ? Both::GrewUp : Both::GrewDown);
        QCOMPARE(stitcher.push(last), Both::Refreshed);
        QCOMPARE(stitcher.image(), page.copy(0, qMin(500, 500 + delta), kWidth, kView + 120));
    }
}

void TestStitcher::firstJumpPreservesOriginal()
{
    const QImage page = makePage(2000);
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 0)), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 550)), Both::Lost);
    QCOMPARE(stitcher.image(), frameAt(page, 0));
    for (int offset : {200, 400, 550})
        QCOMPARE(stitcher.push(frameAt(page, offset)), Both::GrewDown);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth, 550 + kView));
}

void TestStitcher::changingBarsStayAtTheEnds()
{
    const QImage page = denseImage(kWidth, 2000, 12);
    const auto frame = [&](int offset) {
        // A title and footer that update while reading, e.g. a progress indicator.
        return frameAt(page, offset, Chrome{denseImage(kWidth, 42, offset),
                                           denseImage(kWidth, 30, offset + 7)});
    };
    ScrollStitcher stitcher;
    for (int offset : {500, 620, 730, 600, 450, 320})
        QVERIFY(stitcher.push(frame(offset)) != Both::Lost);
    QImage expected = page.copy(0, 320, kWidth, 730 + kView - 320);
    paste(expected, frame(320).copy(0, 0, kWidth, 42), 0);
    paste(expected, frame(730).copy(0, kView - 30, kWidth, 30), expected.height() - 30);
    QCOMPARE(stitcher.image(), expected);
}

void TestStitcher::slightColorChangesStillScroll()
{
    const QImage page = denseImage(kWidth, 2000, 18);
    const auto frame = [&](int offset) {
        QImage image = frameAt(page, offset);
        for (int y = 0; y < image.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x)
                row[x] += ((x + y + offset / 10) % 5) * 0x010101;
        }
        return image;
    };
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frame(500)), Both::Started);
    QCOMPARE(stitcher.push(frame(620)), Both::GrewDown);
    QCOMPARE(stitcher.push(frame(400)), Both::GrewUp);
    QCOMPARE(stitcher.push(frame(1200)), Both::Lost);
    QImage image = stitcher.image();
    QCOMPARE(image.size(), QSize(kWidth, 520));
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x)
            QCOMPARE(image.pixel(x, y) & 0xf0f0f0, page.pixel(x, 400 + y) & 0xf0f0f0);
    }
}

namespace {

using CommentFeed::commentPage;
using CommentFeed::kFeedHeight;
using CommentFeed::kFeedWidth;
using CommentFeed::videoFrame;

QImage commentFrame(const QImage &page, int offset, int phase, bool dark)
{
    QImage frame = page.copy(0, offset, kFeedWidth, kFeedHeight);
    QPainter p(&frame);
    // Two neighbouring cards cross-fade while the pointer changes target.
    const int hover = (offset + 260) / 136 * 136 - offset;
    const QColor tint = dark ? Qt::white : Qt::black;
    for (int y : {hover - 136, hover}) {
        QColor fill = tint;
        fill.setAlpha(6 + phase % 8);
        p.fillRect(0, y, kFeedWidth, 136, fill);
    }
    // A small playing clip and counters, independent of the scroll.
    p.drawImage(345, 305, denseImage(235, 144, phase));
    p.setPen(QColor("#617ca2"));
    for (int y = 113 - offset % 136; y < kFeedHeight; y += 136)
        p.drawText(526, y, QString::number(100 + phase));
    p.fillRect(0, 0, kFeedWidth, 46, QColor(35 + phase % 10, 54, 71));
    p.setPen(Qt::white);
    p.drawText(16, 28, QStringLiteral("Comments"));
    p.end();
    return frame;
}

} // namespace

void TestStitcher::commentFeed_data()
{
    QTest::addColumn<bool>("dark");
    QTest::newRow("light") << false;
    QTest::newRow("dark") << true;
}

void TestStitcher::commentFeed()
{
    QFETCH(bool, dark);
    const QImage page = commentPage(372, dark);
    ScrollStitcher stitcher;
    int phase = 0;
    const auto push = [&](int offset) {
        const QImage frame = commentFrame(page, offset, ++phase, dark);
        const auto result = stitcher.push(frame);
        if (result == Both::Lost && offset != 4020)
            qDebug().noquote() << offset << stitcher.explain(frame);
        return result;
    };
    QCOMPARE(push(600), Both::Started);
    const auto idle = push(600);
    for (int offset : {601, 603, 608, 625, 662, 731, 829, 945, 1008})
        QCOMPARE(push(offset), Both::GrewDown);
    for (int offset : {991, 922, 775, 640})
        QCOMPARE(push(offset), Both::Inside);
    for (int offset : {587, 545, 444, 390})
        QCOMPARE(push(offset), Both::GrewUp);
    for (int offset : {498, 620, 758, 897, 972})
        QCOMPARE(push(offset), Both::Inside);
    for (int offset = 1050; offset <= 2400; offset += 135)
        QCOMPARE(push(offset), Both::GrewDown);
    QCOMPARE(push(4020), Both::Lost);
    QCOMPARE(push(1390), Both::Inside);
    QCOMPARE(push(2379), Both::Inside);
    QCOMPARE(push(2421), Both::GrewDown);
    QCOMPARE(idle, Both::Unchanged);
    const QImage image = stitcher.image();
    QCOMPARE(image.size(), QSize(kFeedWidth, 2421 - 390 + kFeedHeight));
    // Horizontal separators must stay on the exact document rows. Both
    // hover tints preserve their contrast against the background.
    for (int y = 46; y < image.height(); ++y) {
        const int gray = qGray(image.pixel(8, y));
        QCOMPARE(gray > 100 && gray < 165, (390 + y) % 136 == 135);
    }
}

void TestStitcher::scrollingPastVideo_data()
{
    QTest::addColumn<bool>("dark");
    QTest::addColumn<int>("step");
    QTest::newRow("light-pixel") << false << 1;
    QTest::newRow("dark-small") << true << 12;
    QTest::newRow("light-wheel") << false << 85;
    QTest::newRow("dark-wheel") << true << 96;
    QTest::newRow("stationary") << true << 0;
}

void TestStitcher::scrollingPastVideo()
{
    QFETCH(bool, dark);
    QFETCH(int, step);
    const QImage page = commentPage(123, dark);
    ScrollStitcher stitcher;
    int phase = 0;
    const auto push = [&](int offset) {
        const auto frame = videoFrame(page, offset, ++phase, dark);
        const auto result = stitcher.push(frame);
        if (result == Both::Lost)
            qDebug().noquote() << offset << stitcher.explain(frame);
        return result;
    };
    const int start = 694;
    QCOMPARE(push(start), Both::Started);
    for (int i = 1; i <= 6; ++i) {
        QCOMPARE(push(start + step * i), step ? Both::GrewDown : Both::Unchanged);
        QCOMPARE(stitcher.position(), step * i);
    }
    for (int i = 5; i >= -2; --i)
        QCOMPARE(push(start + step * i), !step ? Both::Unchanged : i < 0 ? Both::GrewUp : Both::Inside);
    for (int i = -1; i <= 7; ++i)
        QCOMPARE(push(start + step * i), !step ? Both::Unchanged : i > 6 ? Both::GrewDown : Both::Inside);
    const auto image = stitcher.image();
    QCOMPARE(image.size(), QSize(kFeedWidth, kFeedHeight + step * 9));
    for (int y = 46; y < image.height(); ++y) {
        const int gray = qGray(image.pixel(8, y));
        QCOMPARE(gray > 100 && gray < 165, (start - 2 * step + y) % 136 == 135);
    }
}

void TestStitcher::videoWithIntermediateFrame()
{
    for (bool dark : {false, true}) {
        const QImage page = commentPage(148, dark);
        // At the ends of this move, the overlap is almost entirely video.
        // A frame halfway through has enough visible text on either side.
        for (int start : {556, 569, 582, 595, 608, 634}) {
            ScrollStitcher capture;
            QCOMPARE(capture.push(videoFrame(page, start, 1, dark)), Both::Started);
            const QImage middle = videoFrame(page, start + 72, 2, dark);
            QCOMPARE(capture.push(videoFrame(page, start + 145, 3, dark), middle), Both::GrewDown);
            QCOMPARE(capture.lastAdded(), 145);
            QCOMPARE(capture.position(), 145);
            QCOMPARE(capture.push(videoFrame(page, start, 4, dark), middle), Both::Inside);
            QCOMPARE(capture.position(), 0);
            QCOMPARE(capture.height(), kFeedHeight + 145);
        }
    }
}

void TestStitcher::fixedBrowserBarAroundVideo()
{
    const QImage page = commentPage(148, true);
    const QImage toolbar = denseImage(kFeedWidth, 106, 15);
    const auto frame = [&](int y, int phase) {
        const QImage feed = videoFrame(page, y, phase, true);
        QImage result(kFeedWidth, kFeedHeight + toolbar.height(), QImage::Format_RGB32);
        paste(result, toolbar, 0);
        paste(result, feed, toolbar.height());
        return result;
    };
    ScrollStitcher capture;
    QCOMPARE(capture.push(frame(680, 1)), Both::Started);
    int phase = 1;
    for (int y : {681, 694, 710, 749})
        QCOMPARE(capture.push(frame(y, ++phase)), Both::GrewDown);
    QCOMPARE(capture.push(frame(710, ++phase)), Both::Inside);
    QCOMPARE(capture.push(frame(662, ++phase)), Both::GrewUp);
    const auto image = capture.image();
    QCOMPARE(image.height(), kFeedHeight + toolbar.height() + 87);
    QCOMPARE(image.copy(toolbar.rect()), toolbar);
}

void TestStitcher::movingSceneWithSparseEdges()
{
    const auto page = commentPage(148, true);
    // A panning camera with mostly smooth colors. Only a narrow part of
    // the video has many contours, and the player controls stay visible.
    const auto frame = [&](int offset, int phase) {
        QImage result = videoFrame(page, offset, phase, true);
        QPainter p(&result);
        p.setClipRect(0, 46, kFeedWidth, kFeedHeight - 46);
        const int start = 816 - offset;
        for (int y = 0; y < 326; ++y) {
            const int level = 30 + y / 4 + (phase % 5) * 12;
            p.fillRect(72, start + y, 528, 1, QColor(level, level + 12, level + 36));
        }
        p.drawImage(90 + phase % 6 * 28, start, denseImage(200, 300, 511));
        p.fillRect(72, start + 300, 528, 26, QColor("#212329"));
        p.setPen(Qt::white);
        p.drawText(84, start + 319, QStringLiteral("Play   %1").arg(phase));
        p.end();
        return result;
    };
    ScrollStitcher capture;
    QCOMPARE(capture.push(frame(670, 1)), Both::Started);
    QCOMPARE(capture.push(frame(670, 2)), Both::Unchanged);
    int phase = 2;
    for (int y : {671, 686, 713, 750, 797, 864}) {
        QCOMPARE(capture.push(frame(y, ++phase)), Both::GrewDown);
        QCOMPARE(capture.position(), y - 670);
    }
    QCOMPARE(capture.push(frame(791, ++phase)), Both::Inside);
    QCOMPARE(capture.height(), kFeedHeight + 194);
}

void TestStitcher::cameraPanInsideComments()
{
    const QImage page = commentPage(426, false);
    const QImage scene = denseImage(528, 600, 215);
    const auto view = [&](int offset, int camera) {
        QImage frame = page.copy(0, offset, kFeedWidth, kFeedHeight);
        QPainter p(&frame);
        p.drawImage(72, 816 - offset, scene, 0, camera, 528, 300);
        p.end();
        return frame;
    };
    ScrollStitcher capture;
    QCOMPARE(capture.push(view(651, 0)), Both::Started);
    QCOMPARE(capture.push(view(674, 0)), Both::GrewDown);
    // The player pans up while the same comments remain visible around it.
    QCOMPARE(capture.push(view(674, 8)), Both::Unchanged);
    QCOMPARE(capture.push(view(674, 16)), Both::Unchanged);
    QCOMPARE(capture.position(), 23);
    QCOMPARE(capture.push(view(706, 32)), Both::GrewDown);
    QCOMPARE(capture.position(), 55);
    QCOMPARE(capture.height(), kFeedHeight + 55);
    // Opposite directions must not reverse the document's growth.
    QCOMPARE(capture.push(view(722, 0)), Both::GrewDown);
    QCOMPARE(capture.position(), 71);
    QCOMPARE(capture.push(view(702, 32)), Both::Inside);
    QCOMPARE(capture.position(), 51);
    QCOMPARE(capture.height(), kFeedHeight + 71);
    const auto image = capture.image();
    QCOMPARE(image.copy(0, 0, 72, image.height()), page.copy(0, 651, 72, image.height()));
}

void TestStitcher::unrelatedPlayingVideos()
{
    const auto pageA = commentPage(7, false);
    const auto pageB = commentPage(113, false);
    ScrollStitcher stitcher;
    const auto original = videoFrame(pageA, 682, 1, false);
    QCOMPARE(stitcher.push(original), Both::Started);
    for (int pos : {683, 712, 772, 894})
        QCOMPARE(stitcher.push(videoFrame(pageB, pos, 2, false)), Both::Lost);
    QCOMPARE(stitcher.image(), original);
    QCOMPARE(stitcher.position(), 0);
}

void TestStitcher::unrelatedThreadsDoNotMatch()
{
    const QImage a = commentPage(123, false);
    const QImage b = commentPage(321, false);
    ScrollStitcher stitcher;
    const QImage first = commentFrame(a, 600, 1, false);
    QCOMPARE(stitcher.push(first), Both::Started);
    for (int offset : {605, 640, 709, 932, 1201})
        QCOMPARE(stitcher.push(commentFrame(b, offset, 4, false)), Both::Lost);
    QCOMPARE(stitcher.image(), first);
}

// Different subpixel colors, small changes to the brightness of every
// glyph and changing text smoothing. Layout and row position are fixed.
static QImage rasterized(const QImage &page, int offset, int phase)
{
    QImage result = page.copy(0, offset, page.width(), 320);
    for (int y = 0; y < result.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < result.width(); ++x) {
            const int base = qRed(row[x]);
            const int tint = (x * 13 + y * 17 + phase * 43) % 61 - 30;
            const int delta = ((x ^ y ^ phase) & 3) - 1;
            row[x] = qRgb(base + tint, base - tint, base + delta);
        }
    }
    return result;
}

void TestStitcher::changingTextRendering()
{
    QImage page(512, 3600, QImage::Format_RGB32);
    QRandomGenerator rng(153);
    for (int y = 0; y < page.height(); ++y) {
        for (int x = 0; x < page.width(); ++x) {
            const int gray = 110 + rng.bounded(30);
            page.setPixel(x, y, qRgb(gray, gray, gray));
        }
    }
    ScrollStitcher stitcher;
    int phase = 0;
    const auto push = [&](int y) { return stitcher.push(rasterized(page, y, ++phase)); };
    QCOMPARE(push(500), Both::Started);
    QCOMPARE(push(503), Both::GrewDown);
    QCOMPARE(push(639), Both::GrewDown);
    QCOMPARE(push(610), Both::Inside);
    QCOMPARE(push(437), Both::GrewUp);
    QCOMPARE(push(437), Both::Unchanged);
    QCOMPARE(push(3010), Both::Lost);
    QCOMPARE(push(523), Both::Inside);
    QCOMPARE(push(672), Both::GrewDown);
    const auto image = stitcher.image();
    QCOMPARE(image.size(), QSize(512, 555));
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb px = image.pixel(x, y);
            QCOMPARE((qRed(px) + qGreen(px)) / 2, qRed(page.pixel(x, y + 437)));
        }
    }
}

void TestStitcher::ambiguousLuminance()
{
    QImage page(512, 1500, QImage::Format_RGB32);
    QRandomGenerator rng(12);
    for (int y = 0; y < page.height(); ++y) {
        if (y >= 36) {
            std::memcpy(page.scanLine(y), page.constScanLine(y % 36), page.bytesPerLine());
            continue;
        }
        for (int x = 0; x < page.width(); ++x) {
            const int gray = 110 + rng.bounded(30);
            page.setPixel(x, y, qRgb(gray, gray, gray));
        }
    }
    ScrollStitcher stitcher;
    const QImage first = rasterized(page, 30, 0);
    stitcher.push(first);
    QCOMPARE(stitcher.push(rasterized(page, 829, 7)), Both::Lost);
    QCOMPARE(stitcher.image(), first);
}

void TestStitcher::brightnessPreservesIdentifiers()
{
    // Two non-overlapping lists share their whole layout. A narrow badge
    // on the left is the only thing that separates their identities.
    QImage page(512, 1200, QImage::Format_RGB32);
    QRandomGenerator random(907);
    for (int y = 0; y < 800; ++y) {
        for (int x = 0; x < page.width(); ++x) {
            const int gray = 110 + random.bounded(30);
            page.setPixel(x, y, qRgb(gray, gray, gray));
        }
    }
    for (int y = 0; y < 400; ++y) {
        std::memcpy(page.scanLine(800 + y), page.constScanLine(y), page.bytesPerLine());
        for (int x = 12; x < 32; ++x)
            page.setPixel(x, y + 800, qRgb(172, 172, 172));
    }
    ScrollStitcher capture;
    capture.push(rasterized(page, 0, 2));
    QCOMPARE(capture.push(rasterized(page, 829, 6)), Both::Lost);
    QCOMPARE(capture.position(), 0);
    QCOMPARE(capture.height(), 320);
}

void TestStitcher::tinyStepsKeepStickyTitleOnce()
{
    const QImage page = commentPage(27, false);
    ScrollStitcher stitcher;
    for (int i = 0; i <= 60; ++i) {
        const QImage frame = commentFrame(page, 130 + i, i, false);
        QCOMPARE(stitcher.push(frame), i ? Both::GrewDown : Both::Started);
    }
    const QImage result = stitcher.image();
    QCOMPARE(result.size(), QSize(kFeedWidth, kFeedHeight + 60));
    for (int y = 46; y < result.height(); ++y) {
        const int gray = qGray(result.pixel(8, y));
        QVERIFY2(gray > 100, "sticky title leaked into the scrolled content");
        QCOMPARE(gray < 165, (130 + y) % 136 == 135);
    }
}

void TestStitcher::repeatedRowsNeedDistinctEvidence()
{
    QImage page = denseImage(kWidth, 1600, 41);
    for (int y = 48; y < 1600; ++y)
        std::memcpy(page.scanLine(y), page.constScanLine(y % 48), kWidth * 4);
    // Identical cards with one identifying row each.
    for (int y = 0; y < 1600; y += 48)
        page.setPixel(18, y, qRgb(y / 48, 0, 0));
    ScrollStitcher stitcher;
    QCOMPARE(stitcher.push(frameAt(page, 500)), Both::Started);
    QCOMPARE(stitcher.push(frameAt(page, 376)), Both::GrewUp);
    QCOMPARE(stitcher.push(frameAt(page, 620)), Both::GrewDown);
    QCOMPARE(stitcher.push(frameAt(page, 1200)), Both::Lost);
    QCOMPARE(stitcher.image(), page.copy(0, 376, kWidth, 544));
}

void TestStitcher::framesMayHavePaddedRows()
{
    const QImage page = makePage(1000);
    const auto frame = [&](int offset) {
        return QImage(page.constScanLine(offset), kWidth - 4, kView, page.bytesPerLine(), QImage::Format_RGB32);
    };
    Stitcher stitcher;
    QCOMPARE(stitcher.push(frame(0)), Outcome::Started);
    QCOMPARE(stitcher.push(frame(120)), Outcome::Appended);
    QCOMPARE(stitcher.image(), page.copy(0, 0, kWidth - 4, kView + 120));
}

void TestStitcher::grabberReturnsTheRequestedRegion()
{
    ScreenGrabber grabber(QRect(10, 20, 64, 48));
    const QImage first = grabber.grab();
    QCOMPARE(first.size(), QSize(64, 48));
    QCOMPARE(first.format(), QImage::Format_RGB32);
    QCOMPARE(grabber.grab().size(), QSize(64, 48));     // reusable
    QVERIFY(ScreenGrabber(QRect()).grab().isNull());

    // Format_RGB32 pixels must be opaque: 0xffRRGGBB.
    for (int y = 0; y < first.height(); ++y) {
        const auto *row = reinterpret_cast<const quint32 *>(first.constScanLine(y));
        for (int x = 0; x < first.width(); ++x)
            QVERIFY2(row[x] >> 24 == 0xff, qPrintable(QStringLiteral("pixel %1,%2 is %3").arg(x).arg(y).arg(row[x], 8, 16)));
    }
    // What goes wrong otherwise: as an image with alpha, the shot would be invisible.
    QCOMPARE(first.convertToFormat(QImage::Format_ARGB32).pixelColor(0, 0).alpha(), 255);
}

void TestStitcher::grabberReleasesItsGdiObjects()
{
    const auto gdiObjects = [] { return GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS); };
    { ScreenGrabber(QRect(0, 0, 32, 32)).grab(); }     // let GDI set up whatever it keeps
    const DWORD before = gdiObjects();
    for (int i = 0; i < 100; ++i) {
        ScreenGrabber grabber(QRect(i, i, 200, 150));
        QVERIFY(!grabber.grab().isNull());
    }
    QCOMPARE(gdiObjects(), before);
}

QTEST_MAIN(TestStitcher)
#include "test_stitcher.moc"
