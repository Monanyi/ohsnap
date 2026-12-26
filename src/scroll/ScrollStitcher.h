#pragma once

#include "scroll/Stitcher.h"

#include <utility>

// One growing document. Position is the last successfully placed viewport's
// top row, in document pixels. Only an overhang can extend the document.
class ScrollStitcher
{
public:
    enum class Outcome {
        Started,
        Refreshed,  // the last view finished loading
        GrewDown,
        GrewUp,
        Inside,
        Unchanged,
        Lost,       // both position and document preserved
        Full,
        WrongSize,
    };

    explicit ScrollStitcher(int maxHeight = Stitcher::kDefaultMaxHeight,
                            qint64 maxBytes = Stitcher::kDefaultMaxBytes);

    // An optional intermediate view can bridge a fast scroll before we
    // resort to searching the document for a previously seen position.
    Outcome push(const QImage &frame, const QImage &bridge = {});
    static const char *outcomeName(Outcome outcome);
    bool isEmpty() const { return m_document.isEmpty(); }
    int width() const;
    int height() const { return m_document.height(); }
    int position() const { return m_position; }
    int firstColumn() const { return columns().first; }
    int lastAdded() const { return m_lastAdded; }
    QImage image() const { return slice(0, height()); }
    QImage newestEnd(int rows, bool *atTop) const;
    QImage slice(int first, int count) const;
    QImage preview(int first, int count, const QSize &bounds) const;
    QString explain(const QImage &frame) const { return Stitcher::explain(m_previous, frame); }

private:
    std::pair<int, int> columns() const;
    void checkInnerMotion(const QImage &reference, const QImage &frame,
                          Stitcher::Comparison &match, Stitcher::Details &details) const;
    Outcome place(const QImage &frame, int top, const QImage &reference,
                  const Stitcher::Comparison &match, Stitcher::Details &details);

    Stitcher m_document;
    QImage m_topFrame;
    QImage m_previous;
    Stitcher::Comparison m_lastMotion;
    int m_position = 0;
    int m_direction = 0;
    bool m_grewUpLast = false;
    int m_lastAdded = 0;
};
