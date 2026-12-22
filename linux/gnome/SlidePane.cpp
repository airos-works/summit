#include "SlidePane.h"

struct _SummitSlidePane {
    GtkWidget parent;
    GtkWidget* child;
    int offset;
};
G_DECLARE_FINAL_TYPE(SummitSlidePane, summit_slide_pane, SUMMIT, SLIDE_PANE, GtkWidget)
G_DEFINE_FINAL_TYPE(SummitSlidePane, summit_slide_pane, GTK_TYPE_WIDGET)

static void summit_slide_pane_place(SummitSlidePane* self, int width, int height)
{
    if (!self->child || !gtk_widget_get_visible(self->child))
        return;
    const graphene_point_t point = GRAPHENE_POINT_INIT(0, static_cast<float>(self->offset));
    gtk_widget_allocate(self->child, width, height, -1, self->offset ? gsk_transform_translate(nullptr, &point) : nullptr);
}

static void summit_slide_pane_init(SummitSlidePane* self)
{
    gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_HIDDEN);
}

static void summit_slide_pane_dispose(GObject* object)
{
    g_clear_pointer(&SUMMIT_SLIDE_PANE(object)->child, gtk_widget_unparent);
    G_OBJECT_CLASS(summit_slide_pane_parent_class)->dispose(object);
}

static void summit_slide_pane_class_init(SummitSlidePaneClass* klass)
{
    G_OBJECT_CLASS(klass)->dispose = summit_slide_pane_dispose;
    auto* widget = GTK_WIDGET_CLASS(klass);
    widget->measure = [](GtkWidget* widget, GtkOrientation orientation, int size, int* minimum, int* natural, int* minimumBaseline, int* naturalBaseline) {
        if (auto* child = SUMMIT_SLIDE_PANE(widget)->child)
            gtk_widget_measure(child, orientation, size, minimum, natural, nullptr, nullptr);
        *minimumBaseline = *naturalBaseline = -1;
    };
    widget->size_allocate = [](GtkWidget* widget, int width, int height, int) {
        summit_slide_pane_place(SUMMIT_SLIDE_PANE(widget), width, height);
    };
    widget->get_request_mode = [](GtkWidget* widget) {
        auto* child = SUMMIT_SLIDE_PANE(widget)->child;
        return child ? gtk_widget_get_request_mode(child) : GTK_SIZE_REQUEST_CONSTANT_SIZE;
    };
    widget->compute_expand = [](GtkWidget* widget, gboolean* horizontal, gboolean* vertical) {
        auto* child = SUMMIT_SLIDE_PANE(widget)->child;
        *horizontal = child && gtk_widget_compute_expand(child, GTK_ORIENTATION_HORIZONTAL);
        *vertical = child && gtk_widget_compute_expand(child, GTK_ORIENTATION_VERTICAL);
    };
    widget->focus = [](GtkWidget* widget, GtkDirectionType direction) -> gboolean {
        auto* child = SUMMIT_SLIDE_PANE(widget)->child;
        return child && gtk_widget_child_focus(child, direction);
    };
}

namespace summit::gnome {

GtkWidget* NewSlidePane(GtkWidget* child)
{
    auto* pane = SUMMIT_SLIDE_PANE(g_object_new(summit_slide_pane_get_type(), nullptr));
    pane->child = child;
    gtk_widget_set_parent(child, GTK_WIDGET(pane));
    return GTK_WIDGET(pane);
}

void SetSlidePaneOffset(GtkWidget* widget, int offset)
{
    auto* pane = SUMMIT_SLIDE_PANE(widget);
    if (pane->offset == offset)
        return;
    pane->offset = offset;
    // At once: the bars move in the layout of this frame.
    if (const int width = gtk_widget_get_width(widget), height = gtk_widget_get_height(widget); width > 0 && height > 0)
        summit_slide_pane_place(pane, width, height);
    gtk_widget_queue_draw(widget);
}

} // namespace summit::gnome
