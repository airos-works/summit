#include "kde/TileArea.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <algorithm>
#include <utility>
#include <cstdlib>

namespace summit::kde {
TileArea::TileArea(Callbacks callbacks, QWidget* parent)
    : QWidget(parent)
    , m_callbacks(std::move(callbacks))
{
    setMouseTracking(true);
    setAutoFillBackground(true);
}

summit::TileRect TileArea::area() const
{
    const float margin = summit::kTileMargin;
    return { margin, margin, static_cast<float>(width() - 1) - margin, static_cast<float>(height() - 1) - margin };
}

void TileArea::setTiles(const summit::TabTiling& tiling, const std::vector<QWidget*>& widgets, int64_t focused,
    const std::function<void(int64_t tab, QWidget*)>& release)
{
    const auto tabs = tiling.Tabs();
    for (auto it = m_tiles.begin(); it != m_tiles.end();) {
        auto at = std::find(tabs.begin(), tabs.end(), it->tab);
        if (it->widget && at != tabs.end() && widgets[at - tabs.begin()] == it->widget.data()) {
            ++it;
            continue;
        }
        QPointer<QWidget> widget = it->widget;
        const int64_t tab = it->tab;
        it = m_tiles.erase(it);
        if (widget) {
            widget->removeEventFilter(this);
            release(tab, widget);
        }
    }
    for (size_t i = 0; i < tabs.size(); ++i) {
        QWidget* widget = i < widgets.size() ? widgets[i] : nullptr;
        if (!widget || std::any_of(m_tiles.begin(), m_tiles.end(), [&](const Tile& tile) { return tile.widget == widget; }))
            continue;
        widget->setParent(this);
        widget->installEventFilter(this);
        widget->show();
        m_tiles.push_back({ tabs[i], widget });
    }
    m_tiling = tiling;
    m_focused = focused;
    layoutTiles();
    update();
}

std::optional<summit::TileRect> TileArea::frameOf(int64_t tab) const
{
    const auto frames = summit::TileFrames(m_tiling, area(), summit::kTileGap);
    const auto tabs = m_tiling.Tabs();
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i)
        if (tabs[i] == tab)
            return frames[i];
    return std::nullopt;
}

void TileArea::layoutTiles()
{
    const auto frames = summit::TileFrames(m_tiling, area(), summit::kTileGap);
    const auto tabs = m_tiling.Tabs();
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i) {
        auto it = std::find_if(m_tiles.begin(), m_tiles.end(), [&](const Tile& tile) { return tile.tab == tabs[i]; });
        if (it == m_tiles.end() || !it->widget)
            continue;
        it->widget->setGeometry(static_cast<int>(frames[i].left), static_cast<int>(frames[i].top), std::max(1, static_cast<int>(frames[i].Width())),
            std::max(1, static_cast<int>(frames[i].Height())));
    }
}

void TileArea::resizeEvent(QResizeEvent*)
{
    layoutTiles();
}

void TileArea::paintEvent(QPaintEvent*)
{
    const auto frame = frameOf(m_focused);
    if (!frame)
        return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen(palette().color(QPalette::Highlight), 2);
    painter.setPen(pen);
    const float inset = summit::kTileMargin - 1.5f;
    painter.drawRoundedRect(QRectF(frame->left - inset, frame->top - inset, frame->Width() + 2 * inset, frame->Height() + 2 * inset), 3, 3);
}

void TileArea::mousePressEvent(QMouseEvent* event)
{
    const auto rect = area();
    const auto at = summit::TileSplitterAt(m_tiling, rect, summit::kTileGap, event->position().x(), event->position().y());
    m_dragging = -1;
    if (!at)
        return;
    const auto splitters = summit::TileSplitters(m_tiling, rect, summit::kTileGap);
    for (size_t i = 0; i < splitters.size(); ++i) {
        if (splitters[i] == *at) {
            m_dragging = static_cast<int>(i);
            m_dragStart = at->Horizontal() ? at->rect.top : at->rect.left;
            m_pressAt = event->position();
        }
    }
}

void TileArea::mouseDoubleClickEvent(QMouseEvent* event)
{
    mousePressEvent(event);
    if (event->button() != Qt::LeftButton || m_dragging < 0)
        return;
    const auto index = static_cast<size_t>(std::exchange(m_dragging, -1));
    if (m_callbacks.equalize)
        m_callbacks.equalize(index, area());
}

void TileArea::mouseMoveEvent(QMouseEvent* event)
{
    const auto rect = area();
    if (m_dragging < 0) {
        const auto at = summit::TileSplitterAt(m_tiling, rect, summit::kTileGap, event->position().x(), event->position().y());
        if (at)
            setCursor(at->Horizontal() ? Qt::SplitVCursor : Qt::SplitHCursor);
        else
            unsetCursor();
        return;
    }
    const auto splitters = summit::TileSplitters(m_tiling, rect, summit::kTileGap);
    if (static_cast<size_t>(m_dragging) >= splitters.size())
        return;
    const auto& splitter = splitters[m_dragging];
    const QPointF moved = event->position() - m_pressAt;
    const float position = m_dragStart + static_cast<float>(splitter.Horizontal() ? moved.y() : moved.x());
    if (m_callbacks.splitter)
        m_callbacks.splitter(static_cast<size_t>(m_dragging), position, rect);
}

void TileArea::mouseReleaseEvent(QMouseEvent*)
{
    m_dragging = -1;
}

bool TileArea::eventFilter(QObject* object, QEvent* event)
{
    // A press in a tile focuses it first; the page gets the press too.
    if (event->type() == QEvent::MouseButtonPress) {
        for (const auto& tile : m_tiles) {
            if (tile.widget == object && tile.tab != m_focused && m_callbacks.focus) {
                m_callbacks.focus(tile.tab);
                break;
            }
        }
    }
    return QWidget::eventFilter(object, event);
}
}
