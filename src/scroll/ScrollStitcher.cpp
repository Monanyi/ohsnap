#include "ScrollStitcher.h"

#include <QPainter>

#include <cstring>

const char *ScrollStitcher::outcomeName(Outcome outcome)
{
    switch (outcome) {
    case Outcome::Started: return "started";
    case Outcome::Refreshed: return "refreshed";
    case Outcome::GrewDown: return "grew-down";
    case Outcome::GrewUp: return "grew-up";
    case Outcome::Inside: return "inside";
    case Outcome::Unchanged: return "unchanged";
    case Outcome::Lost: return "lost";
    case Outcome::Full: return "full";
    case Outcome::WrongSize: return "wrong-size";
    }
    return "?";
}

ScrollStitcher::ScrollStitcher(int maxHeight, qint64 maxBytes)
    : m_document(maxHeight, maxBytes)
{
}

std::pair<int, int> ScrollStitcher::columns() const
{
    const int frameWidth = m_document.width();
    const auto &moved = m_document.movedCounts();
    const auto &stayedPut = m_document.stayedPutCounts();
    if (moved.size() != frameWidth)
        return {0, frameWidth};

    // By majority, so a single odd frame changes nothing.
    const auto movedWith = [&](int x) { return moved[x] > stayedPut[x]; };
    const auto stayed = [&](int x) { return stayedPut[x] > moved[x]; };
    int firstMoved = 0;
    while (firstMoved < frameWidth && !movedWith(firstMoved))
        ++firstMoved;
    if (firstMoved == frameWidth)
        return {0, frameWidth};
    int lastMoved = frameWidth - 1;
    while (!movedWith(lastMoved))
        --lastMoved;

    // A band goes from the edge to its innermost column that stayed put; blank columns
    // between that and the content stay.
    int first = 0;
    for (int x = firstMoved - 1; x >= 0; --x) {
        if (stayed(x)) {
            first = x + 1;
            break;
        }
    }
    int end = frameWidth;
    for (int x = lastMoved + 1; x < frameWidth; ++x) {
        if (stayed(x)) {
            end = x;
            break;
        }
    }
    return {first, end};
}

int ScrollStitcher::width() const
{
    const auto [first, end] = columns();
    return end - first;
}

ScrollStitcher::Outcome ScrollStitcher::push(const QImage &input, const QImage &bridge)
{
    m_lastAdded = 0;
    const QImage frame = input.format() == QImage::Format_RGB32 ? input
                                                                : input.convertToFormat(QImage::Format_RGB32);
    if (frame.isNull())
        return Outcome::WrongSize;
    if (isEmpty()) {
        if (m_document.push(frame) != Stitcher::Outcome::Started)
            return Outcome::Full;
        m_topFrame = m_previous = frame;
        return Outcome::Started;
    }
    if (frame.size() != m_previous.size())
        return Outcome::WrongSize;
    if (m_document.m_full)
        return Outcome::Full;
    const int last = height() - frame.height();
    if ((m_position == 0 || m_position == last)
        && m_document.completeFrame(frame, m_previous, m_position)) {
        if (m_position == 0)
            m_topFrame = frame;
        if (m_position == last)
            m_document.m_last = frame;
        m_previous = frame;
        return last ? Outcome::Refreshed : Outcome::Started;
    }

    using Match = Stitcher::Comparison;
    // Always follow the last known view first, even when hundreds of rows
    // separate it from both ends. Keep both end frames for jump recovery.
    const auto align = [&](const QImage &reference, int position, const QImage &next) {
        Stitcher::Details details;
        auto match = Stitcher::compare(reference, next, &details);
        if (match.kind == Match::Unmatched)
            return Outcome::Lost;
        if (match.shift)
            checkInnerMotion(reference, next, match, details);
        const int shift = match.kind == Match::Up ? -match.shift : match.shift;
        return place(next, position + shift, reference, match, details);
    };
    const Outcome nearby = align(m_previous, m_position, frame);
    if (nearby != Outcome::Lost)
        return nearby;

    if (bridge.size() == frame.size() && bridge.cacheKey() != frame.cacheKey()) {
        const QImage step = bridge.convertToFormat(QImage::Format_RGB32);
        const Outcome intermediate = align(m_previous, m_position, step);
        if (intermediate == Outcome::Full)
            return intermediate;
        if (intermediate == Outcome::GrewUp || intermediate == Outcome::GrewDown || intermediate == Outcome::Inside) {
            const int before = m_lastAdded;
            const auto result = push(frame);
            m_lastAdded += before;
            return result;
        }
    }

    // One search covers both nearby and distant positions. Check the
    // document before trying either end, so repeated controls at an end
    // cannot grow the image if the viewport is already inside it.
    if (last > 0) {
        const auto [left, end] = columns();
        const int position = Stitcher::locate(frame, height(), [&](int row) { return m_document.scanLine(row); },
                                              left, end);
        if (position >= 0) {
            if (position == m_position)
                return Outcome::Unchanged;
            m_direction = position > m_position ? 1 : -1;
            m_position = position;
            m_previous = frame;
            m_lastMotion = {};
            return Outcome::Inside;
        }
    }
    for (bool atTop : {m_direction < 0, m_direction >= 0}) {
        const auto &edge = atTop ? m_topFrame : m_document.m_last;
        if (edge.cacheKey() == m_previous.cacheKey() || (!last && atTop))
            continue;
        const Outcome result = align(edge, atTop ? 0 : last, frame);
        if (result != Outcome::Lost)
            return result;
    }
    return Outcome::Lost;
}

// A vertical camera pan inside a post may have far more matching pixels
// than the page. Check independent bands above and below the proposed
// match when it occupies only the middle of the scrolling area.
void ScrollStitcher::checkInnerMotion(const QImage &reference, const QImage &frame,
                                      Stitcher::Comparison &match, Stitcher::Details &details) const
{
    const bool tracked = m_lastMotion.shift && reference.cacheKey() == m_previous.cacheKey();
    const int first = tracked ? m_lastMotion.top : details.top;
    const int end = tracked ? m_lastMotion.bottom : details.bottom;
    constexpr int kBand = 48;
    if (match.top - first < kBand || end - match.bottom < kBand)
        return;
    if (details.top >= match.top && details.bottom <= match.bottom) {
        // Previously moving text is now stationary on both sides. Empty
        // margins and a fixed toolbar alone are insufficient evidence.
        const auto hasDetail = [&](int from, int to) {
            const int left = details.strips.columns.first();
            const int width = details.strips.columns.last() - left + 1;
            const size_t bytes = size_t(width) * 4;
            int count = 0;
            for (int y = from + 1; y < to; ++y) {
                const uchar *line = frame.constScanLine(y) + left * 4;
                if (std::memcmp(line, line + 4, bytes - 4)
                    && std::memcmp(line, frame.constScanLine(y - 1) + left * 4, bytes) && ++count >= 12)
                    return true;
            }
            return false;
        };
        if (tracked && hasDetail(first, match.top) && hasDetail(match.bottom, end)) {
            match.kind = Stitcher::Comparison::Same;
            match.shift = 0;
        }
        return;
    }
    // A scroll and a pan can happen together. Override the player only
    // when both bands independently agree on direction and exact distance.
    const auto bandMatch = [&](int from, int to) {
        const auto band = [&](const QImage &image) {
            return QImage(image.constScanLine(from), image.width(), to - from, image.bytesPerLine(), image.format());
        };
        return Stitcher::compare(band(reference), band(frame));
    };
    const auto above = bandMatch(first, match.top);
    if (!above.shift || (above.kind == match.kind && above.shift == match.shift))
        return;
    const auto below = bandMatch(match.bottom, end);
    if (above.kind == below.kind && above.shift == below.shift) {
        match.kind = above.kind;
        match.shift = above.shift;
        match.top = first + above.top;
        match.bottom += below.bottom;
        details.byEdges = true;  // column statistics describe the displaced player
    }
}

ScrollStitcher::Outcome ScrollStitcher::place(const QImage &frame, int top, const QImage &reference,
                                              const Stitcher::Comparison &match, Stitcher::Details &details)
{
    const bool grow = top < 0 || top + frame.height() > height();
    const bool moved = top != m_position;
    // A hover or playing clip may have changed most of a frame. Keep the
    // verified reference so that changes in place cannot accumulate drift.
    if (!moved)
        return Outcome::Unchanged;
    if (grow) {
        if (!m_document.extend(frame, top, match))
            return Outcome::Full;
        // countColumns compares downward movement. Exchanging the views
        // changes the sign without flipping or copying either frame.
        if (top < 0) {
            std::swap(details.before, details.after);
            details.down = details.up;
            m_document.countColumns(frame, reference, match, details);
            m_topFrame = frame;
        } else {
            m_document.countColumns(reference, frame, match, details);
            m_document.m_last = frame;
        }
        m_grewUpLast = top < 0;
        m_lastAdded = m_document.lastAdded();
    }
    m_direction = top < m_position ? -1 : 1;
    m_previous = frame;
    m_lastMotion = match;
    m_position = qMax(0, top);
    if (grow)
        return top < 0 ? Outcome::GrewUp : Outcome::GrewDown;
    return Outcome::Inside;
}

QImage ScrollStitcher::slice(int first, int count) const
{
    first = qBound(0, first, height());
    count = qBound(0, count, height() - first);
    if (count == 0)
        return {};
    const auto [left, end] = columns();
    QImage result(end - left, count, QImage::Format_RGB32);
    if (result.isNull())
        return {};
    for (int i = 0; i < count; ++i)
        std::memcpy(result.scanLine(i), m_document.scanLine(first + i) + size_t(left) * 4, size_t(end - left) * 4);
    return result;
}

QImage ScrollStitcher::newestEnd(int rows, bool *atTop) const
{
    if (atTop)
        *atTop = m_grewUpLast;
    return m_grewUpLast ? slice(0, rows) : slice(height() - rows, rows);
}

QImage ScrollStitcher::preview(int first, int count, const QSize &bounds) const
{
    first = qBound(0, first, height());
    count = qBound(0, count, height() - first);
    if (!count || bounds.isEmpty())
        return {};
    const auto [left, end] = columns();
    const QSize source(end - left, count);
    const QSize size = source.scaled(bounds, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    if (size == source)
        return slice(first, count);

    // Scale read-only views of the circular canvas directly. A wrapped
    // selection has two pieces. Only thumbnail-sized buffers are allocated,
    // and no view of the mutable canvas escapes the stitching thread.
    const auto &canvas = m_document.m_canvas;
    const auto part = [&](int start, int rows, int pixels) {
        const QImage view(m_document.scanLine(start) + size_t(left) * 4, source.width(), rows,
                          canvas.bytesPerLine(), QImage::Format_RGB32);
        return view.scaled(size.width(), pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    };
    const int contiguous = canvas.height() - (m_document.m_origin + first) % canvas.height();
    if (count <= contiguous)
        return part(first, count, size.height());
    QImage result(size, QImage::Format_RGB32);
    if (result.isNull())
        return {};
    const int split = qRound(qreal(contiguous) * size.height() / count);
    QPainter painter(&result);
    if (split > 0)
        painter.drawImage(0, 0, part(first, contiguous, split));
    if (split < size.height())
        painter.drawImage(0, split, part(first + contiguous, count - contiguous, size.height() - split));
    painter.end();
    return result;
}
