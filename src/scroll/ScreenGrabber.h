#pragma once

#include <QImage>
#include <QRect>

// Captures one fixed screen region again and again, in physical pixels.
// Keeps its GDI objects between captures; use it on one thread only.
class ScreenGrabber
{
public:
    explicit ScreenGrabber(const QRect &nativeRect);
    ~ScreenGrabber();

    ScreenGrabber(const ScreenGrabber &) = delete;
    ScreenGrabber &operator=(const ScreenGrabber &) = delete;

    QRect rect() const { return m_rect; }

    // The region as it is on screen now (Format_RGB32, a copy); null on failure.
    QImage grab();

private:
    QRect m_rect;
    void *m_screenDc = nullptr;
    void *m_memoryDc = nullptr;
    void *m_bitmap = nullptr;
    void *m_oldBitmap = nullptr;
    uchar *m_bits = nullptr;
};
