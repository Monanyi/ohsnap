#include "ScreenGrabber.h"

#include <windows.h>

ScreenGrabber::ScreenGrabber(const QRect &nativeRect)
    : m_rect(nativeRect)
{
    if (m_rect.isEmpty())
        return;
    HDC screen = GetDC(nullptr);
    if (!screen)
        return;
    m_screenDc = screen;
    HDC memory = CreateCompatibleDC(screen);
    if (!memory)
        return;
    m_memoryDc = memory;

    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = m_rect.width();
    info.bmiHeader.biHeight = -m_rect.height();     // top-down, like QImage
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap)
        return;
    m_bitmap = bitmap;
    m_bits = static_cast<uchar *>(bits);
    m_oldBitmap = SelectObject(memory, bitmap);
}

ScreenGrabber::~ScreenGrabber()
{
    if (m_memoryDc) {
        if (m_oldBitmap)
            SelectObject(static_cast<HDC>(m_memoryDc), static_cast<HGDIOBJ>(m_oldBitmap));
        DeleteDC(static_cast<HDC>(m_memoryDc));
    }
    if (m_bitmap)
        DeleteObject(static_cast<HGDIOBJ>(m_bitmap));
    if (m_screenDc)
        ReleaseDC(nullptr, static_cast<HDC>(m_screenDc));
}

QImage ScreenGrabber::grab()
{
    if (!m_bits)
        return {};
    if (!BitBlt(static_cast<HDC>(m_memoryDc), 0, 0, m_rect.width(), m_rect.height(),
                static_cast<HDC>(m_screenDc), m_rect.x(), m_rect.y(), SRCCOPY)) {
        return {};
    }
    GdiFlush();

    // GDI does not promise anything about the fourth byte of a 32-bit pixel (it
    // happens to be 0xff on the machines tried), while Format_RGB32 requires 0xff
    // there, as Qt's own screen grabs ensure; read as alpha, 0 would make the image
    // invisible. So set it rather than rely on it.
    QImage image(m_rect.width(), m_rect.height(), QImage::Format_RGB32);
    if (image.isNull())
        return {};
    const auto *source = reinterpret_cast<const quint32 *>(m_bits);
    for (int y = 0; y < image.height(); ++y) {
        const quint32 *from = source + qsizetype(y) * image.width();
        auto *to = reinterpret_cast<quint32 *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x)
            to[x] = from[x] | 0xff000000u;
    }
    return image;
}
