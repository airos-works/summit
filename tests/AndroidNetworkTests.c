// Exercises the actual Cerbero libraries on Android. Run tools/android/test-network.sh.
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <libsoup/soup.h>
#include <openssl/ct.h>
#include <stdlib.h>

static gboolean certificate_error(
    GTlsConnection* tls, GTlsCertificate* cert, GTlsCertificateFlags flags, gpointer data)
{
    *(GTlsCertificateFlags*)data = flags;
    return FALSE;
}

static GTlsClientConnection* handshake(unsigned port, GTlsClientConnection* source, GTlsCertificateFlags expected)
{
    g_autoptr(GSocketClient) client = g_socket_client_new();
    g_autoptr(GError) error = NULL;
    g_socket_client_set_timeout(client, 6);
    g_autoptr(GSocketConnection) tcp = g_socket_client_connect_to_host(client, "127.0.0.1", port, NULL, &error);
    g_assert_no_error(error);
    g_autoptr(GSocketConnectable) name = g_network_address_new("localhost", port);
    GIOStream* tls = g_tls_client_connection_new(G_IO_STREAM(tcp), name, &error);
    g_assert_no_error(error);
    g_object_set(tls, "session-resumption-enabled", FALSE, NULL);
    GTlsCertificateFlags flags = 0;
    g_signal_connect(tls, "accept-certificate", G_CALLBACK(certificate_error), &flags);
    if (source)
        g_tls_client_connection_copy_session_state(G_TLS_CLIENT_CONNECTION(tls), source);
    gboolean ok = g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL, &error);
    g_signal_handlers_disconnect_by_data(tls, &flags);
    gboolean reused = FALSE;
    g_object_get(tls, "session-reused", &reused, NULL);
    STACK_OF(SCT)* scts = g_object_get_data(G_OBJECT(tls), "summit-peer-scts");
    g_print("port %u handshake %d errors %x session reused %d SCTs %d (%s)\n", port, ok, flags, reused,
        scts ? sk_SCT_num(scts) : 0, error ? error->message : "OK");
    if (port == 18928) {
        g_assert_nonnull(scts);
        g_assert_cmpint(sk_SCT_num(scts), ==, 1);
        g_assert_cmpint(SCT_get_source(sk_SCT_value(scts, 0)), ==, SCT_SOURCE_TLS_EXTENSION);
    }
    g_assert_cmpuint(flags, ==, expected);
    g_assert_cmpint(ok, ==, !expected);
    g_assert_cmpint(reused, ==, !!source);
    if (ok) {
        // TLS 1.3 tickets arrive after the handshake. Read the response before copying.
        const char request[] = "GET / HTTP/1.0\r\n\r\n";
        g_output_stream_write_all(
            g_io_stream_get_output_stream(tls), request, sizeof(request) - 1, NULL, NULL, &error);
        g_assert_no_error(error);
        char buffer[2048];
        g_assert_cmpint(
            g_input_stream_read(g_io_stream_get_input_stream(tls), buffer, sizeof(buffer), NULL, &error), >, 0);
        g_assert_no_error(error);
    }
    g_io_stream_close(tls, NULL, NULL);
    return G_TLS_CLIENT_CONNECTION(tls);
}

// Cookie domains are case insensitive. Normalizing the attribute must not
// let a site set a cookie for the whole public suffix (#1171).
static void cookieDomainCase(void)
{
    g_autoptr(GUri) origin = g_uri_parse("https://one.example.co.uk/", SOUP_HTTP_URI_FLAGS, NULL);
    g_autoptr(GUri) sibling = g_uri_parse("https://two.example.co.uk/", SOUP_HTTP_URI_FLAGS, NULL);
    g_autoptr(GUri) unrelated = g_uri_parse("https://other.co.uk/", SOUP_HTTP_URI_FLAGS, NULL);
    const char* domains[] = { "Example.co.uk", ".Example.CO.UK" };
    for (unsigned i = 0; i < G_N_ELEMENTS(domains); ++i) {
        g_autoptr(SoupCookieJar) jar = soup_cookie_jar_new();
        g_autofree char* cookie = g_strdup_printf("shared=yes; Domain=%s; Path=/; Secure", domains[i]);
        soup_cookie_jar_set_cookie_with_first_party(jar, origin, origin, cookie);
        soup_cookie_jar_set_cookie_with_first_party(jar, origin, origin, "bad=yes; Domain=Co.uk; Path=/; Secure");
        g_autofree char* values = soup_cookie_jar_get_cookies(jar, sibling, TRUE);
        g_assert_cmpstr(values, ==, "shared=yes");
        g_assert_null(soup_cookie_jar_get_cookies(jar, unrelated, TRUE));
    }
    g_print("mixed case cookie domains and public suffix rejection OK\n");
}

static void cookies(void)
{
    g_autoptr(GUri) uri = g_uri_parse("https://httpbin.org/cookies/set?x=1", SOUP_HTTP_URI_FLAGS, NULL);
    g_autoptr(GUri) child = g_uri_parse("https://sub.httpbin.org/", SOUP_HTTP_URI_FLAGS, NULL);
    // httpbin.org itself is a public suffix. Its siblings and children must stay isolated.
    g_assert_true(soup_tld_domain_is_public_suffix("httpbin.org"));
    g_remove("jar.sqlite");
    SoupCookieJar* jar = soup_cookie_jar_db_new("jar.sqlite", FALSE);
    soup_cookie_jar_set_accept_policy(jar, SOUP_COOKIE_JAR_ACCEPT_NO_THIRD_PARTY);
    soup_cookie_jar_set_cookie_with_first_party(jar, uri, uri, "x=1; Max-Age=86400; Path=/; Secure");
    soup_cookie_jar_set_cookie_with_first_party(jar, child, child, "y=2; Domain=httpbin.org; Path=/; Secure");
    soup_cookie_jar_set_cookie_with_first_party(jar, uri, child, "z=3; Path=/; Secure");
    g_autofree char* values = soup_cookie_jar_get_cookies(jar, uri, TRUE);
    g_print("cookies at httpbin.org: %s\n", values);
    g_assert_cmpstr(values, ==, "x=1");
    g_assert_null(soup_cookie_jar_get_cookies(jar, child, TRUE));
    g_object_unref(jar);
    jar = soup_cookie_jar_db_new("jar.sqlite", FALSE);
    g_autofree char* persisted = soup_cookie_jar_get_cookies(jar, uri, TRUE);
    g_assert_cmpstr(persisted, ==, "x=1");
    g_assert_null(soup_cookie_jar_get_cookies(jar, child, TRUE));
    g_object_unref(jar);
    g_print("cookie scope and persistence OK\n");
}

// A time-range clear distinguishes cookies of the same name on different
// paths, including after replacing one of them and restarting (#541).
static void cookieDates(void)
{
    g_remove("dates.sqlite");
    SoupCookieJar* jar = soup_cookie_jar_db_new("dates.sqlite", FALSE);
    soup_cookie_jar_add_cookie(jar, soup_cookie_new("id", "same", "example.org", "/", 86400));
    soup_cookie_jar_add_cookie(jar, soup_cookie_new("id", "same", "example.org", "/other", 86400));
    GSList* cookies = soup_cookie_jar_all_cookies(jar);
    g_assert_cmpuint(g_slist_length(cookies), ==, 2);
    gint64 first = 0;
    for (GSList* item = cookies; item; item = item->next) {
        if (g_str_equal(soup_cookie_get_path(item->data), "/"))
            first = soup_cookie_get_last_modified(item->data);
    }
    soup_cookies_free(cookies);
    g_assert_cmpint(first, >, 0);
    g_usleep(2000);
    gint64 since = g_get_real_time();
    soup_cookie_jar_add_cookie(jar, soup_cookie_new("id", "same", "example.org", "/other", 86400));
    soup_cookie_jar_add_cookie(jar, soup_cookie_new("session", "1", "example.org", "/", -1));
    cookies = soup_cookie_jar_all_cookies(jar);
    g_assert_cmpuint(g_slist_length(cookies), ==, 3);
    gint64 replaced = 0;
    for (GSList* item = cookies; item; item = item->next) {
        if (g_str_equal(soup_cookie_get_name(item->data), "session"))
            g_assert_cmpint(soup_cookie_get_last_modified(item->data), >=, since);
        else if (g_str_equal(soup_cookie_get_path(item->data), "/other"))
            replaced = soup_cookie_get_last_modified(item->data);
    }
    g_assert_cmpint(replaced, >=, since);
    soup_cookies_free(cookies);
    g_object_unref(jar);

    jar = soup_cookie_jar_db_new("dates.sqlite", FALSE);
    cookies = soup_cookie_jar_all_cookies(jar);
    g_assert_cmpuint(g_slist_length(cookies), ==, 2);
    for (GSList* item = cookies; item; item = item->next) {
        gint64 modified = soup_cookie_get_last_modified(item->data);
        if (modified >= since) {
            g_assert_cmpint(modified, ==, replaced);
            soup_cookie_jar_delete_cookie(jar, item->data);
        }
    }
    soup_cookies_free(cookies);
    g_object_unref(jar);
    jar = soup_cookie_jar_db_new("dates.sqlite", FALSE);
    cookies = soup_cookie_jar_all_cookies(jar);
    g_assert_cmpuint(g_slist_length(cookies), ==, 1);
    g_assert_cmpstr(soup_cookie_get_path(cookies->data), ==, "/");
    g_assert_cmpint(soup_cookie_get_last_modified(cookies->data), ==, first);
    soup_cookies_free(cookies);
    g_object_unref(jar);
    g_remove("dates.sqlite");
    g_print("cookie write dates and per-path deletion OK\n");
}

static void finished(GObject* session, GAsyncResult* result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    *(GBytes**)data = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &error);
    g_assert_no_error(error);
}

static int request(SoupSession* session, GMainContext* context)
{
    g_autoptr(SoupMessage) msg = soup_message_new("GET", "https://localhost:18925/");
    g_autoptr(GBytes) bytes = NULL;
    soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, NULL, finished, &bytes);
    while (!bytes)
        g_main_context_iteration(context, TRUE);
    g_assert_cmpint(soup_message_get_http_version(msg), ==, SOUP_HTTP_2_0);
    gsize size;
    const char* text = g_bytes_get_data(bytes, &size);
    g_autofree char* id = g_strndup(text, size);
    g_assert_cmpint(atoi(id), >, 0);
    return atoi(id);
}

// NetworkDataTaskSoup stops a less-public connection at SoupMessage::starting.
// Check a reused HTTP/2 connection too. The server independently checks that
// the cancelled stream never arrives.
static void stopBeforeHeaders(SoupMessage* message, GCancellable* cancellable)
{
    g_assert_nonnull(soup_message_get_remote_address(message));
    g_cancellable_cancel(cancellable);
}

static void stopped(GObject* session, GAsyncResult* result, gpointer data)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GBytes) bytes = soup_session_send_and_read_finish(SOUP_SESSION(session), result, &error);
    g_assert_null(bytes);
    g_assert_error(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
    *(gboolean*)data = TRUE;
}

static void checkBeforeSend(SoupSession* session, GMainContext* context)
{
    gboolean done = FALSE;
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    g_autoptr(SoupMessage) msg = soup_message_new("GET", "https://localhost:18925/blocked");
    g_signal_connect(msg, "starting", G_CALLBACK(stopBeforeHeaders), cancel);
    soup_session_send_and_read_async(session, msg, G_PRIORITY_DEFAULT, cancel, stopped, &done);
    while (!done)
        g_main_context_iteration(context, TRUE);
    g_assert_true(g_cancellable_is_cancelled(cancel));
}

static void http2(GMainContext* context)
{
    g_main_context_push_thread_default(context);
    SoupSession* session
        = g_object_new(SOUP_TYPE_SESSION, "idle-timeout", 2u, "timeout", 0u, "proxy-resolver", NULL, NULL);
    int first = request(session, context);
    while (g_main_context_iteration(context, FALSE)) { }
    // Count just the connection sources, ignoring the session queue and GLib internals.
    // A marker bounds the ids issued so far on this freshly created context.
    GSource* marker = g_idle_source_new();
    guint end = g_source_attach(marker, context);
    g_source_destroy(marker);
    g_source_unref(marker);
    g_autoptr(GSource) socket = NULL;
    for (guint i = 1; i < end; i++) {
        GSource* source = g_main_context_find_source_by_id(context, i);
        if (!source)
            continue;
        const char* name = g_source_get_name(source);
        if (!g_strcmp0(name, "Soup HTTP/2 socket and idle timeout")) {
            g_assert_null(socket);
            socket = g_source_ref(source);
        }
        g_assert_cmpstr(name, !=, "Soup HTTP/2 read source");
        g_assert_cmpstr(name, !=, "Soup connection idle timeout");
    }
    g_assert_nonnull(socket);
    int next = request(session, context);
    g_assert_cmpint(first, ==, next);
    checkBeforeSend(session, context);
    // Let the session finish releasing the message, then drive the loop
    // until the idle connection actually closes, even on a busy emulator.
    gint64 until = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
    while (!g_source_is_destroyed(socket) && g_get_monotonic_time() < until) {
        g_main_context_iteration(context, FALSE);
        g_usleep(5000);
    }
    g_assert_true(g_source_is_destroyed(socket));
    int last = request(session, context);
    g_print("h2 connection IDs %d %d %d\n", first, next, last);
    g_assert_cmpint(first, !=, last);
    soup_session_abort(session);
    g_object_unref(session);
    g_main_context_pop_thread_default(context);
}

int main(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree char* ca = g_canonicalize_filename("ca.pem", NULL);
    g_autoptr(GTlsDatabase) db = g_tls_file_database_new(ca, &error);
    g_assert_no_error(error);
    g_tls_backend_set_default_database(g_tls_backend_get_default(), db);

    cookieDomainCase();
    cookies();
    cookieDates();
    http2(g_main_context_default());
    g_autoptr(GMainContext) context = g_main_context_new();
    http2(context);

    g_object_unref(handshake(18923, NULL, G_TLS_CERTIFICATE_REVOKED));
    g_object_unref(handshake(18924, NULL, G_TLS_CERTIFICATE_GENERIC_ERROR));
    g_object_unref(handshake(18927, NULL, G_TLS_CERTIFICATE_GENERIC_ERROR));
    g_object_unref(handshake(18928, NULL, 0));
    g_object_unref(handshake(18929, NULL, 0));
    // TLS 1.3 and 1.2. Only an explicit copy may resume.
    for (unsigned port = 18922; port <= 18926; port += 4) {
        GTlsClientConnection* first = handshake(port, NULL, 0);
        GTlsClientConnection* second = handshake(port, first, 0);
        g_object_unref(first);
        g_object_unref(handshake(port, second, 0));
        g_object_unref(second);
        g_object_unref(handshake(port, NULL, 0));
    }
    return 0;
}
