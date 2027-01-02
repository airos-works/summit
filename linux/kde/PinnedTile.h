// Summit for KDE: the tile of a pinned tab in the vertical tabs' sidebar.
#pragma once

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>

#include <algorithm>
#include <functional>
#include <optional>

namespace summit::kde {

// A pinned tab in the sidebar's grid: its site's icon on a
// rounded tile, highlighted while selected (checked), its audio state as a
// badge (which mutes or unmutes it).
class PinnedTile final : public QToolButton {
public:
    explicit PinnedTile(QWidget* parent)
        : QToolButton(parent)
    {
        setCheckable(true);
        setAutoRaise(true);
        setAttribute(Qt::WA_Hover);
        setFixedSize(40, 34);
        setIconSize(QSize(16, 16));
        setAcceptDrops(true);
    }
    QIcon badge, left; // left: it is on another page than its pin's (#1357)
    std::function<void()> badgeClicked;
    // A pinned tab's unread count (#632): the badge's text ("" a dot), or
    // none; shown at the top left.
    std::optional<QString> unread;
    bool marked = false; // a drag would go into it
protected:
    QRect badgeRect() const { return QRect(width() - 15, 1, 14, 14); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor highlight = palette().color(QPalette::Highlight);
        QColor fill = palette().color(QPalette::WindowText);
        fill.setAlphaF(isDown() ? 0.18 : underMouse() ? 0.12 : 0.07);
        if (isChecked()) {
            fill = highlight;
            fill.setAlphaF(0.28);
        }
        QColor border = highlight;
        border.setAlphaF(hasFocus() ? 1.0 : 0.7);
        painter.setPen(marked ? QPen(highlight, 2) : isChecked() || hasFocus() ? QPen(border, 1) : Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
        const QSize size = iconSize();
        icon().paint(&painter, QRect(QPoint((width() - size.width()) / 2, (height() - size.height()) / 2), size));
        if (!badge.isNull())
            badge.paint(&painter, badgeRect().adjusted(1, 1, -1, -1));
        if (!left.isNull())
            left.paint(&painter, QRect(width() - 14, height() - 14, 11, 11));
        if (unread) {
            QFont font = painter.font();
            font.setPixelSize(9);
            font.setBold(true);
            painter.setFont(font);
            const int width = unread->isEmpty() ? 8 : std::max(14, QFontMetrics(font).horizontalAdvance(*unread) + 6);
            const QRectF pill = unread->isEmpty() ? QRectF(3, 3, 8, 8) : QRectF(1, 1, width, 14);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0xe0, 0x1b, 0x24));
            painter.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
            if (!unread->isEmpty()) {
                painter.setPen(Qt::white);
                painter.drawText(pill, Qt::AlignCenter, *unread);
            }
        }
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && !badge.isNull() && badgeClicked && badgeRect().contains(event->position().toPoint())) {
            badgeClicked();
            return;
        }
        QToolButton::mousePressEvent(event);
    }
};

} // namespace summit::kde
