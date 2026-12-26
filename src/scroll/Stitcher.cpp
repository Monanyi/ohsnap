#include "Stitcher.h"

#include <QStringList>
#include <QVarLengthArray>
#include <QtAlgorithms>

#include <algorithm>
#include <cstring>
#include <functional>
#include <numeric>

namespace {

// A match needs at least this many rows of overlap, and this many rows with equal
// informative cells, so a few flat or repeated rows cannot fake a position.
constexpr int kMinOverlap = 12;
constexpr int kMinMatches = 6;
// The changed columns are split into strips about this wide (at most kMaxStrips), each
// with one hash per row, for finding positions by votes and for telling which part
// of the region follows a scroll (a strip follows a position when three quarters of
// its informative cells are equal there).
constexpr int kStripWidth = 64;
constexpr int kMaxStrips = 32;
// Positions looked at closely each way, and how often a cell may repeat in a frame
// and still vote for positions (a pattern all over says little about where it moved).
constexpr int kCandidates = 8;
constexpr int kMaxRepeats = 16;

// Reduce precision only while comparing. No extra full-size images are needed.
constexpr quint32 kReducedRgb = 0xf0f0f0;

void copyRows(QImage &dst, int target, const QImage &src, int first, int count)
{
    const size_t bytes = size_t(src.width()) * 4;
    if (src.bytesPerLine() == qsizetype(bytes) && dst.bytesPerLine() == qsizetype(bytes)) {
        std::memcpy(dst.scanLine(target), src.constScanLine(first), bytes * count);
    } else {
        for (int i = 0; i < count; ++i)
            std::memcpy(dst.scanLine(target + i), src.constScanLine(first + i), bytes);
    }
}

// Scroll bars move with every scroll and would spoil every row they cross, so the
// rightmost columns are left out of matching (they are still stitched).
int ignoredRightColumns(int width)
{
    return width >= 160 ? qMin(width / 8, 40) : 0;
}

inline quint64 rotateLeft(quint64 value, int bits)
{
    return (value << bits) | (value >> (64 - bits));
}

// Adds `count` pixels (alpha left out) to `hash`, and sets `differs` when one of them
// is not `first`. Four independent lanes take two pixels each per step, so their
// multiplications overlap: hashing one pixel after the other, each waiting for the
// last multiplication, took most of the time of comparing two frames.
quint64 addPixels(quint64 hash, const quint32 *pixels, int count, quint32 first, bool &differs, quint32 mask)
{
    constexpr quint64 kMultiplier = 0x9e3779b97f4a7c15ull;
    const quint64 maskTwice = (quint64(mask) << 32) | mask;
    const quint64 firstTwice = ((quint64(first) << 32) | first) & maskTwice;
    const auto step = [&](quint64 &lane, quint64 &difference, const quint32 *two) {
        quint64 value;
        std::memcpy(&value, two, sizeof(value));
        value &= maskTwice;
        difference |= value ^ firstTwice;
        lane = rotateLeft((lane ^ value) * kMultiplier, 29);
    };
    quint64 lane0 = hash, lane1 = hash + 1, lane2 = hash + 2, lane3 = hash + 3;
    quint64 difference0 = 0, difference1 = 0;
    int i = 0;
    for (; i + 8 <= count; i += 8) {
        step(lane0, difference0, pixels + i);
        step(lane1, difference1, pixels + i + 2);
        step(lane2, difference0, pixels + i + 4);
        step(lane3, difference1, pixels + i + 6);
    }
    for (; i < count; ++i) {
        const quint64 pixel = pixels[i] & mask;
        difference0 |= pixel ^ (first & mask);
        lane0 = rotateLeft((lane0 ^ pixel) * kMultiplier, 29);
    }
    differs = differs || (difference0 | difference1) != 0;

    quint64 result = lane0;
    for (const quint64 lane : {lane1, lane2, lane3})
        result = rotateLeft((result ^ lane) * kMultiplier, 29);
    return result;
}

// "a-b, c-d" for the runs in a sorted list of numbers, gaps up to `gap` bridged; the
// `limit` longest runs, in order.
QString runsOf(const QVector<int> &values, int gap, int limit)
{
    QVector<std::pair<int, int>> runs;
    for (const int v : values) {
        if (!runs.isEmpty() && v - runs.last().second <= gap + 1)
            runs.last().second = v;
        else
            runs.append({v, v});
    }
    QVector<std::pair<int, int>> longest = runs;
    std::sort(longest.begin(), longest.end(),
              [](const auto &a, const auto &b) { return a.second - a.first > b.second - b.first; });
    longest.resize(qMin<qsizetype>(limit, longest.size()));
    std::sort(longest.begin(), longest.end());
    QStringList parts;
    for (const auto &[from, to] : std::as_const(longest))
        parts << QStringLiteral("%1-%2").arg(from).arg(to);
    if (runs.size() > limit)
        parts << QStringLiteral("(+%1 more)").arg(runs.size() - limit);
    return parts.join(QStringLiteral(", "));
}

} // namespace

Stitcher::Stitcher(int maxHeight, qint64 maxBytes)
    : m_maxHeight(maxHeight)
    , m_maxBytes(maxBytes)
{
}

// Only columns that changed between the two frames can tell how far the content
// moved. Leaving the others out keeps parts that stay put, such as a navigation bar
// beside the page, from spoiling every row they cross.
QVector<int> Stitcher::changedColumns(const QImage &previous, const QImage &next, quint32 mask)
{
    const int width = next.width() - ignoredRightColumns(next.width());
    QVector<bool> changed(width, false);
    // Columns not seen changing yet. After a few rows of a scroll only the ones that
    // stay put are left, so later rows cost little.
    QVector<int> unknown(width);
    std::iota(unknown.begin(), unknown.end(), 0);
    for (int y = 0; y < next.height() && !unknown.isEmpty(); ++y) {
        const auto *a = reinterpret_cast<const quint32 *>(previous.constScanLine(y));
        const auto *b = reinterpret_cast<const quint32 *>(next.constScanLine(y));
        if (std::memcmp(a, b, size_t(width) * 4) == 0)
            continue;
        qsizetype kept = 0;
        for (const int x : std::as_const(unknown)) {
            if (((a[x] ^ b[x]) & mask) != 0)
                changed[x] = true;
            else
                unknown[kept++] = x;
        }
        unknown.resize(kept);
    }
    QVector<int> columns;
    for (int x = 0; x < width; ++x) {
        if (changed[x])
            columns.append(x);
    }
    return columns;
}

// Strips of equal width over the span of the changed columns; those with no changed
// column in them are dropped.
Stitcher::Strips Stitcher::stripsOf(const QVector<int> &columns)
{
    Strips strips;
    strips.columns = columns;
    if (columns.isEmpty())
        return strips;
    const int first = columns.first();
    const int span = columns.last() - first + 1;
    const int parts = qBound(1, (span + kStripWidth - 1) / kStripWidth, kMaxStrips);
    strips.stripOf.resize(columns.size());
    int lastSlot = -1;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        const int slot = int(qint64(columns[i] - first) * parts / span);
        if (slot != lastSlot) {
            ++strips.count;
            lastSlot = slot;
        }
        strips.stripOf[i] = strips.count - 1;
    }
    return strips;
}

Stitcher::Cells Stitcher::cellsOf(const QImage &frame, const Strips &strips, quint32 mask)
{
    return cellsOf(frame.height(), [&](int row) { return reinterpret_cast<const quint32 *>(frame.constScanLine(row)); },
                   strips, mask);
}

Stitcher::Cells Stitcher::cellsOf(int rows, const std::function<const quint32 *(int)> &rowOf, const Strips &strips,
                                  quint32 mask)
{
    // Runs of neighbouring columns within a strip, hashed a run at a time.
    struct Run
    {
        int strip;
        int first;
        int count;
    };
    QVector<Run> runs;
    QVector<int> firstColumn(strips.count, -1);
    for (qsizetype i = 0; i < strips.columns.size(); ++i) {
        const int x = strips.columns[i];
        const int strip = strips.stripOf[i];
        if (firstColumn[strip] < 0)
            firstColumn[strip] = x;
        if (!runs.isEmpty() && runs.last().strip == strip && runs.last().first + runs.last().count == x)
            ++runs.last().count;
        else
            runs.append({strip, x, 1});
    }

    Cells cells;
    cells.strips = strips.count;
    const qsizetype size = qsizetype(rows) * strips.count;
    cells.hash.fill(14695981039346656037ull, size);
    cells.informative.fill(0, size);
    for (int y = 0; y < rows; ++y) {
        const quint32 *pixels = rowOf(y);
        quint64 *hash = cells.hash.data() + qsizetype(y) * strips.count;
        quint8 *informative = cells.informative.data() + qsizetype(y) * strips.count;
        for (const Run &run : std::as_const(runs)) {
            bool differs = informative[run.strip];
            hash[run.strip] = addPixels(hash[run.strip], pixels + run.first, run.count, pixels[firstColumn[run.strip]],
                                        differs, mask);
            informative[run.strip] = differs;
        }
    }
    return cells;
}

namespace {

// The informative cells of some rows by hash, the strip mixed in: open addressing, a
// chain of rows per hash. For finding equal cells elsewhere quickly.
class CellIndex
{
public:
    CellIndex(const quint64 *hash, const quint8 *informative, int strips, int from, int to)
    {
        int entries = 0;
        for (qsizetype c = qsizetype(from) * strips; c < qsizetype(to) * strips; ++c)
            entries += informative[c] != 0;
        int size = 1;
        while (size < 2 * qMax(1, entries))
            size <<= 1;
        m_mask = quint64(size - 1);
        m_keys.resize(size);
        m_head.fill(-1, size);
        m_repeats.fill(0, size);
        m_rowOf.resize(entries);
        m_nextOf.resize(entries);
        int entry = 0;
        for (int i = from; i < to; ++i) {
            for (int k = 0; k < strips; ++k) {
                const qsizetype c = qsizetype(i) * strips + k;
                if (!informative[c])
                    continue;
                const quint64 key = keyOf(hash[c], k);
                const int slot = slotOf(key);
                m_keys[slot] = key;
                m_rowOf[entry] = i;
                m_nextOf[entry] = m_head[slot];
                m_head[slot] = entry++;
                ++m_repeats[slot];
            }
        }
    }

    // Calls visit(row) for each row with this cell in this strip, unless the cell
    // repeats so often that it says little about where it is.
    template <typename Visit>
    void forEachRow(quint64 hash, int strip, Visit visit, int maxRepeats = kMaxRepeats) const
    {
        const int slot = slotOf(keyOf(hash, strip));
        if (m_head[slot] < 0 || m_repeats[slot] > maxRepeats)
            return;
        for (int e = m_head[slot]; e >= 0; e = m_nextOf[e])
            visit(m_rowOf[e]);
    }

private:
    static quint64 keyOf(quint64 hash, int strip) { return hash ^ (quint64(strip + 1) * 0x9e3779b97f4a7c15ull); }
    int slotOf(quint64 key) const
    {
        int slot = int((key ^ (key >> 31)) & m_mask);
        while (m_head[slot] >= 0 && m_keys[slot] != key)
            slot = int((slot + 1) & m_mask);
        return slot;
    }

    quint64 m_mask = 0;
    QVector<quint64> m_keys;
    QVector<int> m_head;
    QVector<int> m_repeats;
    QVector<int> m_rowOf;
    QVector<int> m_nextOf;
};

// The `limit` values in [from, to] with the most votes (votes[value - from]), each
// with at least one, most first.
QVector<int> mostVoted(const QVector<int> &votes, int from, int to, int limit)
{
    QVector<std::pair<int, int>> ranked;    // votes, value
    for (int value = from; value <= to; ++value) {
        if (const int count = votes[value - from]; count > 0)
            ranked.append({count, value});
    }
    const qsizetype count = qMin<qsizetype>(limit, ranked.size());
    std::partial_sort(ranked.begin(), ranked.begin() + count, ranked.end(), std::greater<>());
    QVector<int> values;
    for (qsizetype i = 0; i < count; ++i)
        values.append(ranked[i].second);
    return values;
}

// Text on a hovered card retains its contours even if every single pixel
// changes. Sample signed horizontal contrasts, leaving the original untouched.
// One 64-bit word describes 32 pairs of pixels in the same horizontal strip.
struct EdgeMatch
{
    bool found = false;
    int offset = 0;    // reference row = view row + offset
    int first = 0;     // verified rows in view coordinates
    int last = 0;
};

// Sample the canvas only when looking for a position deep in a long capture.
// Every row of the incoming view still votes, so one-pixel offsets are possible.
// Vary the phase from block to block to avoid always sampling between text lines.
int searchStride(int rows, int height)
{
    return rows > 2 * height ? qBound(1, height / 96, 8) : 1;
}

int sampleRow(int block, int stride, int rows)
{
    return qMin(rows - 1, block * stride + block % stride);
}

EdgeMatch matchEdges(const QImage &view, int rows, const std::function<const uchar *(int)> &rowOf,
                     int left, int right, bool locating, int top, int bottom)
{
    const int width = right - left;
    const int height = view.height();
    if (width < 48 || height < 64)
        return {};
    const int strips = qBound(2, width / 48, kMaxStrips);
    const int samples = qMin(32, width / strips - 2);
    QVector<int> columns(strips * samples);
    for (int i = 0; i < columns.size(); ++i)
        columns[i] = left + i * (width - 2) / columns.size();

    const auto describe = [&](const uchar *line, quint64 *codes) {
        const auto *pixels = reinterpret_cast<const QRgb *>(line);
        const int *pos = columns.constData();
        for (int k = 0; k < strips; ++k) {
            quint64 code = 0;
            for (int j = 0; j < samples; ++j) {
                const int x = *pos++;
                const int contrast = qGray(pixels[x]) - qGray(pixels[x + 2]);
                code = (code << 2) | ((contrast > 24) + 2 * (contrast < -24));
            }
            codes[k] = code;
        }
    };

    // A camera pan or fade can change most colors in a row without
    // producing many hard edges. Sample the original pixels as a second
    // indication of a wide change, only on rows whose contours disagree.
    const auto changedAcrossRow = [&](const uchar *a, const uchar *b) {
        const auto *before = reinterpret_cast<const QRgb *>(a);
        const auto *after = reinterpret_cast<const QRgb *>(b);
        int changed = 0;
        constexpr int kProbes = 32;
        for (int i = 0; i < kProbes; ++i) {
            const int x = left + width * i / kProbes;
            changed += qAbs(qGray(before[x]) - qGray(after[x])) >= 10;
        }
        return changed * 2 >= kProbes;
    };

    // Only distinctive contours unique within the view get to propose an
    // offset. Repeated reaction icons or separators cannot vote by themselves.
    QVector<quint64> codes(height * strips);
    QVector<quint8> detailed(codes.size());
    for (int y = 0; y < height; ++y)
        describe(view.constScanLine(y), codes.data() + y * strips);
    for (int i = 0; i < codes.size(); ++i)
        detailed[i] = qPopulationCount(codes[i]) >= 5;
    const CellIndex index(codes.constData(), detailed.constData(), strips, 0, height);
    const int low = locating ? 0 : 48 - height;
    const int high = locating ? rows - height : height - 48;
    QVector<int> votes(high - low + 1, 0);
    quint64 reference[kMaxStrips];
    const int stride = searchStride(rows, height);
    int stationary = 0;
    for (int block = 0; block * stride < rows; ++block) {
        const int y = sampleRow(block, stride, rows);
        describe(rowOf(y), reference);
        for (int k = 0; k < strips; ++k) {
            if (!reference[k])
                continue;
            index.forEachRow(reference[k], k, [&](int i) {
                const int offset = y - i;
                if (!locating && (y < top || y >= bottom || i < top || i >= bottom)) {
                    // A detailed browser toolbar can outvote all visible
                    // comments. It cannot nominate a scroll displacement.
                    stationary += offset == 0;
                    return;
                }
                if (offset >= low && offset <= high)
                    ++votes[offset - low];
            }, 1);
        }
    }
    // When only the video changes, all useful text may lie outside its
    // changing rows. Use those anchors only if the body shows no movement.
    const bool onlyFixed = stationary && *std::max_element(votes.cbegin(), votes.cend()) < 24;
    if (onlyFixed)
        votes[-low] += stationary;
    const auto ranked = mostVoted(votes, low, high, 2);
    if (ranked.isEmpty())
        return {};
    const int offset = ranked.first();
    const int sampled = votes[offset - low] * stride;
    const int runnerUp = ranked.size() > 1 ? votes[ranked.last() - low] * stride : 0;
    if (sampled < 24 || sampled < 2 * runnerUp)
        return {};

    // Verify the winning displacement on the full overlap, including features
    // that didn't vote. Allow a few antialiased edges to change or a local
    // video to play, but require support across multiple strips and heights.
    int tested = 0;
    int similar = 0;
    int support = 0;
    int goodRows = 0;
    int changingRows = 0;
    int changingCells = 0;
    int animatedCells = 0;
    int bodyDifferences = 0;
    quint64 agreeing = 0;
    EdgeMatch match;
    match.offset = offset;
    // When checking for motion, both rows have to be outside the stationary
    // chrome. When the page stands still, keep the text around a playing clip.
    const int start = locating || !offset ? 0 : top + qMax(0, -offset);
    const int end = locating || !offset ? height : bottom - qMax(0, offset);
    for (int i = start; i < end; ++i) {
        const uchar *line = rowOf(i + offset);
        describe(line, reference);
        int rowTested = 0;
        int rowSimilar = 0;
        int rowAnchors = 0;
        for (int k = 0; k < strips; ++k) {
            const quint64 code = codes[i * strips + k];
            if (qPopulationCount(code | reference[k]) < 4)
                continue;
            ++rowTested;
            const int changes = qPopulationCount(code ^ reference[k]);
            if (changes * 4 <= int(qPopulationCount(code | reference[k]))) {
                ++rowSimilar;
                agreeing |= quint64(1) << k;
                if (changes == 0)
                    index.forEachRow(code, k, [&](int) { ++rowAnchors; }, 1);
            }
        }
        tested += rowTested;
        similar += rowSimilar;
        support += rowAnchors;
        if (onlyFixed && i >= top && i < bottom)
            bodyDifferences += rowTested - rowSimilar;
        // Moving imagery produces long runs of dense, inconsistent edges.
        // Count these separately. Short differences (names and numbers in
        // otherwise similar posts) must still count against a candidate.
        if (rowSimilar * 5 < rowTested
            && (rowTested * 2 >= strips || changedAcrossRow(line, view.constScanLine(i)))) {
            ++changingRows;
            changingCells += rowTested - rowSimilar;
            if (changingRows >= 24) {
                animatedCells += changingCells;
                changingCells = 0;
            }
        } else {
            changingRows = changingCells = 0;
        }
        // On one-pixel scrolls even a stationary title can have nearly
        // identical adjacent rows. Never put the seam through such a row.
        if (rowAnchors && rowSimilar >= 2 && rowSimilar * 3 >= rowTested * 2) {
            if (goodRows++ == 0)
                match.first = i;
            match.last = i + 1;
        }
    }
    // Moving video contributes many more edges than text. In that case
    // require a decisive vote from unique contours, as opposed to the
    // repeated controls shared even by two entirely unrelated threads.
    const bool broadMatch = similar * 5 >= tested * 3 && support * 4 >= similar;
    const bool uniqueMatch = support >= 72 && support >= 5 * runnerUp
                             && support * 2 >= similar
                             && (similar * 5 >= tested || similar * 5 >= (tested - animatedCells) * 3);
    // A large player may leave just two lines of text. A shorter stretch is
    // safe only when almost every contour outside the player agrees and
    // there are many distinct anchors, well ahead of the next displacement.
    const bool aroundVideo = animatedCells > 0 && similar * 10 >= (tested - animatedCells) * 9
                             && support >= 96 && support >= 3 * runnerUp && support * 3 >= similar
                             && goodRows >= 12 && match.last - match.first >= 24;
    match.found = (!onlyFixed || bodyDifferences <= animatedCells + 24)
                  && support >= 24 && support >= 2 * runnerUp && qPopulationCount(agreeing) >= qMin(3, strips)
                  && (aroundVideo || (goodRows >= 14 && match.last - match.first >= 40
                                      && (broadMatch || uniqueMatch)));
    return match;
}

// Color fringing on text can change during a browser scroll. Compare the
// light in groups of eight pixels, preserving the actual RGB pixels for output.
// Coarse samples nominate offsets. Verify the entire overlap before committing.
EdgeMatch matchBrightness(const QImage &view, int rows, const std::function<const uchar *(int)> &rowOf,
                          int left, int right, bool locating, int top, int bottom)
{
    const int height = view.height();
    const int bins = qMin(64, (right - left) / 8);
    if (bins < 6 || bottom - top < 48)
        return {};

    struct Profile {
        uchar levels[64];
        int mean;
        bool textured;
    };
    const auto sample = [&](const uchar *line, Profile &profile) {
        const auto *pixels = reinterpret_cast<const QRgb *>(line);
        int total = 0, lightest = 0, darkest = 255;
        for (int k = 0; k < bins; ++k) {
            const int x = left + (right - left - 8) * k / (bins - 1);
            int sum = 0;
            for (int j = 0; j < 8; ++j) {
                const QRgb px = pixels[x + j];
                sum += qRed(px) + qGreen(px) + qBlue(px);
            }
            const int level = (sum + 12) / 24;
            profile.levels[k] = uchar(level);
            total += level;
            lightest = qMax(lightest, level);
            darkest = qMin(darkest, level);
        }
        profile.mean = total / bins;
        profile.textured = lightest - darkest >= 7;
    };
    QVector<Profile> reference(rows), current(height);
    for (int i = 0; i < rows; ++i)
        sample(rowOf(i), reference[i]);
    QVector<int> evidence;
    for (int i = top; i < bottom; ++i) {
        sample(view.constScanLine(i), current[i]);
        if (current[i].textured)
            evidence.append(i);
    }
    if (evidence.size() < 16)
        return {};

    const auto alike = [bins](const Profile &a, const Profile &b) {
        if (!b.textured || qAbs(a.mean - b.mean) > 2)
            return false;
        int difference = 0, contrast = 0, changed = 0;
        for (int k = 0; k < bins; ++k) {
            const int delta = qAbs(a.levels[k] - b.levels[k]);
            // A different digit or avatar can be confined to one bin.
            // Averaging it away makes distant list items appear adjacent.
            if (delta > 12 || (delta > 5 && ++changed > 1))
                return false;
            difference += delta;
            contrast += qAbs(a.levels[k] - a.mean);
            if (difference > bins * 2)
                return false;
        }
        return difference * 3 <= contrast;
    };
    const int minOverlap = qMax(32, (bottom - top) / 4);
    const int extent = bottom - top - minOverlap;
    const int low = locating ? 0 : -extent;
    const int high = locating ? rows - height : extent;
    QVector<int> votes(high - low + 1);
    const int maxVotes = locating && rows > height * 2 ? 48 : 128;
    const int stride = qMax(1, int(evidence.size() + maxVotes - 1) / maxVotes);
    for (int j = 0; j < evidence.size(); j += stride) {
        const int y = evidence[j];
        for (int d = qMax(low, top - y); d <= qMin(high, rows - (height - bottom) - y - 1); ++d) {
            if (alike(current[y], reference[y + d]))
                ++votes[d - low];
        }
    }
    const auto ranked = mostVoted(votes, low, high, 2);
    if (ranked.isEmpty() || votes[ranked.first() - low] < 8
        || (ranked.size() > 1 && votes[ranked.last() - low] * 2 >= votes[ranked.first() - low]))
        return {};
    EdgeMatch result;
    result.offset = ranked.first();
    int matched = 0, tested = 0;
    for (int y : std::as_const(evidence)) {
        const int r = y + result.offset;
        if (r < top || r >= rows - (height - bottom))
            continue;
        ++tested;
        if (alike(current[y], reference[r])) {
            if (matched++ == 0)
                result.first = y;
            result.last = y + 1;
        }
    }
    result.found = matched >= 16 && matched * 5 >= tested * 3 && result.last - result.first >= 32;
    return result;
}

} // namespace

// Every two equal informative cells, one in each frame and in the same strip, vote
// for the shift between their rows; the true one gets the votes of everything that
// scrolled. Cheap next to trying every shift, which the strips would multiply.
void Stitcher::candidates(const Cells &before, const Cells &after, int top, int bottom, QVector<int> &down,
                          QVector<int> &up)
{
    down.clear();
    up.clear();
    const int maxShift = bottom - top - kMinOverlap;
    const int strips = before.strips;
    if (maxShift < 1 || strips == 0)
        return;
    const CellIndex older(before.hash.constData(), before.informative.constData(), strips, top, bottom);

    // Row r of the older frame and row i of the newer one alike: down by r - i when
    // that is positive, up by i - r otherwise.
    QVector<int> votes(2 * maxShift + 1, 0);
    for (int i = top; i < bottom; ++i) {
        for (int k = 0; k < strips; ++k) {
            const qsizetype c = qsizetype(i) * strips + k;
            if (!after.informative[c])
                continue;
            older.forEachRow(after.hash[c], k, [&](int r) {
                const int shift = r - i;
                if (shift != 0 && qAbs(shift) <= maxShift)
                    ++votes[shift + maxShift];
            });
        }
    }
    for (const int shift : mostVoted(votes, -maxShift, maxShift, 2 * kCandidates)) {
        QVector<int> &list = shift > 0 ? down : up;
        if (list.size() < kCandidates)
            list.append(qAbs(shift));
    }
}

Stitcher::Fit Stitcher::evaluate(const Cells &before, const Cells &after, int top, int bottom, int shift, bool down)
{
    // Down: row i of the newer frame shows row i + shift of the older one; up: the reverse.
    Fit fit = down ? fitOf(after, before, top, bottom - shift, shift) : fitOf(before, after, top, bottom - shift, shift);
    // A sticky title, progress bar or shadow may repaint on every scroll.
    // Trim only mismatches at the edges and require a substantial matching
    // middle. The first verified row is also a safe place to splice the images.
    const int overlap = bottom - shift - top;
    if ((fit.start > top || fit.end < bottom - shift) && fit.equalRows >= 16
        && fit.end - fit.start >= overlap / 2) {
        Fit middle = down ? fitOf(after, before, fit.start, fit.end, shift)
                          : fitOf(before, after, fit.start, fit.end, shift);
        if (middle.equalRows * 10 >= middle.informativeRows * 9)
            fit = middle;
    }
    fit.shift = shift;
    fit.down = down;
    // A reaction bar can be the only exact match between distant posts.
    // Do not commit a near-page jump on a single shared line of text.
    if (shift > overlap && fit.equalRows < qMin(24, (bottom - top) / 10))
        fit.accepted = false;
    return fit;
}

Stitcher::Fit Stitcher::fitOf(const Cells &newer, const Cells &older, int from, int to, int offset)
{
    const int strips = newer.strips;
    QVarLengthArray<int, kMaxStrips> cells(strips);
    QVarLengthArray<int, kMaxStrips> equal(strips);
    std::fill(cells.begin(), cells.end(), 0);
    std::fill(equal.begin(), equal.end(), 0);
    for (int i = from; i < to; ++i) {
        const qsizetype a = qsizetype(i) * strips;
        const qsizetype b = qsizetype(i + offset) * strips;
        for (int k = 0; k < strips; ++k) {
            if (newer.informative[a + k]) {
                ++cells[k];
                equal[k] += newer.hash[a + k] == older.hash[b + k];
            }
        }
    }

    Fit fit;
    fit.start = from;
    fit.end = from;
    for (int k = 0; k < strips; ++k) {
        if (cells[k] > 0 && equal[k] * 4 >= cells[k] * 3)
            fit.agreeing |= quint64(1) << k;
    }
    // A position needs three quarters of the informative rows (and at least
    // kMinMatches) equal in every strip. Strips that disagree are never left out:
    // content that repeats (the same words every so many lines, posts laid out alike)
    // agrees in most strips at a wrong position, only a few (the line numbers, the
    // names) telling them apart. Columns that change in place are left out before
    // matching instead (see compare()).
    for (int i = from; i < to; ++i) {
        const qsizetype a = qsizetype(i) * strips;
        const qsizetype b = qsizetype(i + offset) * strips;
        bool informative = false;
        bool equalEverywhere = true;
        for (int k = 0; k < strips; ++k) {
            informative = informative || newer.informative[a + k];
            equalEverywhere = equalEverywhere && newer.hash[a + k] == older.hash[b + k];
        }
        fit.informativeRows += informative;
        fit.equalRows += informative && equalEverywhere;
        if (!equalEverywhere && !fit.equalRows)
            fit.start = i + 1;
        if (equalEverywhere)
            fit.end = i + 1;
    }
    fit.accepted = fit.equalRows >= kMinMatches && fit.equalRows * 4 >= fit.informativeRows * 3;
    // Mismatches cost twice what matches earn, so the true shift wins over a larger
    // overlap that only partly fits.
    fit.score = 3 * fit.equalRows - 2 * fit.informativeRows;
    return fit;
}

int Stitcher::locate(const QImage &frameInput, int rows, const std::function<const uchar *(int)> &rowOf, int first,
                     int end)
{
    const QImage frame = frameInput.format() == QImage::Format_RGB32 ? frameInput
                                                                     : frameInput.convertToFormat(QImage::Format_RGB32);
    const int height = frame.height();
    if (end - first < kMinChangedColumns || rows < height)
        return -1;
    QVector<int> columns(end - first);
    std::iota(columns.begin(), columns.end(), first);
    const Strips strips = stripsOf(columns);
    const Cells view = cellsOf(frame, strips);
    const int stride = searchStride(rows, height);
    const int blocks = (rows + stride - 1) / stride;
    const auto pixels = [&](int row) { return reinterpret_cast<const quint32 *>(rowOf(row)); };
    const Cells image = cellsOf(blocks, [&](int b) { return pixels(sampleRow(b, stride, rows)); }, strips);

    // Votes as in candidates(), for the image row the frame's first row would lie at.
    // Only search positions fully inside the canvas. Extension past either
    // end requires a verified match against the last view or an end frame.
    const int low = 0;
    const int high = rows - height;
    const CellIndex index(view.hash.constData(), view.informative.constData(), strips.count, 0, height);
    QVector<int> votes(high - low + 1, 0);
    for (int b = 0; b < blocks; ++b) {
        const int r = sampleRow(b, stride, rows);
        for (int k = 0; k < strips.count; ++k) {
            const qsizetype c = qsizetype(b) * strips.count + k;
            if (!image.informative[c])
                continue;
            index.forEachRow(image.hash[c], k, [&](int i) {
                const int offset = r - i;
                if (offset >= low && offset <= high)
                    ++votes[offset - low];
            });
        }
    }
    // Only whole rows count here, strips left out never: a frame compared with a whole
    // long image of content that repeats would find a wrong place sooner or later.
    // Better not found than found wrong.
    int found = -1;
    int accepted = 0;
    int exact = 0;
    int exactOffset = -1;
    for (const int offset : mostVoted(votes, low, high, kCandidates)) {
        // A sparse vote is never sufficient to place a frame. Check every
        // row and every strip at the most promising positions.
        const Cells candidate = stride == 1 ? image
                                            : cellsOf(height, [&](int i) { return pixels(i + offset); }, strips);
        const Fit fit = fitOf(view, candidate, 0, height, stride == 1 ? offset : 0);
        if (!fit.accepted)
            continue;
        ++accepted;
        found = offset;
        if (fit.informativeRows == fit.equalRows) {
            ++exact;
            exactOffset = offset;
        }
    }
    if (accepted > 1)
        return exact == 1 ? exactOffset : -1;
    if (found >= 0)
        return found;
    const auto match = matchEdges(frame, rows, rowOf, first, end, true, 0, height);
    if (match.found)
        return match.offset;
    const auto profile = matchBrightness(frame, rows, rowOf, first, end, true, 0, height);
    return profile.found ? profile.offset : -1;
}

Stitcher::Comparison Stitcher::compare(const QImage &previous, const QImage &next)
{
    return compare(previous, next, nullptr);
}

// Of the changed columns, those whose details stayed where they were: a table of
// contents or a timeline beside the page that only moved its highlight changes some
// rows, but its labels are still in place. A detail is a pixel unlike the one above
// it; three fifths of a column's details in the older frame must be found unchanged
// in the newer one. Content that scrolled has its details elsewhere by then.
QVector<int> Stitcher::stillColumns(const QImage &previous, const QImage &next, const QVector<int> &columns,
                                    int top, int bottom)
{
    QVector<int> details(columns.size(), 0);
    QVector<int> still(columns.size(), 0);
    // A tall fixed toolbar says nothing about columns in the scrolling body.
    for (int y = top + 1; y < bottom; ++y) {
        const auto *above = reinterpret_cast<const quint32 *>(previous.constScanLine(y - 1));
        const auto *here = reinterpret_cast<const quint32 *>(previous.constScanLine(y));
        const auto *nextAbove = reinterpret_cast<const quint32 *>(next.constScanLine(y - 1));
        const auto *nextHere = reinterpret_cast<const quint32 *>(next.constScanLine(y));
        for (qsizetype i = 0; i < columns.size(); ++i) {
            const int x = columns[i];
            if (((here[x] ^ above[x]) & 0xffffff) == 0)
                continue;
            ++details[i];
            still[i] += ((here[x] ^ nextHere[x]) & 0xffffff) == 0 && ((above[x] ^ nextAbove[x]) & 0xffffff) == 0;
        }
    }
    QVector<bool> isStill(columns.size(), false);
    for (qsizetype i = 0; i < columns.size(); ++i)
        isStill[i] = details[i] >= 4 && still[i] * 5 >= details[i] * 3;
    // Columns between still ones, a few pixels apart, belong to the same thing: the
    // gaps between its letters, where only the highlight changed, have too few details
    // to tell by themselves.
    constexpr int kBridge = 16;
    qsizetype lastStill = -1;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        if (!isStill[i])
            continue;
        if (lastStill >= 0 && columns[i] - columns[lastStill] <= kBridge) {
            for (qsizetype j = lastStill + 1; j < i; ++j)
                isStill[j] = true;
        }
        lastStill = i;
    }
    QVector<int> result;
    for (qsizetype i = 0; i < columns.size(); ++i) {
        if (isStill[i])
            result.append(columns[i]);
    }
    return result;
}

bool Stitcher::match(const QImage &previous, const QImage &next, const QVector<int> &columns, Details &d,
                     Comparison &result)
{
    const int height = next.height();
    d.strips = stripsOf(columns);
    const quint32 mask = d.reducedColor ? kReducedRgb : 0xffffff;
    d.before = cellsOf(previous, d.strips, mask);
    d.after = cellsOf(next, d.strips, mask);
    const int strips = d.strips.count;
    const auto inPlace = [&](int row) {
        return std::memcmp(d.after.hash.constData() + qsizetype(row) * strips,
                           d.before.hash.constData() + qsizetype(row) * strips, sizeof(quint64) * strips)
               == 0;
    };

    // Nothing scrolled when nearly every informative row is where it was.
    int informative = 0;
    int unmoved = 0;
    for (int i = 0; i < height; ++i) {
        const quint8 *cells = d.after.informative.constData() + qsizetype(i) * strips;
        if (std::any_of(cells, cells + strips, [](quint8 v) { return v != 0; })) {
            ++informative;
            unmoved += inPlace(i);
        }
    }
    if (unmoved * 10 >= informative * 9) {
        result.kind = Comparison::Same;
        return true;
    }

    // Rows that did not change at the top and bottom: headers and footers.
    int top = 0;
    while (top < height && inPlace(top))
        ++top;
    int bottom = height;
    while (bottom > top && inPlace(bottom - 1))
        --bottom;
    result.top = d.top = top;
    result.bottom = d.bottom = bottom;
    if (bottom - top < kMinChangedRows) {
        result.kind = Comparison::Same;
        return true;
    }

    QVector<int> downShifts;
    QVector<int> upShifts;
    candidates(d.before, d.after, top, bottom, downShifts, upShifts);
    // Identical list items may vote for many offsets in *both* directions.
    // Never prefer a downward guess just because we tried it first.
    QVector<Fit> matches;
    const auto check = [&](const QVector<int> &shifts, bool down, Fit &best) {
        best.down = down;
        for (const int shift : shifts) {
            const Fit fit = evaluate(d.before, d.after, top, bottom, shift, down);
            if (fit.accepted)
                matches.append(fit);
            if (!best.shift || (fit.accepted && !best.accepted)
                || (fit.accepted == best.accepted && fit.score > best.score))
                best = fit;
        }
    };
    check(downShifts, true, d.down);
    check(upShifts, false, d.up);
    if (matches.isEmpty())
        return false;

    Fit chosen = matches.first();
    if (matches.size() > 1) {
        // A single exact match over a substantial overlap can disambiguate
        // repeated rows with sparse identifiers. Otherwise wait for more data.
        const int most = qMax(d.down.equalRows, d.up.equalRows);
        int exact = 0;
        for (const Fit &fit : std::as_const(matches)) {
            if (fit.equalRows == fit.informativeRows && fit.equalRows * 3 >= most) {
                chosen = fit;
                ++exact;
            }
        }
        if (exact != 1) {
            d.ambiguous = true;
            return false;
        }
    }
    (chosen.down ? d.down : d.up) = chosen;
    result.kind = chosen.down ? Comparison::Down : Comparison::Up;
    result.shift = chosen.shift;
    result.top = chosen.start;
    result.bottom = chosen.end + chosen.shift;
    return true;
}

Stitcher::Comparison Stitcher::compare(const QImage &previousInput, const QImage &nextInput, Details *details)
{
    Comparison result;
    if (previousInput.isNull() || previousInput.size() != nextInput.size())
        return result;
    const auto rgb32 = [](const QImage &image) {
        return image.format() == QImage::Format_RGB32 ? image : image.convertToFormat(QImage::Format_RGB32);
    };
    const QImage previous = rgb32(previousInput);
    const QImage next = rgb32(nextInput);
    result.bottom = next.height();

    Details local;
    Details &d = details ? *details : local;
    d.bottom = next.height();
    const QVector<int> columns = changedColumns(previous, next);
    if (columns.size() < kMinChangedColumns) {
        d.strips = stripsOf(columns);
        result.kind = Comparison::Same;
        return result;
    }
    if (match(previous, next, columns, d, result))
        return result;
    if (d.ambiguous)
        return result;

    // Nothing fits. Columns that changed in place spoil every row they cross: a table of
    // contents beside the page that moved its highlight, say. Without them, does the
    // rest scroll? Columns are only left out when their details stayed put, so what
    // tells one position from another (line numbers, names) is always compared.
    const QVector<int> still = stillColumns(previous, next, columns, d.top, d.bottom);
    d.still = still;
    if (!still.isEmpty() && columns.size() - still.size() >= kMinChangedColumns) {
        QVector<int> moving;
        std::set_difference(columns.cbegin(), columns.cend(), still.cbegin(), still.cend(), std::back_inserter(moving));
        Details retry;
        Comparison again;
        again.bottom = next.height();
        if (match(previous, next, moving, retry, again) && again.kind != Comparison::Same) {
            retry.still = still;
            d = retry;
            return again;
        }
    }

    // Hover highlights, fading controls and inline media can spoil the hashes
    // of most rows at once. Compare the shapes in the moving part instead.
    const auto rowOf = [&](int row) { return previous.constScanLine(row); };
    auto edges = matchEdges(next, previous.height(), rowOf, columns.first(), columns.last() + 1,
                            false, d.top, d.bottom);
    if (!edges.found) {
        edges = matchBrightness(next, previous.height(), rowOf, columns.first(), columns.last() + 1,
                                false, d.top, d.bottom);
        d.byBrightness = edges.found;
    }
    if (edges.found) {
        d.byEdges = !d.byBrightness;
        result.kind = edges.offset > 0 ? Comparison::Down
                      : edges.offset < 0 ? Comparison::Up : Comparison::Same;
        result.shift = qAbs(edges.offset);
        result.top = edges.first + qMin(0, edges.offset);
        result.bottom = edges.last + qMax(0, edges.offset);
        return result;
    }

    // Still nothing. When at least half of the informative cells are still where they
    // were, nothing scrolled: part of the region changed in place (a video or an
    // animation playing, a card raised under the mouse), which is no reason to give up.
    // A scroll, or a jump too far, changes nearly every row of what scrolls.
    int cells = 0;
    int unchanged = 0;
    for (qsizetype c = 0; c < d.after.hash.size(); ++c) {
        if (d.after.informative[c]) {
            ++cells;
            unchanged += d.after.hash[c] == d.before.hash[c];
        }
    }
    if (unchanged * 2 >= cells) {
        result.kind = Comparison::Same;
        return result;
    }
    const auto changed = changedColumns(previous, next, kReducedRgb);
    if (changed.size() >= kMinChangedColumns) {
        Details retry;
        retry.reducedColor = true;
        Comparison again;
        if (match(previous, next, changed, retry, again)
            && (again.kind == Comparison::Down || again.kind == Comparison::Up)) {
            const Fit &fit = again.kind == Comparison::Down ? retry.down : retry.up;
            if (fit.equalRows >= 20 && fit.equalRows * 10 >= fit.informativeRows * 9) {
                d = std::move(retry);
                return again;
            }
        }
    }
    return result;
}


QString Stitcher::explain(const QImage &previousInput, const QImage &nextInput)
{
    if (previousInput.isNull() || previousInput.size() != nextInput.size())
        return QStringLiteral("the frames differ in size");
    const QImage previous = previousInput.convertToFormat(QImage::Format_RGB32);
    const QImage next = nextInput.convertToFormat(QImage::Format_RGB32);
    Details d;
    const Comparison comparison = compare(previous, next, &d);

    QString text = QStringLiteral("%1x%2 region, %3 columns changed")
                       .arg(next.width())
                       .arg(next.height())
                       .arg(d.strips.columns.size());
    if (d.strips.columns.size() < kMinChangedColumns)
        return text + QStringLiteral(": too few to tell a scroll");
    text += QStringLiteral(" (x %1); rows that stayed: %2 at the top, %3 at the bottom")
                .arg(runsOf(d.strips.columns, 8, 4))
                .arg(d.top)
                .arg(next.height() - d.bottom);
    if (!d.still.isEmpty())
        text += QStringLiteral("; changed in place (left out on a second try): x %1").arg(runsOf(d.still, 16, 4));
    if (d.byBrightness)
        return text + QStringLiteral("; brightness matched, shift %1").arg(comparison.shift);
    if (d.byEdges)
        return text + QStringLiteral("; contours matched, shift %1").arg(comparison.shift);
    if (comparison.kind == Comparison::Same)
        return text + QStringLiteral("; nothing scrolled");

    const auto share = [](const Fit &fit) { return fit.informativeRows ? 100 * fit.equalRows / fit.informativeRows : 0; };
    const auto describe = [&](const Fit &fit) {
        if (fit.shift == 0)
            return QStringLiteral("none");
        return QStringLiteral("%1 rows, %2 of %3 informative rows equal (75% needed), %4 of %5 strips follow it")
            .arg(fit.shift)
            .arg(fit.equalRows)
            .arg(fit.informativeRows)
            .arg(qPopulationCount(fit.agreeing))
            .arg(d.strips.count);
    };
    text += QStringLiteral("; best fit down %1; up %2").arg(describe(d.down), describe(d.up));
    if (comparison.kind != Comparison::Unmatched)
        text += QStringLiteral("; it fits");

    // At the position found, or the better one tried: the rows that disagree, and the
    // columns where they do. At the right position content that scrolled agrees
    // everywhere, so those columns show what did not scroll with it (a sidebar that
    // changes, an animation, an image loading).
    const Fit &fit = comparison.kind == Comparison::Down ? d.down
                     : comparison.kind == Comparison::Up ? d.up
                     : share(d.down) >= share(d.up) ? d.down
                                                    : d.up;
    if (fit.shift == 0) {
        return text + QStringLiteral("; nothing lines up: scrolled further than the region is tall, or the "
                                     "content was replaced");
    }
    const int strips = d.strips.count;
    QVector<int> badRows;
    QVector<int> badCount(next.width(), 0);
    for (int i = d.top; i < d.bottom - fit.shift; ++i) {
        const int nextRow = fit.down ? i : i + fit.shift;
        const int previousRow = fit.down ? i + fit.shift : i;
        if (std::memcmp(d.after.hash.constData() + qsizetype(nextRow) * strips,
                        d.before.hash.constData() + qsizetype(previousRow) * strips, sizeof(quint64) * strips)
            == 0) {
            continue;
        }
        badRows.append(nextRow);
        const auto *a = reinterpret_cast<const quint32 *>(next.constScanLine(nextRow));
        const auto *b = reinterpret_cast<const quint32 *>(previous.constScanLine(previousRow));
        for (const int x : d.strips.columns)
            badCount[x] += ((a[x] ^ b[x]) & 0xffffff) != 0;
    }
    QVector<int> badColumns;
    const int minimum = qMax(2, int(badRows.size() / 50));
    for (const int x : d.strips.columns) {
        if (badCount[x] >= minimum)
            badColumns.append(x);
    }
    if (badRows.isEmpty())
        return text;
    text += QStringLiteral("; rows that disagree there: %1").arg(runsOf(badRows, 8, 4));
    if (!badColumns.isEmpty())
        text += QStringLiteral("; columns where they do: x %1").arg(runsOf(badColumns, 16, 4));
    return text;
}

bool Stitcher::completeFrame(const QImage &frame, const QImage &reference, int position)
{
    if (isEmpty() || frame.size() != reference.size() || frame.format() != QImage::Format_RGB32)
        return false;
    QVector<int> filled;
    const size_t bytes = size_t(width()) * 4;
    for (int y = 0; y < frame.height(); ++y) {
        const uchar *row = reference.constScanLine(y);
        const uchar *next = frame.constScanLine(y);
        if (std::memcmp(row, next, bytes) == 0)
            continue;
        // All the old detail must still be in place. A jump never replaces
        // the original first frame, even when there is no overlap at all.
        if (std::memcmp(row, row + 4, bytes - 4) != 0)
            return false;
        if (std::memcmp(next, next + 4, bytes - 4) != 0)
            filled.append(y);
    }
    if (filled.size() < kMinMatches)
        return false;
    for (const int y : std::as_const(filled))
        writeRows(position + y, frame, y, 1);
    return true;
}

Stitcher::Outcome Stitcher::push(const QImage &input)
{
    m_lastAdded = 0;
    if (input.isNull())
        return Outcome::WrongSize;
    const QImage frame = input.format() == QImage::Format_RGB32 ? input
                                                                : input.convertToFormat(QImage::Format_RGB32);

    if (isEmpty()) {
        if (frame.height() > rowLimit(frame.width()))
            return Outcome::Full;
        // The first frame is the whole image so far; a canvas is only made once rows
        // are added, so a stitcher that never grows costs no memory of its own.
        m_canvas = frame;
        m_last = frame;
        m_height = frame.height();
        return Outcome::Started;
    }
    if (frame.size() != m_last.size())
        return Outcome::WrongSize;
    if (m_full)
        return Outcome::Full;

    Details details;
    const Comparison comparison = compare(m_last, frame, &details);
    switch (comparison.kind) {
    case Comparison::Same:
        return Outcome::Unchanged;
    case Comparison::Up:
        return Outcome::ScrolledUp;
    case Comparison::Unmatched:
        return Outcome::Lost;
    case Comparison::Down:
        break;
    }

    // The last frame's first row lies at image row m_height - height. This frame's
    // first row below its header lands `shift` rows further down; from there on the
    // frame replaces what is in the image (its overlap with the last frame and the
    // last frame's footer) and adds the rows that came into view, its own footer last.
    // Its header rows are left out: the header stays where the first frame had it.
    if (!extend(frame, m_height - frame.height() + comparison.shift, comparison))
        return Outcome::Full;
    countColumns(m_last, frame, comparison, details);
    m_last = frame;
    return Outcome::Appended;
}

// Only copy the overlap on the growing end. Prepending rotates the start
// of the canvas so a one-pixel upward step never shifts the whole long image.
bool Stitcher::extend(const QImage &frame, int position, const Comparison &match)
{
    const int add = position < 0 ? -position : position + frame.height() - m_height;
    if (add <= 0 || !reserve(m_height + add)) {
        m_full = true;
        return false;
    }
    if (position < 0) {
        m_origin = (m_origin + m_canvas.height() - add) % m_canvas.height();
        writeRows(0, frame, 0, match.bottom);
    } else {
        writeRows(position + match.top, frame, match.top, frame.height() - match.top);
    }
    m_lastAdded = add;
    m_height += add;
    m_appended = true;
    return true;
}

// Looks only at rows the two frames share where every strip that follows the scroll
// matched, so hover effects and the like are left out. On those rows, content that
// scrolled shows in `next` what `previous` showed `shift` rows lower; whatever does
// not, stayed put on the screen.
void Stitcher::countColumns(const QImage &previous, const QImage &next, const Comparison &comparison,
                            const Details &details)
{
    // Hover tints would make whole columns look stationary. Keep the last
    // reliable crop until another exact match can confirm a sidebar.
    if (details.byEdges || details.byBrightness)
        return;
    const int width = next.width();
    if (m_moved.size() != width) {
        m_moved = QVector<int>(width, 0);
        m_stayedPut = QVector<int>(width, 0);
    }
    enum : quint8 { Undecided, Moved, StayedPut };
    QVector<quint8> verdict(width, Undecided);

    // Columns of the strips that follow agree on those rows by their hashes; they
    // moved if they changed there. All others are checked pixel by pixel, every row.
    // Of those, only the ones left out of matching (the strip at the right) can count
    // as moved: in a strip that does not follow, a change in place that happens to
    // fit (a highlight leaving a row) says nothing, while one that does not fit says
    // the column stayed put.
    const quint64 following = details.down.agreeing;
    const int strips = details.strips.count;
    QVector<quint8> kind(width, 0);     // 0 left out of matching, 1 in a strip, 2 in a strip that follows
    QVector<int> waiting;
    for (qsizetype i = 0; i < details.strips.columns.size(); ++i) {
        const int x = details.strips.columns[i];
        kind[x] = (following >> details.strips.stripOf[i] & 1) ? 2 : 1;
        if (kind[x] == 2)
            waiting.append(x);
    }
    QVector<int> others;
    for (int x = 0; x < width; ++x) {
        if (kind[x] != 2)
            others.append(x);
    }

    const int shift = comparison.shift;
    const quint32 colorMask = details.reducedColor ? kReducedRgb : 0xffffff;
    for (int i = comparison.top; i < comparison.bottom - shift; ++i) {
        const quint64 *cellsNow = details.after.hash.constData() + qsizetype(i) * strips;
        const quint64 *cellsThen = details.before.hash.constData() + qsizetype(i + shift) * strips;
        bool matched = true;
        for (int k = 0; k < strips && matched; ++k)
            matched = !(following >> k & 1) || cellsNow[k] == cellsThen[k];
        if (!matched)
            continue;
        const auto *now = reinterpret_cast<const quint32 *>(next.constScanLine(i));
        const auto *before = reinterpret_cast<const quint32 *>(previous.constScanLine(i));
        const auto *scrolled = reinterpret_cast<const quint32 *>(previous.constScanLine(i + shift));
        qsizetype kept = 0;
        for (const int x : std::as_const(waiting)) {
            if (((now[x] ^ before[x]) & colorMask) != 0)
                verdict[x] = Moved;
            else
                waiting[kept++] = x;
        }
        waiting.resize(kept);
        kept = 0;
        for (const int x : std::as_const(others)) {
            if (((now[x] ^ scrolled[x]) & colorMask) != 0) {
                verdict[x] = StayedPut;
                continue;
            }
            if (kind[x] == 0 && ((now[x] ^ before[x]) & colorMask) != 0)
                verdict[x] = Moved;
            others[kept++] = x;
        }
        others.resize(kept);
    }

    for (int x = 0; x < width; ++x) {
        m_moved[x] += verdict[x] == Moved;
        m_stayedPut[x] += verdict[x] == StayedPut;
    }
}

void Stitcher::writeRows(int target, const QImage &src, int first, int count)
{
    const int start = (m_origin + target) % m_canvas.height();
    const int contiguous = qMin(count, m_canvas.height() - start);
    copyRows(m_canvas, start, src, first, contiguous);
    if (contiguous < count)
        copyRows(m_canvas, 0, src, first + contiguous, count - contiguous);
}

int Stitcher::rowLimit(int width) const
{
    return int(qMax<qint64>(0, qMin<qint64>(m_maxHeight, m_maxBytes / qMax<qint64>(1, qint64(width) * 4))));
}

bool Stitcher::reserve(int rows)
{
    const int limit = rowLimit(m_canvas.width());
    if (rows > limit)
        return false;
    // The first frame doubles as the canvas until rows are added (and may be shared
    // with whoever grabbed it), so writing always needs a canvas of our own first.
    if (rows <= m_canvas.height() && m_appended)
        return true;

    // Double small captures to avoid frequent reallocations. Long images
    // grow by at most half their size or 32 MiB, whichever is smaller.
    // In particular a single new row cannot reserve another 100+ MiB.
    const int capacity = m_canvas.height();
    const qint64 rowBytes = qint64(m_canvas.width()) * 4;
    const int extra = capacity * rowBytes < (16 << 20)
                          ? capacity : qMin(capacity / 2, int((32 << 20) / rowBytes));
    QImage grown(m_canvas.width(), qMin(limit, qMax(rows, capacity + extra)), QImage::Format_RGB32);
    if (grown.isNull())
        return false;
    const int contiguous = qMin(m_height, m_canvas.height() - m_origin);
    copyRows(grown, 0, m_canvas, m_origin, contiguous);
    if (contiguous < m_height)
        copyRows(grown, contiguous, m_canvas, 0, m_height - contiguous);
    m_origin = 0;
    m_canvas = grown;
    return true;
}

QImage Stitcher::image() const
{
    return tail(m_height);
}

QImage Stitcher::tail(int rows) const
{
    const int count = qBound(0, rows, m_height);
    if (!count)
        return {};
    QImage output(width(), count, QImage::Format_RGB32);
    if (!output.isNull()) {
        for (int row = 0; row < count; ++row)
            std::memcpy(output.scanLine(row), scanLine(m_height - count + row), size_t(width()) * 4);
    }
    return output;
}
