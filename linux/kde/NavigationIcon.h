#pragma once

#include <QApplication>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>

namespace summit::kde {

// The Qt shell can run without a desktop icon theme, or with only part of
// one. Keep the navigation controls legible and at the same optical size.
enum class NavigationIcon { Back, Forward, Reload, Stop, Star, Saved, Shield, ShieldOff, NewTab, Menu,
    Download, Tweaks, Vpn, Reader, Tabs, Pin, MainWindow };

inline QIcon navigationIcon(NavigationIcon glyph, QColor ink = QApplication::palette().color(QPalette::WindowText))
{
    const QString key = QStringLiteral("summit-nav-%1-%2").arg(int(glyph)).arg(ink.rgba());
    QPixmap pixmap;
    if (QPixmapCache::find(key, &pixmap))
        return QIcon(pixmap);
    pixmap = QPixmap(60, 60);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.scale(3, 3);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(ink, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int x, int y, int u, int v) { p.drawLine(x, y, u, v); };
    switch (glyph) {
    case NavigationIcon::Back:
    case NavigationIcon::Forward:
        if ((glyph == NavigationIcon::Forward) != QApplication::isRightToLeft()) {
            p.translate(20, 0);
            p.scale(-1, 1);
        }
        line(3, 10, 17, 10);
        p.drawPolyline(QPolygonF{{9, 4}, {3, 10}, {9, 16}});
        break;
    case NavigationIcon::Reload:
        p.drawArc(QRectF(3, 3, 14, 14), 35 * 16, 305 * 16);
        p.drawPolyline(QPolygonF{{16, 2}, {16, 6}, {12, 6}});
        break;
    case NavigationIcon::Stop:
        line(4, 4, 16, 16);
        line(4, 16, 16, 4);
        break;
    case NavigationIcon::Saved:
    case NavigationIcon::Star:
        if (glyph == NavigationIcon::Saved)
            p.setBrush(ink);
        p.drawPolygon(QPolygonF{{10, 2}, {12.5, 7}, {18, 8}, {14, 12}, {15, 17.5},
            {10, 15}, {5, 17.5}, {6, 12}, {2, 8}, {7.5, 7}});
        break;
    case NavigationIcon::Shield:
    case NavigationIcon::ShieldOff: {
        QPainterPath path;
        path.moveTo(3.5, 4.5);
        path.lineTo(10, 2);
        path.lineTo(16.5, 4.5);
        path.cubicTo(16.5, 12, 16, 14.5, 10, 18);
        path.cubicTo(4, 14.5, 3.5, 12, 3.5, 4.5);
        p.drawPath(path);
        if (glyph == NavigationIcon::ShieldOff)
            line(2, 2, 18, 18);
        else
            p.drawPolyline(QPolygonF{{7, 9.5}, {9, 11.5}, {13, 7.5}});
        break;
    }
    case NavigationIcon::NewTab:
        line(3, 10, 17, 10);
        line(10, 3, 10, 17);
        break;
    case NavigationIcon::Menu:
        for (int y : {5, 10, 15})
            line(3, y, 17, y);
        break;
    case NavigationIcon::Download:
        line(10, 2, 10, 13);
        p.drawPolyline(QPolygonF{{5, 8}, {10, 13}, {15, 8}});
        line(3, 17, 17, 17);
        break;
    case NavigationIcon::Tweaks:
        for (int y : {6, 14}) {
            int x = y == 6 ? 7 : 13;
            line(2, y, x - 2, y);
            line(x + 2, y, 18, y);
            p.drawEllipse(QPoint(x, y), 2, 2);
        }
        break;
    case NavigationIcon::Vpn:
        p.drawEllipse(QPoint(10, 10), 8, 8);
        p.drawEllipse(QPoint(10, 10), 4, 8);
        line(2, 10, 18, 10);
        break;
    case NavigationIcon::Reader:
        p.drawRoundedRect(QRectF(3, 2, 14, 16), 2, 2);
        line(7, 6, 13, 6);
        line(7, 10, 13, 10);
        line(7, 14, 10, 14);
        break;
    case NavigationIcon::Tabs:
        p.drawPolyline(QPolygonF{{5, 8}, {10, 13}, {15, 8}});
        break;
    case NavigationIcon::Pin:
        line(6, 2, 14, 2);
        p.drawPolygon(QPolygonF{{7.5, 2}, {12.5, 2}, {12.5, 8}, {15.5, 12}, {4.5, 12}, {7.5, 8}});
        line(10, 12, 10, 18);
        break;
    case NavigationIcon::MainWindow:
        p.drawRoundedRect(QRectF(2, 3, 16, 14), 2, 2);
        line(2, 7, 18, 7);
        break;
    }
    p.end();
    QPixmapCache::insert(key, pixmap);
    return QIcon(pixmap);
}

} // namespace summit::kde
