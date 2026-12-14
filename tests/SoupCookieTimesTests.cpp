// Runs against the same libsoup and SQLite as the Android browser.
#define USE(feature) USE_##feature
#define USE_SUMMIT 1
#include "SummitCookieTimes.h"
#include "SummitResponseCookies.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>

using namespace WebKit::SummitCookieTimes;

static void add(SoupCookieJar* jar, const char* host, const char* name, const char* value, int lifetime = 86400)
{
    soup_cookie_jar_add_cookie(jar, soup_cookie_new(name, value, host, "/", lifetime));
}

static unsigned count(SoupCookieJar* jar, gint64 since, bool remove = false)
{
    unsigned n = 0;
    GSList* cookies = soup_cookie_jar_all_cookies(jar);
    for (GSList* p = cookies; p; p = p->next) {
        auto* cookie = static_cast<SoupCookie*>(p->data);
        if (!modifiedSince(jar, cookie, since))
            continue;
        ++n;
        if (remove)
            soup_cookie_jar_delete_cookie(jar, cookie);
    }
    soup_cookies_free(cookies);
    return n;
}

int main()
{
    const char* path = "range-test.db";
    std::remove(path);
    auto* jar = soup_cookie_jar_db_new(path, false);
    add(jar, "site.test", "legacy", "old");
    attach(jar);
    add(jar, "site.test", "older", "1");
    add(jar, "site.test", "replaced", "1");
    g_usleep(20000);
    auto since = g_get_real_time();
    g_usleep(20000);
    add(jar, "site.test", "replaced", "2");
    add(jar, "third.test", "new", "1");
    add(jar, "site.test", "session", "1", -1);
    assert(count(jar, since) == 3);
    assert(count(jar, 0) == 4);
    g_object_unref(jar);

    jar = soup_cookie_jar_db_new(path, false);
    attach(jar);
    assert(count(jar, since, true) == 2);
    assert(count(jar, since) == 0);
    g_object_unref(jar);

    jar = soup_cookie_jar_db_new(path, false);
    attach(jar);
    assert(count(jar, 0) == 1);
    GSList* remaining = soup_cookie_jar_all_cookies(jar);
    assert(g_slist_length(remaining) == 2); // older + untracked legacy
    soup_cookies_free(remaining);
    g_object_unref(jar);
    std::remove(path);

    jar = soup_cookie_jar_new();
    attach(jar);
    add(jar, "site.test", "older", "3", -1);
    assert(count(jar, since, true) == 1 && !count(jar, 0));
    g_object_unref(jar);
    auto* session = soup_session_new();
    jar = soup_cookie_jar_new();
    soup_session_add_feature(session, SOUP_SESSION_FEATURE(jar));
    for (bool allow : { false, true }) {
        auto* message = soup_message_new("GET", "https://site.test/");
        auto* headers = soup_message_get_response_headers(message);
        soup_message_headers_append(headers, "Request-OTR", "1");
        soup_message_headers_append(headers, "Set-Cookie", "a=1; Secure; HttpOnly");
        soup_message_headers_append(headers, "Set-Cookie", "b=2; Secure");
        WebKit::SummitResponseCookies::hold(message);
        assert(!soup_message_headers_get_one(headers, "Set-Cookie"));
        assert(!soup_cookie_jar_all_cookies(jar));
        if (allow)
            WebKit::SummitResponseCookies::accept(message, session);
        g_object_unref(message);
    }
    auto* accepted = soup_cookie_jar_all_cookies(jar);
    assert(g_slist_length(accepted) == 2);
    soup_cookies_free(accepted);
    g_object_unref(jar);
    g_object_unref(session);
    puts("PASS Request-OTR cookies held, discarded or accepted");
    puts("PASS cookie timestamps, overwrite, persistence, range deletion and ephemeral jar");
}
