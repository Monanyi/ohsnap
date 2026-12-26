#pragma once

#include <QImage>
#include <QVector>

#include <functional>

// Joins the frames of a scrolling capture into one tall image, growing downward.
// ScrollStitcher also uses this canvas to store a bidirectional document.
//
// Every frame shows the same screen region after the content scrolled. The stitcher
// works out how far the content moved since the frame that ends the image and adds
// the rows that came into view. Exact row hashes are tried first. If a card
// changes color or contains playing media, distinctive text contours can
// establish the displacement even when whole rows no longer match.
//
// The hashes cover only the columns that changed between the two frames, so parts
// beside the scrolling content that stay put (a navigation bar) do not get in the way.
// When nothing fits, the columns that changed in place are left out too and matching
// tries again: a table of contents that highlights the section in view would spoil
// every row it crosses. Something changing in place, with nothing scrolled, is no
// reason to give up either.
//
// The columns are split into strips side by side, each with one hash per row: equal
// cells vote for positions, so only a few are looked at closely.
//
// Rows that stay put in both frames at the top and bottom of the region, such as a
// sticky header or a footer bar, take no part in matching. The header stays where the
// first frame had it; the footer is kept once, at the very end.
//
// The newer frame also replaces the rows it shares with the previous one: it is the
// more recent picture, so content that was drawn late (a page still rendering while
// scrolling fast) gets filled in, and a floating button ends up in the image once.
//
// Only downward movement grows the image. Frames that moved up, did not move, or
// cannot be matched leave it unchanged, and the next frame is again compared with
// the frame that ends the image, so scrolling back and forth is harmless.
class Stitcher
{
public:
    enum class Outcome {
        Started,     // the first frame
        Appended,    // new rows were added at the bottom
        Unchanged,   // nothing moved
        ScrolledUp,  // the content moved down: already in the image
        Lost,        // no overlap with the last frame: scrolled too far at once, or the page changed
        Full,        // the image reached its size limit; nothing more is added
        WrongSize,   // the frame's size differs from the first frame's
    };

    // How one frame relates to an earlier one of the same region.
    struct Comparison
    {
        enum Kind { Same, Down, Up, Unmatched } kind = Unmatched;
        int shift = 0;      // Down: rows the view moved down (the content moved up); Up: the reverse
        int top = 0;        // rows [0, top) are the same in both frames: a header
        int bottom = 0;     // rows [bottom, height) are the same in both: a footer
    };
    static Comparison compare(const QImage &previous, const QImage &next);
    // Where `frame` shows a part of a long image of `rows` rows, given one row at a
    // time: the long image's row its first row lies at, or -1. Columns [first, end)
    // are compared. Reacquiring a view inside the image requires it to fit.
    static int locate(const QImage &frame, int rows, const std::function<const uchar *(int)> &rowOf, int first,
                      int end);
    // For the log, when two frames cannot be matched: what changed, the best position
    // each way and how many rows agree there, and which rows and columns do not. Only
    // numbers, nothing of what the frames show.
    static QString explain(const QImage &previous, const QImage &next);

    static constexpr int kDefaultMaxHeight = 30000;
    static constexpr qint64 kDefaultMaxBytes = qint64(256) << 20;
    static constexpr int kMinChangedColumns = 8;
    static constexpr int kMinChangedRows = 32;

    explicit Stitcher(int maxHeight = kDefaultMaxHeight, qint64 maxBytes = kDefaultMaxBytes);

    Outcome push(const QImage &frame);

    bool isEmpty() const { return m_height == 0; }
    int width() const { return m_canvas.width(); }
    int height() const { return m_height; }
    int frameHeight() const { return m_last.height(); }
    // Rows the last push added (0 unless it appended).
    int lastAdded() const { return m_lastAdded; }

    // For each column of the frames: in how many of the frames added it moved with the
    // content (changed on rows both frames showed, exactly as the scroll explains), and
    // in how many it stayed put while the content moved (a scroll bar, a fixed sidebar).
    // Blank columns and evenly repeating ones count as neither.
    const QVector<int> &movedCounts() const { return m_moved; }
    const QVector<int> &stayedPutCounts() const { return m_stayedPut; }

    // The stitched image so far (a copy), all columns.
    QImage image() const;
    // Its bottom rows, at most `rows` of them (a copy).
    QImage tail(int rows) const;
    // One row of the image, row < height().
    const uchar *scanLine(int row) const { return m_canvas.constScanLine((m_origin + row) % m_canvas.height()); }

private:
    friend class ScrollStitcher;
    // The changed columns, ascending, and the strip each belongs to.
    struct Strips
    {
        QVector<int> columns;
        QVector<int> stripOf;
        int count = 0;
    };
    // One hash per row and strip, cell [row * strips + strip].
    struct Cells
    {
        int strips = 0;
        QVector<quint64> hash;
        QVector<quint8> informative;    // not a single flat color, so it can tell positions apart
    };
    // A position. Down: row i of the newer frame shows row i + shift of the older one;
    // up: the reverse.
    struct Fit
    {
        int shift = 0;
        bool down = true;
        bool accepted = false;
        int score = 0;
        quint64 agreeing = 0;       // the strips that follow it, a bit each
        int informativeRows = 0;    // in the overlap
        int equalRows = 0;          // of those, equal in every strip
        int start = 0;              // matched interval, excluding changing bars
        int end = 0;
    };
    // How compare() came to its answer.
    struct Details
    {
        Strips strips;
        Cells before;
        Cells after;
        int top = 0;
        int bottom = 0;
        Fit down;                   // the best position each way, accepted or not
        Fit up;
        QVector<int> still;         // changed columns found to have changed in place
        bool reducedColor = false;
        bool byEdges = false;
        bool byBrightness = false;
        bool ambiguous = false;
    };

    static Comparison compare(const QImage &previous, const QImage &next, Details *details);
    // Matching on these columns: true with result set to Same, Down or Up; false when
    // nothing fits.
    static bool match(const QImage &previous, const QImage &next, const QVector<int> &columns, Details &d,
                      Comparison &result);
    static QVector<int> changedColumns(const QImage &previous, const QImage &next, quint32 mask = 0xffffff);
    // Of the changed columns, those whose details stayed in place (see the .cpp).
    static QVector<int> stillColumns(const QImage &previous, const QImage &next, const QVector<int> &columns,
                                     int top, int bottom);
    static Strips stripsOf(const QVector<int> &columns);
    static Cells cellsOf(const QImage &frame, const Strips &strips, quint32 mask = 0xffffff);
    static Cells cellsOf(int rows, const std::function<const quint32 *(int)> &rowOf, const Strips &strips,
                         quint32 mask = 0xffffff);
    // How well rows [from, to) of `newer` fit rows [from + offset, to + offset) of
    // `older` (shift and direction left for the caller).
    static Fit fitOf(const Cells &newer, const Cells &older, int from, int to, int offset);
    // Positions worth a close look, each way, from the cells equal in both frames.
    static void candidates(const Cells &before, const Cells &after, int top, int bottom, QVector<int> &down,
                           QVector<int> &up);
    // How well a position fits within rows [top, bottom) that are not static.
    static Fit evaluate(const Cells &before, const Cells &after, int top, int bottom, int shift, bool down);
    // Adds to the column counts what `next`, found further down than `previous`, shows
    // about each column.
    void countColumns(const QImage &previous, const QImage &next, const Comparison &comparison,
                      const Details &details);

    // The most rows an image of this width may have.
    int rowLimit(int width) const;
    // Makes room for `rows` rows in total; false past the limit.
    bool reserve(int rows);
    void writeRows(int target, const QImage &src, int first, int count);
    bool completeFrame(const QImage &frame, const QImage &reference, int position);
    bool extend(const QImage &frame, int position, const Comparison &match);

    int m_maxHeight;
    qint64 m_maxBytes;
    QImage m_canvas;            // circular storage with spare rows for either direction
    int m_height = 0;
    int m_lastAdded = 0;
    int m_origin = 0;   // physical row containing logical row zero in the circular buffer
    bool m_appended = false;
    bool m_full = false;
    QImage m_last;              // the frame that ends the image
    QVector<int> m_moved;
    QVector<int> m_stayedPut;
};
