// Run against Summit's libsoup in the Linux build container:
// export PKG_CONFIG_PATH=/opt/summit-deps/lib/pkgconfig
// clang++ -std=c++20 linux/tests/Authentication.cpp \
//     $(pkg-config --cflags --libs libsoup-3.0) -o ./authentication
// LD_LIBRARY_PATH=/opt/summit-deps/lib ./authentication
#include <libsoup/soup.h>
#include <array>
#include <cstdio>

// Three concurrent requests to a local site, as for tabs and a navigation
// preload (#1269). Only the request that gives up should receive a 401.
struct Trial {
    GMainLoop* loop;
    std::array<SoupMessage*, 3> messages { };
    SoupAuth* question { nullptr };
    unsigned asked { 0 };
    unsigned finished { 0 };
};

static void serve(SoupServer*, SoupServerMessage* message, const char*, GHashTable*, gpointer)
{
    auto* request = soup_server_message_get_request_headers(message);
    if (soup_message_headers_get_one(request, "Authorization")) {
        soup_server_message_set_status(message, SOUP_STATUS_OK, nullptr);
        return;
    }
    auto* response = soup_server_message_get_response_headers(message);
    soup_message_headers_append(response, "WWW-Authenticate", "Basic realm=\"test\"");
    soup_server_message_set_status(message, SOUP_STATUS_UNAUTHORIZED, nullptr);
}

static gboolean challenge(SoupMessage*, SoupAuth* auth, gboolean retry, gpointer data)
{
    auto& trial = *static_cast<Trial*>(data);
    if (retry || (trial.question && trial.question != auth))
        return false;
    if (!trial.question)
        trial.question = SOUP_AUTH(g_object_ref(auth));
    if (++trial.asked == trial.messages.size()) {
        g_idle_add_once([](gpointer data) {
            auto& trial = *static_cast<Trial*>(data);
            // The same contract as NetworkDataTaskSoup::cancelAuthentication.
            if (g_object_get_data(G_OBJECT(trial.question), "auth-gives-up-each")) {
                g_object_set_data(G_OBJECT(trial.messages[0]), "auth-given-up", GINT_TO_POINTER(1));
                g_object_notify(G_OBJECT(trial.question), "is-cancelled");
            } else
                soup_auth_cancel(trial.question);
        }, data);
    }
    return true;
}

static void done(GObject* session, GAsyncResult* result, gpointer data)
{
    auto& trial = *static_cast<Trial*>(data);
    auto* message = soup_session_get_async_result_message(SOUP_SESSION(session), result);
    if (auto* bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, nullptr))
        g_bytes_unref(bytes);
    if (message == trial.messages[0] && trial.question && !soup_auth_is_cancelled(trial.question))
        soup_auth_authenticate(trial.question, "tester", "local");
    if (++trial.finished == trial.messages.size())
        g_main_loop_quit(trial.loop);
}

int main()
{
    Trial trial { g_main_loop_new(nullptr, false) };
    auto* server = soup_server_new(nullptr, nullptr);
    if (!soup_server_listen_local(server, 0, SOUP_SERVER_LISTEN_IPV4_ONLY, nullptr))
        return 2;
    soup_server_add_handler(server, nullptr, serve, nullptr, nullptr);
    auto* addresses = soup_server_get_uris(server);
    // Each waiting request needs a connection until it gets an answer.
    auto* session = soup_session_new_with_options("max-conns-per-host", 6, nullptr);
    for (auto& message : trial.messages) {
        message = soup_message_new_from_uri("GET", static_cast<GUri*>(addresses->data));
        g_signal_connect(message, "authenticate", G_CALLBACK(challenge), &trial);
        soup_session_send_and_read_async(session, message, G_PRIORITY_DEFAULT, nullptr, done, &trial);
    }
    auto timeout = g_timeout_add_seconds(10, [](gpointer data) -> gboolean {
        g_main_loop_quit(static_cast<Trial*>(data)->loop);
        return G_SOURCE_REMOVE;
    }, &trial);
    g_main_loop_run(trial.loop);
    bool passed = trial.finished == trial.messages.size();
    if (passed)
        g_source_remove(timeout);
    for (auto* message : trial.messages) {
        auto expected = message == trial.messages[0] ? SOUP_STATUS_UNAUTHORIZED : SOUP_STATUS_OK;
        if (soup_message_get_status(message) != expected) {
            std::fprintf(stderr, "Expected HTTP %u, got %u\n", expected, soup_message_get_status(message));
            passed = false;
        }
        g_object_unref(message);
    }
    g_clear_object(&trial.question);
    g_object_unref(session);
    g_slist_free_full(addresses, [](gpointer uri) { g_uri_unref(static_cast<GUri*>(uri)); });
    g_object_unref(server);
    g_main_loop_unref(trial.loop);
    return passed ? 0 : 1;
}
