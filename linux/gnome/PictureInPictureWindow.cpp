// Summit for Linux (GNOME): the Picture in Picture window, as air/OS's: the
// video's frames, and while the pointer is over it, controls to play and
// pause, go back and forward 10 seconds, seek, mute, return to the tab and
// close.
#include "gnome/PictureInPictureWindow.h"

#include "common/Browser.h"

#include <cmath>
#include <cstdio>

#if defined(SUMMIT_HAS_X11) && defined(GDK_WINDOWING_X11)
#include <gdk/x11/gdkx.h>
#endif

namespace summit::gnome {

namespace {

using summit::desktop::Browser;
using summit::desktop::PictureInPictureState;

std::string Clock(double seconds)
{
    if (!std::isfinite(seconds) || seconds < 0)
        return "--:--";
    const long total = std::lround(seconds);
    char text[32];
    if (total >= 3600)
        std::snprintf(text, sizeof text, "%ld:%02ld:%02ld", total / 3600, total / 60 % 60, total % 60);
    else
        std::snprintf(text, sizeof text, "%ld:%02ld", total / 60, total % 60);
    return text;
}

// Above other windows. Only X11 lets a program ask for it.
void KeepAbove(GtkWidget* window)
{
#if defined(SUMMIT_HAS_X11) && defined(GDK_WINDOWING_X11)
    G_GNUC_BEGIN_IGNORE_DEPRECATIONS
    auto* display = gtk_widget_get_display(window);
    auto* surface = gtk_native_get_surface(GTK_NATIVE(window));
    if (!GDK_IS_X11_DISPLAY(display) || !surface)
        return;
    Display* x = gdk_x11_display_get_xdisplay(display);
    XEvent event {};
    event.xclient.type = ClientMessage;
    event.xclient.window = gdk_x11_surface_get_xid(surface);
    event.xclient.message_type = gdk_x11_get_xatom_by_name_for_display(display, "_NET_WM_STATE");
    event.xclient.format = 32;
    event.xclient.data.l[0] = 1; // add
    event.xclient.data.l[1] = static_cast<long>(gdk_x11_get_xatom_by_name_for_display(display, "_NET_WM_STATE_ABOVE"));
    event.xclient.data.l[3] = 1; // an application
    XSendEvent(x, gdk_x11_display_get_xrootwindow(display), False, SubstructureRedirectMask | SubstructureNotifyMask, &event);
    XFlush(x);
    G_GNUC_END_IGNORE_DEPRECATIONS
#endif
}

class PictureInPictureWindow final : public summit::desktop::PictureInPictureView {
public:
    explicit PictureInPictureWindow(const std::string& title)
    {
        fWindow = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(fWindow), title.empty() ? "Picture in Picture" : title.c_str());
        gtk_window_set_default_size(GTK_WINDOW(fWindow), 480, 270);
        gtk_widget_add_css_class(fWindow, "summit-pip");
        auto* provider = gtk_css_provider_new();
        gtk_css_provider_load_from_string(provider, ".summit-pip-picture { background: black; }");
        gtk_style_context_add_provider_for_display(gtk_widget_get_display(fWindow), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        g_object_unref(provider);

        auto* overlay = gtk_overlay_new();
        fPicture = gtk_picture_new();
        gtk_picture_set_content_fit(GTK_PICTURE(fPicture), GTK_CONTENT_FIT_CONTAIN);
        gtk_picture_set_can_shrink(GTK_PICTURE(fPicture), TRUE);
        gtk_widget_add_css_class(fPicture, "summit-pip-picture");
        gtk_widget_set_size_request(fPicture, 160, 90);
        gtk_overlay_set_child(GTK_OVERLAY(overlay), fPicture);
        // The picture's allocated size (maximized and tiled windows too):
        // frames are fitted into it.
        fSizer = gtk_drawing_area_new();
        auto* sizer = fSizer;
        gtk_widget_set_can_target(sizer, FALSE);
        g_signal_connect(sizer, "resize", G_CALLBACK(+[](GtkDrawingArea*, int, int, PictureInPictureWindow* self) { self->sizeChanged(); }), this);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), sizer);

        fControls = gtk_revealer_new();
        gtk_revealer_set_transition_type(GTK_REVEALER(fControls), GTK_REVEALER_TRANSITION_TYPE_CROSSFADE);
        gtk_widget_set_valign(fControls, GTK_ALIGN_END);
        auto* bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_widget_add_css_class(bar, "osd");
        gtk_widget_add_css_class(bar, "toolbar");
        gtk_widget_set_margin_start(bar, 6);
        gtk_widget_set_margin_end(bar, 6);
        gtk_widget_set_margin_bottom(bar, 6);
        auto button = [&](const char* icon, const char* tip, const char* command) {
            auto* widget = gtk_button_new_from_icon_name(icon);
            gtk_widget_set_tooltip_text(widget, tip);
            gtk_widget_add_css_class(widget, "flat");
            g_object_set_data_full(G_OBJECT(widget), "summit-command", g_strdup(command), g_free);
            g_signal_connect(widget, "clicked", G_CALLBACK(+[](GtkButton* button, PictureInPictureWindow* self) {
                self->run(static_cast<const char*>(g_object_get_data(G_OBJECT(button), "summit-command")));
            }), this);
            gtk_box_append(GTK_BOX(bar), widget);
            return widget;
        };
        button("media-seek-backward-symbolic", "Back 10 Seconds", "skip:-10");
        fPlay = button("media-playback-start-symbolic", "Play", "toggle");
        button("media-seek-forward-symbolic", "Forward 10 Seconds", "skip:10");
        fTimeline = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 1);
        gtk_scale_set_draw_value(GTK_SCALE(fTimeline), FALSE);
        gtk_widget_set_hexpand(fTimeline, TRUE);
        g_signal_connect(fTimeline, "change-value", G_CALLBACK(+[](GtkRange*, GtkScrollType, double value, PictureInPictureWindow* self) -> gboolean {
            char command[48];
            std::snprintf(command, sizeof command, "seek:%.3f", value);
            self->run(command);
            return FALSE;
        }), this);
        gtk_box_append(GTK_BOX(bar), fTimeline);
        fTime = gtk_label_new("");
        gtk_widget_add_css_class(fTime, "numeric");
        gtk_box_append(GTK_BOX(bar), fTime);
        fMute = button("audio-volume-high-symbolic", "Mute", "mute");
        button("view-restore-symbolic", "Back to Tab", "back");
        button("window-close-symbolic", "Close", "close");
        gtk_revealer_set_child(GTK_REVEALER(fControls), bar);
        gtk_overlay_add_overlay(GTK_OVERLAY(overlay), fControls);
        gtk_window_set_child(GTK_WINDOW(fWindow), overlay);

        // The controls while the pointer moves over the window.
        auto* motion = gtk_event_controller_motion_new();
        g_signal_connect(motion, "motion", G_CALLBACK(+[](GtkEventControllerMotion*, double, double, PictureInPictureWindow* self) { self->showControls(); }), this);
        g_signal_connect(motion, "enter", G_CALLBACK(+[](GtkEventControllerMotion*, double, double, PictureInPictureWindow* self) { self->showControls(); }), this);
        g_signal_connect(motion, "leave", G_CALLBACK(+[](GtkEventControllerMotion*, PictureInPictureWindow* self) { self->hideControlsSoon(300); }), this);
        gtk_widget_add_controller(fWindow, motion);
        // Space plays and pauses; Escape closes.
        auto* keys = gtk_event_controller_key_new();
        g_signal_connect(keys, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint key, guint, GdkModifierType, PictureInPictureWindow* self) -> gboolean {
            if (key == GDK_KEY_space) {
                self->run("toggle");
                return TRUE;
            }
            if (key == GDK_KEY_Escape) {
                self->run("close");
                return TRUE;
            }
            return FALSE;
        }), this);
        gtk_widget_add_controller(fWindow, keys);

        g_signal_connect(fWindow, "close-request", G_CALLBACK(+[](GtkWindow*, PictureInPictureWindow* self) -> gboolean {
            // The browser destroys this (and the window) as it ends.
            Browser::shared().pictureInPicture().closed();
            return TRUE;
        }), this);
        gtk_window_present(GTK_WINDOW(fWindow));
        KeepAbove(fWindow);
    }

    ~PictureInPictureWindow() override
    {
        for (guint* source : { &fHideTimer, &fSizeTimer }) {
            if (*source)
                g_source_remove(*source);
        }
        g_signal_handlers_disconnect_by_data(fWindow, this);
        g_signal_handlers_disconnect_by_data(fSizer, this);
        gtk_window_destroy(GTK_WINDOW(fWindow));
    }

    void frame(int width, int height, const uint8_t* pixels, const PictureInPictureState& state) override
    {
        GBytes* bytes = g_bytes_new(pixels, size_t(width) * height * 4);
        GdkTexture* texture = gdk_memory_texture_new(width, height, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED, bytes, size_t(width) * 4);
        g_bytes_unref(bytes);
        gtk_picture_set_paintable(GTK_PICTURE(fPicture), GDK_PAINTABLE(texture));
        g_object_unref(texture);
        if (state.paused != fPaused || !fStateShown) {
            gtk_button_set_icon_name(GTK_BUTTON(fPlay), state.paused ? "media-playback-start-symbolic" : "media-playback-pause-symbolic");
            gtk_widget_set_tooltip_text(fPlay, state.paused ? "Play" : "Pause");
        }
        if (state.muted != fMuted || !fStateShown) {
            gtk_button_set_icon_name(GTK_BUTTON(fMute), state.muted ? "audio-volume-muted-symbolic" : "audio-volume-high-symbolic");
            gtk_widget_set_tooltip_text(fMute, state.muted ? "Unmute" : "Mute");
            g_object_set_data_full(G_OBJECT(fMute), "summit-command", g_strdup(state.muted ? "unmute" : "mute"), g_free);
        }
        fPaused = state.paused;
        fMuted = state.muted;
        fStateShown = true;
        // Live streams have no end: no timeline.
        const bool timeline = std::isfinite(state.duration) && state.duration > 0;
        gtk_widget_set_visible(fTimeline, timeline);
        if (timeline) {
            gtk_range_set_range(GTK_RANGE(fTimeline), 0, state.duration);
            gtk_range_set_value(GTK_RANGE(fTimeline), state.time);
        }
        const std::string text = timeline ? Clock(state.time) + " / " + Clock(state.duration) : Clock(state.time);
        gtk_label_set_text(GTK_LABEL(fTime), text.c_str());
        // Paused: the controls stay.
        if (state.paused && !gtk_revealer_get_reveal_child(GTK_REVEALER(fControls)))
            gtk_revealer_set_reveal_child(GTK_REVEALER(fControls), TRUE);
    }

    void pictureSize(int& width, int& height) const override
    {
        int w = gtk_widget_get_width(fPicture), h = gtk_widget_get_height(fPicture);
        if (w <= 1 || h <= 1)
            gtk_window_get_default_size(GTK_WINDOW(fWindow), &w, &h);
        const int scale = std::max(1, gtk_widget_get_scale_factor(fWindow));
        width = std::max(64, w * scale);
        height = std::max(36, h * scale);
    }

private:
    void run(const std::string& command)
    {
        auto& pip = Browser::shared().pictureInPicture();
        // Both destroy this.
        if (command == "back")
            pip.back();
        else if (command == "close")
            pip.closed();
        else
            pip.command(command);
    }

    void showControls()
    {
        gtk_revealer_set_reveal_child(GTK_REVEALER(fControls), TRUE);
        hideControlsSoon(2500);
    }

    void hideControlsSoon(guint delay)
    {
        if (fHideTimer)
            g_source_remove(fHideTimer);
        fHideTimer = g_timeout_add_once(delay, +[](gpointer data) {
            auto* self = static_cast<PictureInPictureWindow*>(data);
            self->fHideTimer = 0;
            if (!self->fPaused)
                gtk_revealer_set_reveal_child(GTK_REVEALER(self->fControls), FALSE);
        }, this);
    }

    void sizeChanged()
    {
        if (fSizeTimer)
            g_source_remove(fSizeTimer);
        fSizeTimer = g_timeout_add_once(150, +[](gpointer data) {
            auto* self = static_cast<PictureInPictureWindow*>(data);
            self->fSizeTimer = 0;
            int width = 0, height = 0;
            self->pictureSize(width, height);
            Browser::shared().pictureInPicture().resized(width, height);
        }, this);
    }

    GtkWidget* fWindow = nullptr;
    GtkWidget* fPicture = nullptr;
    GtkWidget* fSizer = nullptr;
    GtkWidget* fControls = nullptr;
    GtkWidget* fPlay = nullptr;
    GtkWidget* fMute = nullptr;
    GtkWidget* fTimeline = nullptr;
    GtkWidget* fTime = nullptr;
    guint fHideTimer = 0;
    guint fSizeTimer = 0;
    bool fPaused = true;
    bool fMuted = false;
    bool fStateShown = false;
};

} // namespace

std::unique_ptr<summit::desktop::PictureInPictureView> CreatePictureInPictureWindow(const std::string& title)
{
    return std::make_unique<PictureInPictureWindow>(title);
}

} // namespace summit::gnome
