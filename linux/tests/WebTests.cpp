// Run tests/engine/web against the same WPE WebKit as the Linux browser.
#include "../../src/core/HistorySwipe.h"
#include <wpe/webkit.h>
#include <wpe/headless/wpe-headless.h>
#include <libsoup/soup.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using WheelObserver = void (*)(double, double, gboolean, gboolean, gboolean, gboolean, gpointer);
extern "C" void webkit_summit_web_view_set_wheel_observer(WebKitWebView*, WheelObserver, gpointer);

using FrozenReply = void (*)(WebKitWebView*, gboolean, const char*, gpointer);
extern "C" void webkit_summit_web_view_set_frozen(WebKitWebView*, gboolean, FrozenReply, gpointer);

extern "C" void webkit_summit_fingerprinting_set_site_policy(WebKitNetworkSession*, const char*, gint32);
extern "C" guint64 webkit_summit_fingerprinting_get_salt(WebKitNetworkSession*, const char*);
extern "C" void webkit_summit_network_session_forget_site_sign_ins(WebKitNetworkSession*, const char*);

namespace {
namespace fs = std::filesystem;

std::string CheckFingerprintingSalts()
{
    g_autoptr(WebKitNetworkSession) session = webkit_network_session_new_ephemeral();
    g_autoptr(WebKitNetworkSession) other = webkit_network_session_new_ephemeral();
    webkit_summit_fingerprinting_set_site_policy(session, "*", 1);
    webkit_summit_fingerprinting_set_site_policy(other, "*", 1);
    auto salt = [session](const char* url) { return webkit_summit_fingerprinting_get_salt(session, url); };
    const char* site = "https://www.example.com/";
    const char* sibling = "https://news.example.com:8443/";
    const char* kept = "https://example.org/";
    const auto initial = salt(site);
    const auto unrelated = salt(kept);
    const auto separate = webkit_summit_fingerprinting_get_salt(other, site);
    if (!initial || !unrelated || !separate || initial != salt(sibling) || initial == unrelated || initial == separate)
        return "incorrect partitioning by top-level site or session";

    // No cookies or storage. Explicitly forgetting this site must still work.
    webkit_summit_network_session_forget_site_sign_ins(session, "example.com");
    const auto fresh = salt(site);
    if (!fresh || fresh == initial || salt(sibling) != fresh || salt(kept) != unrelated
        || webkit_summit_fingerprinting_get_salt(other, site) != separate)
        return "named clearing did not rotate exactly one site's salt";

    auto* manager = webkit_network_session_get_website_data_manager(session);
    auto clear = [manager](WebKitWebsiteDataTypes types) {
        GAsyncResult* pending = nullptr;
        webkit_website_data_manager_clear(manager, types, 0, nullptr, [](GObject*, GAsyncResult* result, gpointer data) {
            *static_cast<GAsyncResult**>(data) = G_ASYNC_RESULT(g_object_ref(result));
        }, &pending);
        while (!pending)
            g_main_context_iteration(nullptr, TRUE);
        bool ok = webkit_website_data_manager_clear_finish(manager, pending, nullptr);
        g_object_unref(pending);
        return ok;
    };
    if (!clear(WEBKIT_WEBSITE_DATA_MEMORY_CACHE) || salt(site) != fresh)
        return "cache clearing changed the salt";
    if (!clear(WEBKIT_WEBSITE_DATA_COOKIES) || !salt(site) || !salt(kept) || salt(site) == fresh || salt(kept) == unrelated)
        return "clearing cookies did not rotate both salts";
    return { };
}

bool EnableFeature(WebKitWebView* view, const std::string& identifier)
{
    auto* settings = webkit_web_view_get_settings(view);
    auto* features = webkit_settings_get_all_features();
    bool enabled = false;
    for (gsize i = 0; i < webkit_feature_list_get_length(features); ++i) {
        auto* feature = webkit_feature_list_get(features, i);
        if (g_strcmp0(webkit_feature_get_identifier(feature), identifier.c_str()))
            continue;
        webkit_settings_set_feature_enabled(settings, feature, TRUE);
        enabled = webkit_settings_get_feature_enabled(settings, feature);
        break;
    }
    webkit_feature_list_unref(features);
    return enabled;
}

struct CapturePrompts {
    bool allowCamera = false;
    unsigned audio = 0;
    unsigned video = 0;
    unsigned unexpected = 0;

    static gboolean Handle(WebKitWebView* view, WebKitPermissionRequest* request, CapturePrompts* prompts)
    {
        if (!WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request))
            return FALSE;
        auto* media = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(request);
        const char* uri = webkit_web_view_get_uri(view);
        bool audio = webkit_user_media_permission_is_for_audio_device(media);
        bool video = webkit_user_media_permission_is_for_video_device(media);
        if (!uri || !g_str_has_prefix(uri, "blob:http://127.0.0.1:") || audio == video) {
            ++prompts->unexpected;
            webkit_permission_request_deny(request);
            return TRUE;
        }
        if (audio)
            ++prompts->audio;
        else
            ++prompts->video;
        if (video == prompts->allowCamera)
            webkit_permission_request_allow(request);
        else
            webkit_permission_request_deny(request);
        return TRUE;
    }
};

struct Page {
    WebKitWebView* view;
    bool loaded = false;

    void Load(const char* uri)
    {
        loaded = false;
        webkit_web_view_load_uri(view, uri);
        while (!loaded)
            g_main_context_iteration(nullptr, TRUE);
    }

    std::string CheckToolTip(double x, double y, const char* expected)
    {
        auto* target = webkit_web_view_get_wpe_view(view);
        if (!g_signal_lookup("summit-tooltip-changed", WPE_TYPE_VIEW))
            return "Missing tooltip signal";
        std::string wanted(expected);
        struct Result {
            bool received = false;
            std::string text;
        } result;
        auto handler = g_signal_connect(target, "summit-tooltip-changed", G_CALLBACK(+[](WPEView*, const char* text, Result* result) {
            result->received = true;
            result->text = text ? text : "";
        }), &result);
        auto hover = [&](double x, double y) {
            result.received = false;
            auto* event = wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, target, WPE_INPUT_SOURCE_MOUSE,
                g_get_monotonic_time() / 1000, WPEModifiers(0), x, y, 0, 0);
            wpe_view_event(target, event);
            wpe_event_unref(event);
            while (!result.received)
                g_main_context_iteration(nullptr, TRUE);
        };
        hover(x, y);
        std::string failure;
        if (result.text != wanted)
            failure = "Unexpected tooltip " + result.text;
        else {
            hover(639, 479);
            if (!result.text.empty())
                failure = "Tooltip remained after leaving the element";
        }
        g_signal_handler_disconnect(target, handler);
        return failure;
    }

    // Exercise the same coalescer, page and async scroller as GNOME and KDE.
    // A plain area at the top, an overflow scroller, and a wheel listener.
    std::string CheckHistorySwipe()
    {
        struct Stroke {
            summit::HistorySwipe swipe;
            bool sawMotion = false;
            bool pending = false;
        } stroke;
        webkit_summit_web_view_set_wheel_observer(view,
            +[](double dx, double dy, gboolean fingers, gboolean used, gboolean, gboolean pending, gpointer data) {
                auto& state = *static_cast<Stroke*>(data);
                if (fingers && dx) state.sawMotion = true;
                state.pending = pending;
                state.swipe.Result(dx, dy, fingers, used, pending, true, true, false, g_get_monotonic_time() / 1000);
            }, &stroke);
        auto* target = webkit_web_view_get_wpe_view(view);
        auto pause = [](unsigned ms) {
            bool done = false;
            g_timeout_add(ms, +[](gpointer data) -> gboolean {
                *static_cast<bool*>(data) = true;
                return G_SOURCE_REMOVE;
            }, &done);
            while (!done) g_main_context_iteration(nullptr, TRUE);
        };
        std::string error;
        struct Case { int y, delta, want; };
        // At its initial left edge the list has no more content to the
        // left. The next stroke, in the other direction, scrolls the list.
        for (auto test : { Case { 50, 24, -1 }, Case { 50, -24, 1 }, Case { 180, 24, -1 },
                 Case { 180, -24, 0 }, Case { 320, 24, 0 } }) {
            stroke = {};
            for (int i = 0; i <= 10; ++i) {
                auto* event = wpe_event_scroll_new(target, WPE_INPUT_SOURCE_TOUCHPAD, g_get_monotonic_time() / 1000,
                    WPEModifiers(0), i == 10 ? 0 : test.delta, 0, TRUE, i == 10, 100, test.y);
                wpe_view_event(target, event);
                wpe_event_unref(event);
                pause(25);
            }
            pause(400);
            const int actual = stroke.swipe.End();
            const char* wantedTitle = test.y == 320 ? "WHEEL CANCELED" : test.y == 180 && !test.want ? "LIST SCROLLED" : "HISTORY SWIPE";
            if (g_strcmp0(webkit_web_view_get_title(view), wantedTitle)) {
                error = std::string("Missing page response: ") + wantedTitle;
                break;
            }
            if (!stroke.sawMotion || stroke.pending || actual != test.want) {
                error = "Swipe at " + std::to_string(test.y) + " expected " + std::to_string(test.want)
                    + ", got " + std::to_string(actual) + (!stroke.sawMotion ? " (no input)" : stroke.pending ? " (pending)" : "");
                break;
            }
        }
        webkit_summit_web_view_set_wheel_observer(view, nullptr, nullptr);
        return error;
    }

    std::string CheckTitle()
    {
        for (;;) {
            const char* title = webkit_web_view_get_title(view);
            double x, y;
            int offset = 0;
            if (title && std::sscanf(title, "TOOLTIP %lf %lf %n", &x, &y, &offset) == 2 && offset && title[offset])
                return CheckToolTip(x, y, title + offset);
            if (title && g_str_equal(title, "HISTORY SWIPE"))
                return CheckHistorySwipe();
            if (title && g_str_equal(title, "PASS"))
                return {};
            if (title && g_str_has_prefix(title, "FAIL "))
                return title[5] ? title + 5 : "No failure message";
            g_main_context_iteration(nullptr, TRUE);
        }
    }

    // "WHEEL x y delta count" as title: that many notches of a mouse wheel,
    // 40 ms apart. "SWIPE" with the same numbers: two fingers on a touch pad,
    // that leave it at the end. Both scroll down.
    struct Scroll {
        WebKitWebView* view;
        bool swipe;
        double x, y, delta;
        int left;

        static gboolean Next(gpointer data)
        {
            auto& scroll = *static_cast<Scroll*>(data);
            auto* target = webkit_web_view_get_wpe_view(scroll.view);
            const bool stop = !scroll.left;
            auto* event = wpe_event_scroll_new(target, scroll.swipe ? WPE_INPUT_SOURCE_TOUCHPAD : WPE_INPUT_SOURCE_MOUSE,
                g_get_monotonic_time() / 1000, WPEModifiers(0), 0, stop ? 0 : -scroll.delta, scroll.swipe, stop,
                scroll.x, scroll.y);
            wpe_view_event(target, event);
            wpe_event_unref(event);
            return scroll.left-- > (scroll.swipe ? 0 : 1);
        }

        static void Free(gpointer data)
        {
            g_object_unref(static_cast<Scroll*>(data)->view);
            delete static_cast<Scroll*>(data);
        }
    };

    // "CLICK x y" as title: a mouse click at that point of the page, which a
    // script's click() isn't: it lands on the inner part of a control.
    static void Titled(WebKitWebView* view, GParamSpec*, gpointer)
    {
        const char* title = webkit_web_view_get_title(view);
        double x, y, delta;
        int count;
        if (!title)
            return;
        const bool swipe = g_str_has_prefix(title, "SWIPE ");
        if (std::sscanf(title, swipe ? "SWIPE %lf %lf %lf %d" : "WHEEL %lf %lf %lf %d", &x, &y, &delta, &count) == 4 && count > 0) {
            g_timeout_add_full(G_PRIORITY_DEFAULT, 40, Scroll::Next,
                new Scroll { WEBKIT_WEB_VIEW(g_object_ref(view)), swipe, x, y, delta, count }, Scroll::Free);
            return;
        }
        auto* target = webkit_web_view_get_wpe_view(view);
        const guint32 time = g_get_monotonic_time() / 1000;
        auto send = [&](WPEEvent* event) {
            wpe_view_event(target, event);
            wpe_event_unref(event);
        };
        if (g_str_has_prefix(title, "ESCAPE ")) {
            for (auto type : { WPE_EVENT_KEYBOARD_KEY_DOWN, WPE_EVENT_KEYBOARD_KEY_UP })
                send(wpe_event_keyboard_new(type, target, WPE_INPUT_SOURCE_KEYBOARD, time, WPEModifiers(0), 9, 0xff1b));
            return;
        }
        if (std::sscanf(title, "CLICK %lf %lf", &x, &y) != 2)
            return;
        // Two movements, as from a real mouse: number arrows need one on them.
        for (double offset : { 3., 0. })
            send(wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, target, WPE_INPUT_SOURCE_MOUSE, time,
                WPEModifiers(0), x - offset, y, 0, 0));
        send(wpe_event_pointer_button_new(WPE_EVENT_POINTER_DOWN, target, WPE_INPUT_SOURCE_MOUSE, time,
            WPEModifiers(0), WPE_BUTTON_PRIMARY, x, y, 1));
        send(wpe_event_pointer_button_new(WPE_EVENT_POINTER_UP, target, WPE_INPUT_SOURCE_MOUSE, time + 50,
            WPE_MODIFIER_POINTER_BUTTON1, WPE_BUTTON_PRIMARY, x, y, 0));
    }

    // The runner answers the panels: a file field gets the test's own file
    // and a color field #123456.
    static gboolean ChooseFile(WebKitWebView*, WebKitFileChooserRequest* request, const fs::path* path)
    {
        const char* files[] = { path->c_str(), nullptr };
        webkit_file_chooser_request_select_files(request, files);
        return TRUE;
    }

    static gboolean ChooseColor(WebKitWebView*, WebKitColorChooserRequest* request, gpointer)
    {
        const WebKitColor color { 0x12 / 255., 0x34 / 255., 0x56 / 255., 1 };
        webkit_color_chooser_request_set_color(request, &color);
        webkit_color_chooser_request_finish(request);
        return TRUE;
    }

    static void Complete(GObject*, GAsyncResult* result, gpointer data)
    {
        *static_cast<GAsyncResult**>(data) = G_ASYNC_RESULT(g_object_ref(result));
    }

    std::string Script(const fs::path& path, const char* uri)
    {
        g_autofree char* source = nullptr;
        g_autoptr(GError) error = nullptr;
        if (!g_file_get_contents(path.c_str(), &source, nullptr, &error))
            return error->message;
        Load("about:blank");
        GAsyncResult* result = nullptr;
        webkit_web_view_evaluate_javascript(view, source, -1, nullptr, uri, nullptr, Complete, &result);
        while (!result)
            g_main_context_iteration(nullptr, TRUE);
        g_autoptr(JSCValue) value = webkit_web_view_evaluate_javascript_finish(view, result, &error);
        g_object_unref(result);
        return error ? error->message : "";
    }

    WebKitImage* Snapshot(const char* uri, GError** error)
    {
        Load(uri);
        GAsyncResult* result = nullptr;
        webkit_web_view_get_snapshot(view, WEBKIT_SNAPSHOT_REGION_VISIBLE, WEBKIT_SNAPSHOT_OPTIONS_NONE,
            nullptr, Complete, &result);
        while (!result)
            g_main_context_iteration(nullptr, TRUE);
        auto* image = webkit_web_view_get_snapshot_finish(view, result, error);
        g_object_unref(result);
        return image;
    }

    // SoupServer replaces non-UTF-8 bytes in incoming headers. Read the
    // HTTP/1 request directly so the test sees the bytes sent by the client.
    std::string RunHeaderTest(char* source)
    {
        g_autoptr(GSocketService) server = g_socket_service_new();
        g_autoptr(GInetAddress) loopback = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
        g_autoptr(GSocketAddress) address = g_inet_socket_address_new(loopback, 0);
        g_autoptr(GSocketAddress) bound = nullptr;
        g_autoptr(GError) error = nullptr;
        if (!g_socket_listener_add_address(G_SOCKET_LISTENER(server), address, G_SOCKET_TYPE_STREAM,
                G_SOCKET_PROTOCOL_TCP, nullptr, &bound, &error))
            return error->message;
        g_signal_connect(server, "incoming", G_CALLBACK(+[](GSocketService*, GSocketConnection* connection,
            GObject*, gpointer data) -> gboolean {
            g_socket_set_timeout(g_socket_connection_get_socket(connection), 3);
            auto* stream = G_IO_STREAM(connection);
            g_autoptr(GDataInputStream) input = g_data_input_stream_new(g_io_stream_get_input_stream(stream));
            g_data_input_stream_set_newline_type(input, G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
            g_autofree char* request = g_data_input_stream_read_line(input, nullptr, nullptr, nullptr);
            if (!request)
                return TRUE;
            bool page = g_str_has_prefix(request, "GET / HTTP/");
            std::string body = page ? static_cast<const char*>(data) : "";
            while (true) {
                g_autofree char* line = g_data_input_stream_read_line(input, nullptr, nullptr, nullptr);
                if (!line || !*line)
                    break;
                constexpr char prefix[] = "X-Summit-Test: ";
                if (!page && !g_ascii_strncasecmp(line, prefix, sizeof(prefix) - 1))
                    body = line + sizeof(prefix) - 1;
            }
            std::string response = "HTTP/1.1 200 OK\r\nConnection: close\r\nCache-Control: no-store\r\nContent-Type: ";
            response += page ? "text/html" : "application/octet-stream";
            response += "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
            g_output_stream_write_all(g_io_stream_get_output_stream(stream), response.data(), response.size(), nullptr, nullptr, nullptr);
            return TRUE;
        }), source);
        auto port = g_inet_socket_address_get_port(G_INET_SOCKET_ADDRESS(bound));
        Load(("http://127.0.0.1:" + std::to_string(port) + "/").c_str());
        auto result = CheckTitle();
        g_socket_service_stop(server);
        return result;
    }

    std::string RunDownloadTest(const char* source)
    {
        struct State {
            const char* source;
            std::string cookies;
            bool received = false;
        } state { source, {} };
        g_autoptr(SoupServer) server = soup_server_new(nullptr, nullptr);
        soup_server_add_handler(server, nullptr, [](SoupServer*, SoupServerMessage* message,
            const char* path, GHashTable*, gpointer data) {
            auto& state = *static_cast<State*>(data);
            if (g_str_equal(path, "/file")) {
                const char* cookies = soup_message_headers_get_one(soup_server_message_get_request_headers(message), "Cookie");
                state.cookies = cookies ? cookies : "";
                state.received = true;
                soup_server_message_set_status(message, SOUP_STATUS_NO_CONTENT, nullptr);
                return;
            }
            soup_server_message_set_status(message, SOUP_STATUS_OK, nullptr);
            soup_server_message_set_response(message, "text/html", SOUP_MEMORY_COPY, state.source, std::strlen(state.source));
        }, &state, nullptr);
        g_autoptr(GError) error = nullptr;
        if (!soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error))
            return error->message;
        GSList* addresses = soup_server_get_uris(server);
        auto port = std::to_string(g_uri_get_port(static_cast<GUri*>(addresses->data)));
        g_slist_free_full(addresses, [](gpointer data) { g_uri_unref(static_cast<GUri*>(data)); });
        auto target = "http://127.0.0.1:" + port + "/";
        auto other = "http://localhost:" + port + "/";
        std::string result;
        for (bool sameSite : { true, false }) {
            Load(sameSite ? target.c_str() : other.c_str());
            state.received = false;
            g_autoptr(WebKitDownload) download = webkit_web_view_download_uri(view, (target + "file").c_str());
            while (!state.received)
                g_main_context_iteration(nullptr, TRUE);
            webkit_download_cancel(download);
            auto has = [&](const char* name) { return state.cookies.find(name) != std::string::npos; };
            if (!has("plain=target") || !has("lax=target") || has("strict=target") != sameSite || has("=other"))
                result += std::string(sameSite ? "Same-site" : "Cross-site") + " Cookie: " + state.cookies + " ";
        }
        soup_server_disconnect(server);
        return result;
    }

    std::string FreezeAndResume(unsigned& requests, bool& unexpected)
    {
        auto* target = webkit_web_view_get_wpe_view(view);
        wpe_view_unmap(target);
        wpe_view_set_visible(target, FALSE);
        while (g_strcmp0(webkit_web_view_get_title(view), "Hidden"))
            g_main_context_iteration(nullptr, TRUE);
        int answer = -1;
        webkit_summit_web_view_set_frozen(view, TRUE, [](WebKitWebView*, gboolean frozen, const char* blocker, gpointer data) {
            if (blocker)
                std::fprintf(stderr, "Freeze blocked by %s\n", blocker);
            *static_cast<int*>(data) = frozen;
        }, &answer);
        while (answer < 0)
            g_main_context_iteration(nullptr, TRUE);
        if (answer) {
            while (requests < 3)
                g_main_context_iteration(nullptr, TRUE);
            bool elapsed = false;
            g_timeout_add(350, [](gpointer data) -> gboolean {
                *static_cast<bool*>(data) = true;
                return G_SOURCE_REMOVE;
            }, &elapsed);
            while (!elapsed)
                g_main_context_iteration(nullptr, TRUE);
            webkit_summit_web_view_set_frozen(view, FALSE, nullptr, nullptr);
        }
        wpe_view_set_visible(target, TRUE);
        wpe_view_map(target);
        if (!answer)
            return "Page did not freeze";
        return unexpected ? "Handler made a request during freeze" : CheckTitle();
    }

    std::string RunHTTP(const fs::path& path, const char* fragment = "")
    {
        g_autofree char* source = nullptr;
        g_autoptr(GError) error = nullptr;
        if (!g_file_get_contents(path.c_str(), &source, nullptr, &error))
            return error->message;

        if (path.filename() == "download-cookies.http.html")
            return RunDownloadTest(source);
        if (path.filename() == "header-bytes.http.html")
            return RunHeaderTest(source);

        // Each test gets its own loopback origin. Only the test page and
        // specific test endpoints are served, with no filesystem routing.
        struct State {
            const char* source;
            unsigned requests = 0;
            bool unexpected = false;
            std::string redirectTarget { };
        } state { source };
        g_autoptr(SoupServer) server = soup_server_new(nullptr, nullptr);
        soup_server_add_handler(server, nullptr, [](SoupServer*, SoupServerMessage* message,
            const char* path, GHashTable*, gpointer data) {
            const char* body = nullptr;
            const char* type = "text/html; charset=utf-8";
            auto& state = *static_cast<State*>(data);
            if (g_str_equal(path, "/"))
                body = state.source;
            else if (g_str_equal(path, "/picture")) {
                ++state.requests;
                type = "image/svg+xml";
                body = "<svg xmlns='http://www.w3.org/2000/svg' width='1' height='1'/>";
            } else if (g_str_equal(path, "/style")) {
                ++state.requests;
                type = "text/css";
                body = "body { color: green }";
            } else if (g_str_equal(path, "/missing"))
                ++state.requests;
            else if (g_str_equal(path, "/unexpected"))
                state.unexpected = true;
            else if (g_str_equal(path, "/referrer")) {
                soup_message_headers_append(soup_server_message_get_response_headers(message), "Access-Control-Allow-Origin", "*");
                type = "text/plain";
                body = soup_message_headers_get_one(soup_server_message_get_request_headers(message), "Referer");
                if (!body)
                    body = "";
            } else if (g_str_equal(path, "/redirect-referrer") && !state.redirectTarget.empty()) {
                soup_server_message_set_redirect(message, SOUP_STATUS_FOUND, state.redirectTarget.c_str());
                return;
            } else if (g_str_equal(path, "/echo-header")) {
                type = "application/octet-stream";
                body = soup_message_headers_get_one(soup_server_message_get_request_headers(message), "X-Summit-Test");
            } else if (g_str_has_prefix(path, "/status/")) {
                for (int status : { 200, 204, 205, 304 }) {
                    if ("/status/" + std::to_string(status) == path) {
                        soup_server_message_set_status(message, status, nullptr);
                        return;
                    }
                }
            }
            if (!body) {
                soup_server_message_set_status(message, SOUP_STATUS_NOT_FOUND, nullptr);
                return;
            }
            soup_server_message_set_status(message, SOUP_STATUS_OK, nullptr);
            soup_server_message_set_response(message, type, SOUP_MEMORY_COPY, body, std::strlen(body));
        }, &state, nullptr);
        if (!soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error))
            return error->message;
        const bool crossPort = path.filename() == "referrer.http.html";
        if (crossPort && !soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, &error))
            return error->message;
        GSList* addresses = soup_server_get_uris(server);
        g_autofree char* uri = g_uri_to_string(static_cast<GUri*>(addresses->data));
        std::string url = std::string(uri) + fragment;
        if (crossPort && addresses->next) {
            auto* other = static_cast<GUri*>(addresses->next->data);
            g_autofree char* origin = g_uri_to_string(other);
            state.redirectTarget = std::string(origin) + "referrer";
            url += "?other=" + std::to_string(g_uri_get_port(other));
        }
        g_slist_free_full(addresses, [](gpointer data) { g_uri_unref(static_cast<GUri*>(data)); });
        Load(url.c_str());
        auto result = path.filename() == "frozen-load.http.html" ? FreezeAndResume(state.requests, state.unexpected) : CheckTitle();
        soup_server_disconnect(server);
        return result;
    }

    std::string Run(const fs::path& path)
    {
        if (path.filename().string().ends_with(".http.html"))
            return RunHTTP(path);
        g_autofree char* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
        if (!uri)
            return "Invalid path";
        if (path.extension() == ".js")
            return Script(path, uri);

        auto reference = path.parent_path() / (path.stem().string() + "-ref.html");
        if (!fs::exists(reference)) {
            Load(uri);
            return CheckTitle();
        }

        g_autoptr(GError) error = nullptr;
        g_autoptr(WebKitImage) actual = Snapshot(uri, &error);
        if (!actual)
            return error->message;
        g_autofree char* referenceURI = g_filename_to_uri(reference.c_str(), nullptr, nullptr);
        if (!referenceURI)
            return "Invalid reference path";
        g_autoptr(WebKitImage) expected = Snapshot(referenceURI, &error);
        if (!expected)
            return error->message;
        // WebKitImage's GIcon comparison skips any padding at the end of each row.
        if (!webkit_image_get_width(actual) || !webkit_image_get_height(actual)
            || !g_icon_equal(G_ICON(actual), G_ICON(expected)))
            return "Rendering differs from " + reference.filename().string();
        return {};
    }
};
}

int main(int argc, char** argv)
{
    if (argc != 2 || !fs::is_directory(argv[1])) {
        std::fprintf(stderr, "Usage: summit-web-tests tests/engine/web\n");
        return 2;
    }
    const auto directory = fs::absolute(argv[1]);
    std::vector<fs::path> tests;
    auto collect = [&](const fs::path& folder) {
        for (const auto& entry : fs::directory_iterator(folder)) {
            const auto& path = entry.path();
            if (entry.is_regular_file() && (path.extension() == ".js"
                || (path.extension() == ".html" && !path.string().ends_with("-ref.html"))))
                tests.push_back(path);
        }
    };
    collect(directory);
    if (g_getenv("SUMMIT_WEB_TEST_MEDIA") && fs::is_directory(directory / "media"))
        collect(directory / "media");
    const auto features = directory / "features";
    if (fs::is_directory(features)) {
        for (const auto& entry : fs::directory_iterator(features)) {
            if (entry.is_directory())
                collect(entry.path());
        }
    }
    if (tests.empty()) {
        std::fprintf(stderr, "No web tests found\n");
        return 2;
    }
    std::sort(tests.begin(), tests.end());

    g_autoptr(WPEDisplay) display = wpe_display_headless_new();
    g_autoptr(GError) error = nullptr;
    if (!wpe_display_connect(display, &error)) {
        std::fprintf(stderr, "%s\n", error->message);
        return 2;
    }
    g_autoptr(WebKitNetworkSession) session = webkit_network_session_new_ephemeral();
    unsigned failed = 0;
    auto saltTimer = g_timeout_add_seconds(30, [](gpointer) -> gboolean {
        std::fprintf(stderr, "FAIL fingerprinting salts timed out\n");
        std::exit(1);
    }, nullptr);
    if (auto failure = CheckFingerprintingSalts(); !failure.empty()) {
        std::fprintf(stderr, "FAIL fingerprinting salts %s\n", failure.c_str());
        ++failed;
    } else
        std::puts("PASS fingerprinting salts");
    g_source_remove(saltTimer);
    for (auto& path : tests) {
        const auto name = path.lexically_relative(directory).string();
        g_autoptr(WebKitWebView) view = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
            "display", display, "network-session", session, nullptr));
        if (path.parent_path().parent_path() == features
            && !EnableFeature(view, path.parent_path().filename().string())) {
            std::fprintf(stderr, "FAIL %s feature unavailable\n", name.c_str());
            ++failed;
            continue;
        }
        auto* platformView = webkit_web_view_get_wpe_view(view);
        wpe_view_resized(platformView, 640, 480);
        wpe_view_map(platformView);
        Page page { view };
        g_signal_connect(view, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, Page* page) {
            if (event == WEBKIT_LOAD_FINISHED)
                page->loaded = true;
        }), &page);
        g_signal_connect(view, "load-failed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent,
            const char* uri, GError* error, gpointer) -> gboolean {
            std::fprintf(stderr, "FAIL %s %s\n", uri, error->message);
            std::exit(1);
        }), nullptr);
        g_signal_connect(view, "web-process-terminated", G_CALLBACK(+[](WebKitWebView* view,
            WebKitWebProcessTerminationReason, gpointer) {
            std::fprintf(stderr, "FAIL web process terminated loading %s\n", webkit_web_view_get_uri(view));
            std::exit(1);
        }), nullptr);
        g_signal_connect(view, "notify::title", G_CALLBACK(Page::Titled), nullptr);
        g_signal_connect(view, "run-file-chooser", G_CALLBACK(Page::ChooseFile), &path);
        g_signal_connect(view, "run-color-chooser", G_CALLBACK(Page::ChooseColor), nullptr);
        auto timer = g_timeout_add_seconds(10, [](gpointer data) -> gboolean {
            auto* path = static_cast<const fs::path*>(data);
            std::fprintf(stderr, "FAIL %s timed out\n", path->c_str());
            std::exit(1);
        }, &path);
        std::string result;
        if (path.filename() == "blob-media.http.html") {
            auto* settings = webkit_web_view_get_settings(view);
            webkit_settings_set_enable_webrtc(settings, TRUE);
            webkit_settings_set_enable_media_stream(settings, TRUE);
            webkit_settings_set_enable_mock_capture_devices(settings, TRUE);
            for (bool allowCamera : { false, true }) {
                CapturePrompts prompts { allowCamera };
                auto id = g_signal_connect(view, "permission-request", G_CALLBACK(CapturePrompts::Handle), &prompts);
                result = page.RunHTTP(path, allowCamera ? "#video" : "#audio");
                g_signal_handler_disconnect(view, id);
                if (!result.empty())
                    break;
                if (prompts.audio != 1 || prompts.video != 1 || prompts.unexpected) {
                    result = "Expected one camera and one microphone prompt on the blob page only";
                    break;
                }
            }
        } else if (path.filename() == "download-cookies.http.html") {
            result = page.Run(path);
            if (!result.empty())
                result = "Private " + result;
            g_autofree char* folder = g_dir_make_tmp("summit-download-XXXXXX", nullptr);
            if (!folder)
                result += "Cannot create a temporary profile";
            else {
                g_autoptr(WebKitNetworkSession) ordinary = webkit_network_session_new(folder, folder);
                g_autoptr(WebKitWebView) other = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
                    "display", display, "network-session", ordinary, nullptr));
                Page normal { other };
                auto id = g_signal_connect(other, "load-changed", G_CALLBACK(+[](WebKitWebView*, WebKitLoadEvent event, Page* page) {
                    if (event == WEBKIT_LOAD_FINISHED)
                        page->loaded = true;
                }), &normal);
                auto failure = normal.Run(path);
                g_signal_handler_disconnect(other, id);
                if (!failure.empty())
                    result += "Ordinary " + failure;
            }
            if (folder) {
                std::error_code error;
                fs::remove_all(folder, error);
                if (error)
                    result += "Cannot remove the temporary profile: " + error.message();
            }
        } else
            result = page.Run(path);
        g_source_remove(timer);
        g_signal_handlers_disconnect_by_data(view, &page);
        wpe_view_unmap(platformView);
        if (result.empty())
            std::printf("PASS %s\n", name.c_str());
        else {
            std::fprintf(stderr, "FAIL %s %s\n", name.c_str(), result.c_str());
            ++failed;
        }
    }
    std::printf("%zu tests, %u failures\n", tests.size(), failed);
    return failed ? 1 : 0;
}
