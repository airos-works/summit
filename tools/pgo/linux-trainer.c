/* linux-trainer: a windowless browser on Summit's Linux engine (WPE's
 * headless platform, Mesa's software renderer) that runs one segment of the
 * shared profile-training workload (tools/pgo/workload.json) for training a
 * profile or for comparing builds (tools/pgo/linux.sh).
 *
 *   linux-trainer --until FILE [--timeout SECONDS] [--input] URL
 *       opens URL (a segment of tools/pgo/serve.py) and waits until FILE
 *       exists: exit status 3 when it takes longer than SECONDS
 *   linux-trainer --dwell SECONDS [--input] URL...
 *       opens each URL for SECONDS and prints its load time
 *
 * --input adds real input on the training pages (/pages/) and on dwelt URLs:
 * mouse wheel notches, and keys while a page's title asks for them ("[keys]").
 * SUMMIT_TRAINER_LINGER=S keeps the engine's processes running S seconds
 * after the end, so an instrumented engine writes its counters (every 10 s,
 * WTF::initialize). */
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wpe/headless/wpe-headless.h>
#include <wpe/webkit.h>

static GMainLoop* loop;
static WebKitWebView* view;
static char** urls;
static const char* until_file;
static int dwell;
static gboolean input;
static gint64 deadline, started;
static int ticks;
static int status;

static void next_url(void)
{
    if (until_file || !urls[0]) {
        g_main_loop_quit(loop);
        return;
    }
    const char* url = *urls++;
    started = g_get_monotonic_time();
    deadline = started + (gint64)dwell * G_USEC_PER_SEC;
    ticks = 0;
    webkit_web_view_load_uri(view, url);
}

static void load_changed(WebKitWebView* web_view, WebKitLoadEvent event, gpointer data)
{
    if (event == WEBKIT_LOAD_FINISHED && !until_file) {
        printf("{\"url\": \"%s\", \"loadMs\": %.1f}\n", webkit_web_view_get_uri(web_view), (g_get_monotonic_time() - started) / 1000.0);
        fflush(stdout);
    }
}

static void send_key(WPEView* wpe_view, guint keyval)
{
    guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    WPEEvent* event = wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_DOWN, wpe_view, WPE_INPUT_SOURCE_KEYBOARD, time, 0, 0, keyval);
    wpe_view_event(wpe_view, event);
    wpe_event_unref(event);
    event = wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_UP, wpe_view, WPE_INPUT_SOURCE_KEYBOARD, time, 0, 0, keyval);
    wpe_view_event(wpe_view, event);
    wpe_event_unref(event);
}

static gboolean tick(gpointer data)
{
    ticks++;
    const char* uri = webkit_web_view_get_uri(view);
    gboolean pages = uri && strstr(uri, "/pages/");
    if (input && (pages || !until_file) && ticks > 40) {
        WPEView* wpe_view = webkit_web_view_get_wpe_view(view);
        const char* title = webkit_web_view_get_title(view);
        if (title && strstr(title, "[keys]")) {
            /* Typing into the page's focused field: it asks for keys in its title. */
            static const char text[] = "real keys from the trainer ";
            if (ticks % 3 == 0)
                send_key(wpe_view, (guchar)text[(ticks / 3) % (sizeof(text) - 1)]);
        } else if (ticks % 2 == 0) {
            /* Wheel notches, down twice as long as up. */
            double delta = (ticks / 40) % 3 == 2 ? 1 : -1;
            WPEEvent* event = wpe_event_scroll_new(wpe_view, WPE_INPUT_SOURCE_MOUSE, (guint32)(g_get_monotonic_time() / 1000), 0, 0, delta, FALSE, FALSE, 640, 450);
            wpe_view_event(wpe_view, event);
            wpe_event_unref(event);
        }
    }
    if (until_file && g_file_test(until_file, G_FILE_TEST_EXISTS)) {
        g_main_loop_quit(loop);
        return G_SOURCE_REMOVE;
    }
    if (g_get_monotonic_time() > deadline) {
        if (until_file) {
            fprintf(stderr, "linux-trainer: no %s in time (at %s)\n", until_file, uri ? uri : "?");
            status = 3;
        }
        next_url();
    }
    return G_SOURCE_CONTINUE;
}

static gboolean terminated(WebKitWebView* web_view, WebKitWebProcessTerminationReason reason, gpointer data)
{
    static int crashes;
    fprintf(stderr, "linux-trainer: web process ended (%d) at %s\n", (int)reason, webkit_web_view_get_uri(web_view));
    /* A benchmark or the pages must run through; a site or two may fail. */
    if (until_file || ++crashes > 2) {
        status = 4;
        g_main_loop_quit(loop);
    } else
        deadline = 0;
    return TRUE;
}

static gboolean quit(gpointer data)
{
    g_main_loop_quit(loop);
    return G_SOURCE_REMOVE;
}

int main(int argc, char** argv)
{
    int timeout = 3600;
    int i = 1;
    for (; i < argc && !strncmp(argv[i], "--", 2); i++) {
        if (!strcmp(argv[i], "--until") && i + 1 < argc)
            until_file = argv[++i];
        else if (!strcmp(argv[i], "--timeout") && i + 1 < argc)
            timeout = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--dwell") && i + 1 < argc)
            dwell = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--input"))
            input = TRUE;
        else
            break;
    }
    urls = argv + i;
    if (!urls[0] || (!until_file && !dwell)) {
        fprintf(stderr, "usage: linux-trainer (--until FILE [--timeout S] | --dwell S) [--input] URL...\n");
        return 2;
    }
    GError* error = NULL;
    WPEDisplay* display = wpe_display_headless_new();
    if (!wpe_display_connect(display, &error)) {
        fprintf(stderr, "no headless display: %s\n", error->message);
        return 1;
    }
    loop = g_main_loop_new(NULL, FALSE);
    /* No media: the build container has no GStreamer plugins. */
    WebKitSettings* settings = webkit_settings_new();
    webkit_settings_set_enable_media(settings, FALSE);
    webkit_settings_set_enable_webaudio(settings, FALSE);
    view = g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, "network-session", webkit_network_session_new_ephemeral(), "settings", settings, NULL);
    WPEView* wpe_view = webkit_web_view_get_wpe_view(view);
    wpe_toplevel_resize(wpe_view_get_toplevel(wpe_view), 1280, 900);
    wpe_view_focus_in(wpe_view);
    g_signal_connect(view, "web-process-terminated", G_CALLBACK(terminated), NULL);
    g_signal_connect(view, "load-changed", G_CALLBACK(load_changed), NULL);
    if (until_file) {
        started = g_get_monotonic_time();
        deadline = started + (gint64)timeout * G_USEC_PER_SEC;
        webkit_web_view_load_uri(view, urls[0]);
    } else
        next_url();
    g_timeout_add(50, tick, NULL);
    g_main_loop_run(loop);
    if (getenv("SUMMIT_TRAINER_LINGER")) {
        g_timeout_add_seconds(atoi(getenv("SUMMIT_TRAINER_LINGER")), quit, NULL);
        g_main_loop_run(loop);
    }
    return status;
}
