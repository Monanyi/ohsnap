#pragma once

#include "scroll/ScrollStitcher.h"

#include <QObject>
#include <QThreadPool>

#include <optional>

// A bounded serial queue. Only its worker touches the document. All signals
// are delivered on the owner thread, including the final image after drain().
class StitchQueue : public QObject
{
    Q_OBJECT

public:
    struct Batch {
        QImage frame;
        QImage bridge;  // intermediate view to retry if the final view jumps too far
        QSize previewSize;
        bool diagnostics = false;
    };
    struct Update {
        ScrollStitcher::Outcome outcome;
        int width = 0;
        int height = 0;
        int position = 0;
        int left = 0;
        int added = 0;
        int previewStart = 0;
        int previewRows = 0;
        QImage preview;
        QString diagnostic;
        qint64 elapsed = 0;
    };

    explicit StitchQueue(QObject *parent = nullptr);
    ~StitchQueue() override;
    void submit(Batch batch);
    void drain();
    void cancel();
    bool idle() const { return !m_busy && !m_pending; }

signals:
    void updated(const StitchQueue::Update &update);
    void exported(const QImage &image);

private:
    void dispatch();
    Update process(const Batch &batch);

    QThreadPool m_pool;
    ScrollStitcher m_document;
    std::optional<Batch> m_pending;
    bool m_busy = false;
    bool m_cancelled = false;
    bool m_export = false;
    int m_dumped = 0;
    bool m_lost = false;
};
