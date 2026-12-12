#include "ScrollStitcher.h"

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

ScrollStitcher::Outcome ScrollStitcher::push(const QImage &input)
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
    const auto align = [&](const QImage &reference, int position) {
        Stitcher::Details details;
        const auto match = Stitcher::compare(reference, frame, &details);
        if (match.kind == Match::Unmatched)
            return Outcome::Lost;
        const int shift = match.kind == Match::Up ? -match.shift : match.shift;
        return place(frame, position + shift, reference, match, details);
    };
    const Outcome nearby = align(m_previous, m_position);
    if (nearby != Outcome::Lost)
        return nearby;

    // If we jumped beyond the previous viewport, look in a small section
    // of the document, then allow either end to grow, then search globally.
    const int radius = 2 * frame.height();
    const int begin = qMax(0, m_position - radius);
    const int limit = qMin(height(), m_position + frame.height() + radius);
    const auto recover = [&](int position) {
        m_direction = position > m_position ? 1 : position < m_position ? -1 : m_direction;
        m_position = position;
        m_previous = frame;
        return Outcome::Inside;
    };
    const bool smallWindow = limit - begin < height();
    if (smallWindow) {
        const int position = locate(frame, begin, limit);
        if (position >= 0)
            return recover(position);
    }
    for (bool atTop : {m_direction < 0, m_direction >= 0}) {
        const auto &edge = atTop ? m_topFrame : m_document.m_last;
        if (edge.cacheKey() == m_previous.cacheKey() || (!last && atTop))
            continue;
        const Outcome result = align(edge, atTop ? 0 : last);
        if (result != Outcome::Lost)
            return result;
    }
    if (last > 0) {
        const int position = locate(frame, 0, height());
        if (position >= 0)
            return recover(position);
    }
    return Outcome::Lost;
}

ScrollStitcher::Outcome ScrollStitcher::place(const QImage &frame, int top, const QImage &reference,
                                              const Stitcher::Comparison &match, Stitcher::Details &details)
{
    const bool grow = top < 0 || top + frame.height() > height();
    const bool moved = top != m_position;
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
    if (moved)
        m_direction = top < m_position ? -1 : 1;
    m_previous = frame;
    m_position = qMax(0, top);
    if (grow)
        return top < 0 ? Outcome::GrewUp : Outcome::GrewDown;
    return moved ? Outcome::Inside : Outcome::Unchanged;
}

int ScrollStitcher::locate(const QImage &frame, int begin, int limit) const
{
    const auto [left, end] = columns();
    const int local = Stitcher::locate(frame, limit - begin,
                                       [&](int row) { return m_document.scanLine(begin + row); }, left, end);
    return local < 0 ? -1 : begin + local;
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
