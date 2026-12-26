#pragma once

#include <QFont>
#include <QImage>
#include <QPainter>
#include <QRandomGenerator>

namespace CommentFeed {

constexpr int kFeedWidth = 620;
constexpr int kFeedHeight = 570;

// Similar-looking comments, each with an avatar, text, a changing counter
// and a common footer. No real screenshots are needed to reproduce hover.
inline QImage commentPage(int seed, bool dark)
{
    QImage page(kFeedWidth, 6000, QImage::Format_RGB32);
    page.fill(dark ? QColor("#101216") : QColor("#ffffff"));
    QRandomGenerator random(seed);
    QPainter p(&page);
    QFont font(QStringLiteral("Segoe UI"));
    font.setPixelSize(17);
    p.setFont(font);
    p.setRenderHint(QPainter::Antialiasing);
    for (int y = 0; y < page.height(); y += 136) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor::fromHsv(random.bounded(360), 160, 190));
        p.drawEllipse(16, y + 12, 42, 42);
        p.setPen(dark ? QColor("#ebedf0") : QColor("#171920"));
        p.drawText(73, y + 26, QStringLiteral("User %1    @author   ·   2h").arg(random.generate()));
        for (int line : {55, 81}) {
            QString text;
            for (int word = 0; word < 7; ++word)
                text += QString::number(random.bounded(999999)) + QLatin1Char(' ');
            p.drawText(73, y + line, text);
        }
        p.setPen(QColor("#7a8491"));
        p.drawText(73, y + 113, QStringLiteral("Reply                 Share                 Like                 Views"));
        p.fillRect(0, y + 135, page.width(), 1, QColor("#858993"));
    }
    p.end();
    return page;
}

// The player scrolls with the post and changes every pixel on every frame.
// Only the comments outside the player can reliably tell us how far we moved.
inline QImage videoFrame(const QImage &page, int offset, int phase, bool dark)
{
    QImage frame = page.copy(0, offset, kFeedWidth, kFeedHeight);
    QPainter p(&frame);
    const int hover = (offset + 360) / 136 * 136 - offset;
    QColor tint = dark ? Qt::white : Qt::black;
    tint.setAlpha(5 + phase % 7);
    p.fillRect(0, hover - 136, kFeedWidth, 272, tint);
    QImage video(528, 326, QImage::Format_RGB32);
    QRandomGenerator random(phase + 230);
    for (int y = 0; y < video.height(); ++y) {
        auto *row = reinterpret_cast<quint32 *>(video.scanLine(y));
        for (int x = 0; x < video.width(); ++x)
            row[x] = 0xff000000 | random.generate();
    }
    p.drawImage(72, 816 - offset, video);
    p.fillRect(0, 0, kFeedWidth, 46, QColor("#233647"));
    p.setPen(Qt::white);
    p.drawText(16, 28, QStringLiteral("Comments"));
    p.end();
    return frame;
}

} // namespace CommentFeed
