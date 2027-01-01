// Summit for KDE: the page area while a tab tiling is on screen (#336,
// docs/tab-tiling.md), as GNOME's TileArea: a page of the window's stack
// that lays out the tiles' page widgets (moved here from their tabs) in the
// frames core TabTiling gives, draws the focused tile's ring in the gaps and
// lets the gaps be dragged as splitters. A press in a tile that is not
// focused focuses it before the page gets it.
#pragma once

#include "core/TabTiling.h"

#include <QPointer>
#include <QWidget>
#include <functional>
#include <vector>

namespace summit::kde {
class TileArea final : public QWidget {
public:
    struct Callbacks {
        std::function<void(int64_t tab)> focus;
        std::function<void(size_t index, float position, const summit::TileRect& area)> splitter;
        std::function<void(size_t index, const summit::TileRect& area)> equalize; // a double click on it
    };
    TileArea(Callbacks, QWidget* parent);
    // Where tiles go: inside the margin for the ring.
    summit::TileRect area() const;
    // The tiling, each tab's page widget (order of Tabs(), null when it has
    // no page), the focused tab; widgets no longer tiles go to release.
    void setTiles(const summit::TabTiling&, const std::vector<QWidget*>& widgets, int64_t focused,
        const std::function<void(int64_t tab, QWidget*)>& release);
    void clear(const std::function<void(int64_t tab, QWidget*)>& release) { setTiles({}, {}, 0, release); }
    // The frame of tab's tile, if it is one.
    std::optional<summit::TileRect> frameOf(int64_t tab) const;

protected:
    void resizeEvent(QResizeEvent*) override;
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    bool eventFilter(QObject*, QEvent*) override;

private:
    struct Tile {
        int64_t tab = 0;
        QPointer<QWidget> widget;
    };
    void layoutTiles();
    Callbacks m_callbacks;
    summit::TabTiling m_tiling;
    std::vector<Tile> m_tiles;
    int64_t m_focused = 0;
    int m_dragging = -1;
    float m_dragStart = 0;
    QPointF m_pressAt;
};
}
