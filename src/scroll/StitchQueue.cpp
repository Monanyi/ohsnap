#include "StitchQueue.h"

#include <QDir>
#include <QElapsedTimer>
#include <QtMath>

StitchQueue::StitchQueue(QObject *parent)
    : QObject(parent)
{
    m_pool.setMaxThreadCount(1);
}

StitchQueue::~StitchQueue()
{
    cancel();
    m_pool.waitForDone();
}

void StitchQueue::cancel()
{
    m_cancelled = true;
    m_pending.reset();
    m_pool.clear();
}

void StitchQueue::submit(Batch batch)
{
    if (m_cancelled || m_export || batch.frame.isNull())
        return;
    // Keep the newest view under load. Preserve a waypoint for a fast fling.
    if (m_pending)
        batch.bridge = m_pending->frame;
    m_pending = std::move(batch);
    dispatch();
}

void StitchQueue::drain()
{
    m_export = true;
    dispatch();
}

void StitchQueue::dispatch()
{
    if (m_cancelled || m_busy)
        return;
    if (m_pending) {
        m_busy = true;
        Batch batch = std::move(*m_pending);
        m_pending.reset();
        m_pool.start([this, batch = std::move(batch)] {
            const Update update = process(batch);
            QMetaObject::invokeMethod(this, [this, update] {
                m_busy = false;
                if (!m_cancelled) {
                    emit updated(update);
                    dispatch();
                }
            }, Qt::QueuedConnection);
        });
    } else if (m_export) {
        m_busy = true;
        m_pool.start([this] {
            const QImage image = m_document.image();
            QMetaObject::invokeMethod(this, [this, image] {
                m_busy = false;
                m_export = false;
                if (!m_cancelled)
                    emit exported(image);
            }, Qt::QueuedConnection);
        });
    }
}

StitchQueue::Update StitchQueue::process(const Batch &batch)
{
    using Outcome = ScrollStitcher::Outcome;
    QElapsedTimer elapsed;
    elapsed.start();
    Update result;
    const int oldHeight = m_document.height();
    const int oldPosition = m_document.position();
    const auto push = [&](const QImage &frame) {
        const Outcome outcome = m_document.push(frame);
        static const QString dump = qEnvironmentVariable("OHSNAP_SCROLL_DUMP");
        if (!dump.isEmpty()) {
            frame.save(QDir(dump).filePath(QStringLiteral("%1-%2.bmp")
                           .arg(++m_dumped, 4, 10, QLatin1Char('0'))
                           .arg(QLatin1String(ScrollStitcher::outcomeName(outcome)))));
        }
        return outcome;
    };
    if (m_document.isEmpty() && !batch.bridge.isNull()) {
        const auto movement = Stitcher::compare(batch.bridge, batch.frame).kind;
        if (movement == Stitcher::Comparison::Down || movement == Stitcher::Comparison::Up)
            push(batch.bridge);
    }
    result.outcome = push(batch.frame);
    if (result.outcome == Outcome::Lost && !batch.bridge.isNull()) {
        const auto step = push(batch.bridge);
        if (step != Outcome::Lost)
            result.outcome = push(batch.frame);
    }
    if (result.outcome == Outcome::Lost && !m_lost && batch.diagnostics)
        result.diagnostic = m_document.explain(batch.frame);
    m_lost = result.outcome == Outcome::Lost;
    result.height = m_document.height();
    result.width = m_document.width();
    result.left = m_document.firstColumn();
    result.position = m_document.position();
    result.added = result.height - (oldHeight ? oldHeight : qMin(result.height, batch.frame.height()));

    // Show the located viewport and a little context on either side. A
    // backward scroll inside the document also moves this preview.
    if (result.height && !batch.previewSize.isEmpty()
        && (result.added || result.position != oldPosition || result.outcome == Outcome::Refreshed
            || result.outcome == Outcome::Started)) {
        const int view = batch.frame.height();
        const int fill = qCeil(qreal(batch.previewSize.height()) * result.width / batch.previewSize.width());
        result.previewRows = qMin(result.height, qMax(view + view / 2, fill));
        result.previewStart = qBound(0, result.position - (result.previewRows - view) / 2,
                                     result.height - result.previewRows);
        result.preview = m_document.slice(result.previewStart, result.previewRows)
                             .scaled(batch.previewSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    result.elapsed = elapsed.elapsed();
    return result;
}
