#include "gnome/TileArea.h"
#include "gnome/WebViewWidget.h"

#include <adwaita.h>
#include <algorithm>
#include <utility>
#include <cstdlib>

namespace summit::gnome {
summit::TileRect TileAreaRect(int width, int height);
}

namespace {
struct Tile {
    int64_t tab = 0;
    GtkWidget* widget = nullptr;
};

struct State {
    summit::gnome::TileAreaCallbacks callbacks;
    summit::TabTiling tiling;
    std::vector<Tile> tiles;
    int64_t focused = 0;
    // The splitter being dragged (index into TileSplitters), or -1.
    int dragging = -1;
    double dragStartX = 0, dragStartY = 0;
    float dragStartPosition = 0;
    // The splitter last pressed and not moved since, for a double click.
    int pressed = -1;
    guint32 pressedAt = 0;
};

summit::TileRect AreaRect(GtkWidget* widget)
{
    return summit::gnome::TileAreaRect(gtk_widget_get_width(widget), gtk_widget_get_height(widget));
}
} // namespace

struct _SummitTileArea {
    GtkWidget parent;
    State* state;
};

G_DEFINE_FINAL_TYPE(SummitTileArea, summit_tile_area, GTK_TYPE_WIDGET)

static void tileAreaDispose(GObject* object)
{
    auto* area = SUMMIT_TILE_AREA(object);
    while (GtkWidget* child = gtk_widget_get_first_child(GTK_WIDGET(area)))
        gtk_widget_unparent(child);
    if (area->state) {
        area->state->tiles.clear();
    }
    G_OBJECT_CLASS(summit_tile_area_parent_class)->dispose(object);
}

static void tileAreaFinalize(GObject* object)
{
    delete SUMMIT_TILE_AREA(object)->state;
    G_OBJECT_CLASS(summit_tile_area_parent_class)->finalize(object);
}

static void tileAreaSizeAllocate(GtkWidget* widget, int width, int height, int)
{
    auto* state = SUMMIT_TILE_AREA(widget)->state;
    const auto area = summit::gnome::TileAreaRect(width, height);
    const auto frames = summit::TileFrames(state->tiling, area, summit::kTileGap);
    const auto tabs = state->tiling.Tabs();
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i) {
        auto it = std::find_if(state->tiles.begin(), state->tiles.end(), [&](const Tile& tile) { return tile.tab == tabs[i]; });
        if (it == state->tiles.end() || !it->widget)
            continue;
        GtkAllocation allocation { static_cast<int>(frames[i].left), static_cast<int>(frames[i].top),
            std::max(1, static_cast<int>(frames[i].Width())), std::max(1, static_cast<int>(frames[i].Height())) };
        gtk_widget_size_allocate(it->widget, &allocation, -1);
    }
}

static void tileAreaMeasure(GtkWidget*, GtkOrientation, int, int* minimum, int* natural, int*, int*)
{
    *minimum = 0;
    *natural = 0;
}

static void tileAreaSnapshot(GtkWidget* widget, GtkSnapshot* snapshot)
{
    auto* state = SUMMIT_TILE_AREA(widget)->state;
    const auto frames = summit::TileFrames(state->tiling, AreaRect(widget), summit::kTileGap);
    const auto tabs = state->tiling.Tabs();
    // The tiles' backgrounds (white until a page draws), then the ring.
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i) {
        GdkRGBA white { 1, 1, 1, 1 };
        graphene_rect_t bounds = GRAPHENE_RECT_INIT(frames[i].left, frames[i].top, frames[i].Width(), frames[i].Height());
        gtk_snapshot_append_color(snapshot, &white, &bounds);
    }
    GtkWidget* child = gtk_widget_get_first_child(widget);
    for (; child; child = gtk_widget_get_next_sibling(child))
        gtk_widget_snapshot_child(widget, child, snapshot);
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i) {
        if (tabs[i] != state->focused)
            continue;
        GdkRGBA accent { 0.208f, 0.518f, 0.894f, 1 };
#if ADW_CHECK_VERSION(1, 6, 0)
        GdkRGBA* rgba = adw_style_manager_get_accent_color_rgba(adw_style_manager_get_default());
        if (rgba) {
            accent = *rgba;
            gdk_rgba_free(rgba);
        }
#endif
        const float inset = summit::kTileMargin - 1;
        GskRoundedRect outline;
        graphene_rect_t ring = GRAPHENE_RECT_INIT(frames[i].left - inset, frames[i].top - inset, frames[i].Width() + 2 * inset, frames[i].Height() + 2 * inset);
        gsk_rounded_rect_init_from_rect(&outline, &ring, 3);
        const float widths[4] = { 2, 2, 2, 2 };
        const GdkRGBA colors[4] = { accent, accent, accent, accent };
        gtk_snapshot_append_border(snapshot, &outline, widths, colors);
    }
}

static void tileAreaPressed(GtkGestureClick* gesture, int, double x, double y, SummitTileArea* area)
{
    auto* state = area->state;
    const auto frames = summit::TileFrames(state->tiling, AreaRect(GTK_WIDGET(area)), summit::kTileGap);
    const auto tabs = state->tiling.Tabs();
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i) {
        if (frames[i].Contains(static_cast<float>(x), static_cast<float>(y)) && tabs[i] != state->focused && state->callbacks.focus) {
            state->callbacks.focus(tabs[i]);
            break;
        }
    }
    // The page gets the press too.
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
}

static void tileAreaDragBegin(GtkGestureDrag* gesture, double x, double y, SummitTileArea* area)
{
    auto* state = area->state;
    const auto rect = AreaRect(GTK_WIDGET(area));
    const auto splitters = summit::TileSplitters(state->tiling, rect, summit::kTileGap);
    const auto at = summit::TileSplitterAt(state->tiling, rect, summit::kTileGap, static_cast<float>(x), static_cast<float>(y));
    state->dragging = -1;
    if (at) {
        for (size_t i = 0; i < splitters.size(); ++i) {
            if (splitters[i] == *at) {
                state->dragging = static_cast<int>(i);
                state->dragStartPosition = at->Horizontal() ? at->rect.top : at->rect.left;
                break;
            }
        }
    }
    if (state->dragging < 0) {
        gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_DENIED);
        return;
    }
    gtk_gesture_set_state(GTK_GESTURE(gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    // A double click on it: its tiles equal (#1369).
    int twice = 400;
    g_object_get(gtk_widget_get_settings(GTK_WIDGET(area)), "gtk-double-click-time", &twice, nullptr);
    const guint32 now = gtk_event_controller_get_current_event_time(GTK_EVENT_CONTROLLER(gesture));
    if (std::exchange(state->pressed, state->dragging) == state->dragging && now - state->pressedAt < guint32(twice) && state->callbacks.equalize) {
        state->callbacks.equalize(static_cast<size_t>(state->dragging), rect);
        state->dragging = state->pressed = -1;
    }
    state->pressedAt = now;
}

static void tileAreaDragUpdate(GtkGestureDrag*, double dx, double dy, SummitTileArea* area)
{
    auto* state = area->state;
    if (state->dragging < 0)
        return;
    const auto rect = AreaRect(GTK_WIDGET(area));
    const auto splitters = summit::TileSplitters(state->tiling, rect, summit::kTileGap);
    if (static_cast<size_t>(state->dragging) >= splitters.size())
        return;
    if (std::abs(dx) > 3 || std::abs(dy) > 3)
        state->pressed = -1;
    const auto& splitter = splitters[state->dragging];
    const float position = state->dragStartPosition + static_cast<float>(splitter.Horizontal() ? dy : dx);
    if (state->callbacks.splitter)
        state->callbacks.splitter(static_cast<size_t>(state->dragging), position, rect);
}

static void tileAreaDragEnd(GtkGestureDrag*, double, double, SummitTileArea* area)
{
    area->state->dragging = -1;
}

static void tileAreaMotion(GtkEventControllerMotion*, double x, double y, SummitTileArea* area)
{
    auto* state = area->state;
    if (state->dragging >= 0)
        return;
    const auto at = summit::TileSplitterAt(state->tiling, AreaRect(GTK_WIDGET(area)), summit::kTileGap, static_cast<float>(x), static_cast<float>(y));
    gtk_widget_set_cursor_from_name(GTK_WIDGET(area), at ? (at->Horizontal() ? "row-resize" : "col-resize") : nullptr);
}

static void summit_tile_area_class_init(SummitTileAreaClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = tileAreaDispose;
    G_OBJECT_CLASS(klass)->finalize = tileAreaFinalize;
    auto* widgetClass = GTK_WIDGET_CLASS(klass);
    widgetClass->size_allocate = tileAreaSizeAllocate;
    widgetClass->measure = tileAreaMeasure;
    widgetClass->snapshot = tileAreaSnapshot;
    gtk_widget_class_set_css_name(widgetClass, "summit-tiles");
}

static void summit_tile_area_init(SummitTileArea* area)
{
    area->state = new State;
    auto* widget = GTK_WIDGET(area);
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_widget_set_vexpand(widget, TRUE);
    gtk_widget_set_overflow(widget, GTK_OVERFLOW_HIDDEN);
    gtk_widget_add_css_class(widget, "background");

    auto* press = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(press), 0);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(press), GTK_PHASE_CAPTURE);
    g_signal_connect(press, "pressed", G_CALLBACK(tileAreaPressed), area);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(press));

    auto* drag = gtk_gesture_drag_new();
    g_signal_connect(drag, "drag-begin", G_CALLBACK(tileAreaDragBegin), area);
    g_signal_connect(drag, "drag-update", G_CALLBACK(tileAreaDragUpdate), area);
    g_signal_connect(drag, "drag-end", G_CALLBACK(tileAreaDragEnd), area);
    gtk_widget_add_controller(widget, GTK_EVENT_CONTROLLER(drag));

    auto* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(tileAreaMotion), area);
    gtk_widget_add_controller(widget, motion);
}

namespace summit::gnome {
summit::TileRect TileAreaRect(int width, int height)
{
    // The focused tile's ring goes in the margin around the tiles.
    const float margin = summit::kTileMargin;
    return { margin, margin, static_cast<float>(width - 1) - margin, static_cast<float>(height - 1) - margin };
}

GtkWidget* NewTileArea(TileAreaCallbacks callbacks)
{
    auto* area = SUMMIT_TILE_AREA(g_object_new(SUMMIT_TYPE_TILE_AREA, nullptr));
    area->state->callbacks = std::move(callbacks);
    return GTK_WIDGET(area);
}

void SetTiles(SummitTileArea* area, const summit::TabTiling& tiling, const std::vector<GtkWidget*>& widgets, int64_t focused,
    const std::function<void(int64_t tab, GtkWidget*)>& release)
{
    auto* state = area->state;
    const auto tabs = tiling.Tabs();
    // Widgets that are no longer tiles go back first.
    for (auto it = state->tiles.begin(); it != state->tiles.end();) {
        auto at = std::find(tabs.begin(), tabs.end(), it->tab);
        const bool kept = at != tabs.end() && widgets[at - tabs.begin()] == it->widget;
        if (kept) {
            ++it;
            continue;
        }
        GtkWidget* widget = it->widget;
        int64_t tab = it->tab;
        it = state->tiles.erase(it);
        if (widget) {
            g_object_ref(widget);
            gtk_widget_unparent(widget);
            if (SUMMIT_IS_WEB_VIEW_WIDGET(widget))
                summit_web_view_widget_set_offload(SUMMIT_WEB_VIEW_WIDGET(widget), TRUE);
            release(tab, widget);
            g_object_unref(widget);
        }
    }
    for (size_t i = 0; i < tabs.size(); ++i) {
        GtkWidget* widget = i < widgets.size() ? widgets[i] : nullptr;
        if (!widget)
            continue;
        if (std::any_of(state->tiles.begin(), state->tiles.end(), [&](const Tile& tile) { return tile.widget == widget; }))
            continue;
        // From its tab page.
        g_object_ref(widget);
        if (GtkWidget* parent = gtk_widget_get_parent(widget)) {
            if (GTK_IS_BOX(parent))
                gtk_box_remove(GTK_BOX(parent), widget);
            else
                gtk_widget_unparent(widget);
        }
        gtk_widget_set_parent(widget, GTK_WIDGET(area));
        // Composited by GTK while a tile: an offloaded frame (a
        // subsurface) kept its old picture when the tile was resized.
        if (SUMMIT_IS_WEB_VIEW_WIDGET(widget))
            summit_web_view_widget_set_offload(SUMMIT_WEB_VIEW_WIDGET(widget), FALSE);
        g_object_unref(widget);
        state->tiles.push_back({ tabs[i], widget });
    }
    state->tiling = tiling;
    state->focused = focused;
    gtk_widget_queue_allocate(GTK_WIDGET(area));
    gtk_widget_queue_draw(GTK_WIDGET(area));
}

void ClearTiles(SummitTileArea* area, const std::function<void(int64_t tab, GtkWidget*)>& release)
{
    SetTiles(area, summit::TabTiling {}, {}, 0, release);
}

bool RemoveTile(SummitTileArea* area, GtkWidget* widget)
{
    auto* state = area->state;
    auto it = std::find_if(state->tiles.begin(), state->tiles.end(), [&](const Tile& tile) { return tile.widget == widget; });
    if (it == state->tiles.end())
        return false;
    state->tiles.erase(it);
    gtk_widget_unparent(widget);
    if (SUMMIT_IS_WEB_VIEW_WIDGET(widget))
        summit_web_view_widget_set_offload(SUMMIT_WEB_VIEW_WIDGET(widget), TRUE);
    return true;
}

std::vector<std::pair<int64_t, summit::TileRect>> TileFrames(SummitTileArea* area)
{
    std::vector<std::pair<int64_t, summit::TileRect>> result;
    const auto frames = summit::TileFrames(area->state->tiling, AreaRect(GTK_WIDGET(area)), summit::kTileGap);
    const auto tabs = area->state->tiling.Tabs();
    for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i)
        result.emplace_back(tabs[i], frames[i]);
    return result;
}
}
