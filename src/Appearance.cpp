#include "Appearance.h"

#include <QMenu>
#include <QPainter>

namespace Appearance {

static void draw(QPainter &p, Symbol symbol)
{
    const auto line = [&p](int x1, int y1, int x2, int y2) { p.drawLine(x1, y1, x2, y2); };
    switch (symbol) {
    case Symbol::Capture:
        for (int i = 0; i < 4; ++i) {
            line(3, 9, 3, 5);
            p.drawArc(QRectF(3, 3, 4, 4), 90 * 16, 90 * 16);
            line(5, 3, 9, 3);
            p.translate(24, 0);
            p.rotate(90);
        }
        p.setBrush(p.pen().color());
        p.drawEllipse(QPointF(12, 12), 2, 2);
        break;
    case Symbol::General:
        for (int i : {0, 1}) {
            const int y = 7 + i * 10;
            const int x = i ? 15 : 9;
            line(3, y, x - 3, y);
            line(x + 3, y, 21, y);
            p.drawEllipse(QPoint(x, y), 3, 3);
        }
        break;
    case Symbol::Hotkey:
        p.drawRoundedRect(QRectF(2, 5, 20, 14), 3, 3);
        for (int x = 6; x <= 18; x += 4)
            for (int y : {9, 12})
                p.drawPoint(x, y);
        line(8, 15, 16, 15);
        break;
    case Symbol::Pin:
        p.translate(12, 12);
        p.rotate(35);
        p.translate(-12, -12);
        line(7, 3, 17, 3);
        p.drawPolyline(QPolygon{{8, 3}, {8, 10}, {5, 13}, {5, 14}, {19, 14}, {19, 13}, {16, 10}, {16, 3}});
        line(12, 14, 12, 22);
        break;
    case Symbol::Scroll:
        line(4, 3, 20, 3);
        line(4, 21, 20, 21);
        line(12, 6, 12, 18);
        p.drawPolyline(QPolygon{{8, 10}, {12, 6}, {16, 10}});
        p.drawPolyline(QPolygon{{8, 14}, {12, 18}, {16, 14}});
        break;
    case Symbol::Copy:
        p.drawRoundedRect(QRectF(8, 8, 13, 13), 3, 3);
        p.drawPolyline(QPolygon{{5, 16}, {3, 16}, {3, 3}, {16, 3}, {16, 5}});
        break;
    case Symbol::Save:
        line(12, 3, 12, 15);
        p.drawPolyline(QPolygon{{7, 10}, {12, 15}, {17, 10}});
        p.drawPolyline(QPolygon{{4, 15}, {4, 20}, {20, 20}, {20, 15}});
        break;
    case Symbol::Folder:
        p.drawPolygon(QPolygon{{3, 5}, {10, 5}, {12, 8}, {21, 8}, {21, 19}, {3, 19}});
        line(3, 11, 21, 11);
        break;
    case Symbol::Reset:
        p.drawArc(QRect(4, 4, 16, 16), -148 * 16, 282 * 16);
        p.drawPolyline(QPolygon{{5, 3}, {5, 9}, {11, 9}});
        break;
    case Symbol::Pause:
        line(8, 5, 8, 19);
        line(16, 5, 16, 19);
        break;
    case Symbol::Play:
        p.drawPolygon(QPolygon{{7, 4}, {19, 12}, {7, 20}});
        break;
    case Symbol::Close:
        line(6, 6, 18, 18);
        line(6, 18, 18, 6);
        break;
    }
}

QIcon icon(Symbol symbol, const QColor &color)
{
    QIcon result;
    for (int size : {16, 18, 20, 24, 32, 40, 48}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 24.0, size / 24.0);
        p.setPen(QPen(color, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        draw(p, symbol);
        p.end();
        result.addPixmap(pixmap);
    }
    return result;
}

QIcon logo()
{
    QIcon result;
    for (int size : {16, 20, 24, 32, 40, 48, 64, 96}) {
        QPixmap pixmap(size, size);
        pixmap.fill(Qt::transparent);
        QPainter p(&pixmap);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(size / 32.0, size / 32.0);
        QLinearGradient gradient(0, 0, 30, 32);
        gradient.setColorAt(0, QColor("#647eff"));
        gradient.setColorAt(1, QColor("#4934cc"));
        p.setPen(Qt::NoPen);
        p.setBrush(gradient);
        p.drawRoundedRect(QRectF(0, 0, 32, 32), 9, 9);
        p.translate(4, 4);
        p.setPen(QPen(Qt::white, 2.5, Qt::SolidLine, Qt::RoundCap));
        draw(p, Symbol::Capture);
        p.end();
        result.addPixmap(pixmap);
    }
    return result;
}

QString panelStyle()
{
    return QStringLiteral(
        "#toolbar, #scrollPanel { background: #1b2032; border: 1px solid #424b65; border-radius: 12px; }"
        "QLabel, QToolButton { color: #eff2ff; font: 13px 'Microsoft YaHei UI'; }"
        "QToolButton { background: transparent; border: none; border-radius: 7px; padding: 7px 9px; }"
        "QToolButton:hover { background: #353e57; } QToolButton:pressed { background: #48536d; }"
        "QToolButton#primary { background: #5362e8; color: white; }"
        "QToolButton#primary:hover { background: #6575fa; } QToolButton#primary:pressed { background: #4150cc; }"
        "QToolButton#cancel:hover { background: #823c55; }"
        "QToolButton:disabled, QToolButton#primary:disabled { color: #929ab3; background: #2a3146; }"
        "QLabel#title { font-weight: bold; font-size: 15px; }"
        "QLabel#preview { background: #101422; border: 1px solid #363e56; border-radius: 6px; }"
        "QLabel#dimensions { color: #b9c6ff; font: bold 15px 'Segoe UI'; }"
        "QLabel#status { color: #c6cde1; }");
}

void styleMenu(QMenu *menu)
{
    menu->setStyleSheet(QStringLiteral(
        "QMenu { background: #fff; color: #20263a; padding: 5px; border: 1px solid #d8deee;"
        " font: 13px 'Microsoft YaHei UI'; }"
        "QMenu::item { padding: 7px 24px 7px 30px; border-radius: 5px; }"
        "QMenu::item:selected { background: #edf0ff; color: #3744c5; }"
        "QMenu::item:disabled { color: #9299ab; }"
        "QMenu::separator { height: 1px; background: #e5e8f0; margin: 4px 8px; }"));
}

} // namespace Appearance
