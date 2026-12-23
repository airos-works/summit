#include "Passkeys.h"

#include "AutoFill.h"
#include "Browser.h"
#include "Fingerprint.h"
#include "Secrets.h"
#include "core/TestingSwitches.h"
#include "core/WebAppIcon.h"
#include "core/AutoFill.h"
#include "core/NetworkSettings.h"
#include "ui/PageScripts.h"

#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

// The engine's side (UIProcess/WebAuthentication/wpe/PasskeysWPE.cpp).
extern "C" {
typedef gboolean (*WebKitSummitPasskeyListFunc)(const char* keyring, GPtrArray* identifiers, GPtrArray* secondaryIdentifiers, GPtrArray* data, gpointer userData);
typedef gboolean (*WebKitSummitPasskeyAddFunc)(const char* keyring, const char* identifier, const char* secondaryIdentifier, GBytes* data, gpointer userData);
typedef gboolean (*WebKitSummitPasskeyRemoveFunc)(const char* keyring, const char* identifier, const char* secondaryIdentifier, gpointer userData);
typedef struct {
    WebKitSummitPasskeyListFunc list;
    WebKitSummitPasskeyAddFunc add;
    WebKitSummitPasskeyRemoveFunc remove;
} WebKitSummitPasskeyStore;
typedef void (*WebKitSummitPasskeyHandler)(WebKitWebView*, const char* kind, GVariant* message, gpointer userData);
typedef void (*WebKitSummitPasskeyFetcher)(WebKitWebView*, const char* url, const char* userAgent, guint64 token, gpointer userData);
void webkit_summit_passkeys_set_store(const WebKitSummitPasskeyStore*, gpointer userData);
void webkit_summit_web_view_set_passkey_handler(WebKitWebView*, WebKitSummitPasskeyHandler, gpointer userData, GDestroyNotify);
void webkit_summit_passkey_answer(guint64 identifier, gint account, gboolean userVerified);
void webkit_summit_passkeys_set_verifies_users(gboolean verifies);
void webkit_summit_passkey_answer_security_key(guint64 identifier, const char* pin, gint account);
void webkit_summit_passkeys_set_fetcher(WebKitSummitPasskeyFetcher, gpointer userData);
void webkit_summit_passkeys_fetched(guint64 token, guint status, const char* mimeType, GBytes* body, const char* error);
}

namespace summit::desktop {

namespace {

constexpr const char* kWorld = "summit-passkeys";
constexpr const char* kHandler = "summitPasskeys";
// A conditional create() within this long of a password sign-in makes a
// passkey without asking, as on air/OS.
constexpr int64_t kSignInWindow = 5 * 60 * G_USEC_PER_SEC;

void RunOnMain(std::function<void()> work)
{
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        std::unique_ptr<std::function<void()>> owned(static_cast<std::function<void()>*>(data));
        (*owned)();
        return G_SOURCE_REMOVE;
    }, new std::function<void()>(std::move(work)), nullptr);
}

// A field of the engine's message: one value, or the n-th of an array.
GVariant* Field(GVariant* message, const char* name)
{
    return g_variant_lookup_value(message, name, nullptr);
}

std::string String(GVariant* message, const char* name)
{
    GVariant* value = Field(message, name);
    std::string text = value && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ? g_variant_get_string(value, nullptr) : "";
    if (value)
        g_variant_unref(value);
    return text;
}

std::vector<std::string> Strings(GVariant* message, const char* name)
{
    std::vector<std::string> strings;
    GVariant* value = Field(message, name);
    if (!value)
        return strings;
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
        strings.emplace_back(g_variant_get_string(value, nullptr));
    else if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING_ARRAY)) {
        gsize count = 0;
        const char** items = g_variant_get_strv(value, &count);
        for (gsize i = 0; i < count; ++i)
            strings.emplace_back(items[i]);
        g_free(items);
    }
    g_variant_unref(value);
    return strings;
}

bool Bool(GVariant* message, const char* name, bool fallback = false)
{
    gboolean value = fallback;
    if (!g_variant_lookup(message, name, "b", &value))
        return fallback;
    return value;
}

int Int(GVariant* message, const char* name, int fallback)
{
    gint32 value = fallback;
    if (!g_variant_lookup(message, name, "i", &value))
        return fallback;
    return value;
}

uint64_t Identifier(GVariant* message)
{
    guint64 value = 0;
    g_variant_lookup(message, "identifier", "t", &value);
    return value;
}

std::string HostOfOrigin(const std::string& origin)
{
    const auto scheme = origin.find("://");
    return scheme == std::string::npos ? std::string() : origin.substr(scheme + 3);
}

// Text from a page, made safe to show: no control characters, not too long.
std::string Shown(const std::string& text, size_t limit = 120)
{
    std::string shown;
    for (unsigned char c : text) {
        if (c >= 0x20 && c != 0x7f)
            shown += static_cast<char>(c);
    }
    if (shown.size() > limit) {
        size_t cut = limit;
        while (cut > 0 && (static_cast<unsigned char>(shown[cut]) & 0xc0) == 0x80)
            --cut;
        shown = shown.substr(0, cut) + "…";
    }
    return shown;
}

// An account as air/OS's prompt names it: "Name (user)", or the one there is.
std::string AccountLabel(const std::string& name, const std::string& displayName)
{
    if (displayName.empty() || displayName == name)
        return Shown(name.empty() ? std::string("(no name)") : name, 80);
    if (name.empty())
        return Shown(displayName, 80);
    return Shown(displayName, 60) + " (" + Shown(name, 60) + ")";
}

// What a security key is doing, as air/OS's prompt says it.
std::string SecurityKeyNote(const std::string& state, const std::string& statusField, const std::string& error, const std::string& site)
{
    const std::string status = state == "failed" && statusField == "pin_accepted" ? std::string() : statusField;
    if (status == "no_credentials")
        return "This security key has no passkey for " + Shown(site) + ". Try another one.";
    if (status == "pin_blocked")
        return "This security key is locked after too many wrong PINs. It must be reset before it can be used again.";
    if (status == "pin_auth_blocked")
        return "Too many wrong PINs. Remove the security key and insert it again to try again.";
    if (status == "key_store_full")
        return "This security key has no room for another passkey.";
    if (status == "pin_accepted")
        return "PIN accepted. Touch your security key.";
    if (state == "touch")
        return "Security key found. Touch it to continue.";
    if (state == "failed")
        return "The security key could not be used" + (error.empty() ? std::string(".") : " (" + Shown(error) + ").")
            + " Remove it and insert it again to try again.";
    return {};
}

// ---- The engine's keyring and fetcher -------------------------------------

gboolean StoreList(const char* keyring, GPtrArray* identifiers, GPtrArray* secondaries, GPtrArray* data, gpointer)
{
    std::vector<PasskeyRecord> records;
    if (!ListPasskeyRecords(keyring, records))
        return FALSE;
    for (auto& record : records) {
        g_ptr_array_add(identifiers, g_strdup(record.site.c_str()));
        g_ptr_array_add(secondaries, g_strdup(record.credential.c_str()));
        g_ptr_array_add(data, g_bytes_new(record.data.data(), record.data.size()));
        OPENSSL_cleanse(record.data.data(), record.data.size());
    }
    return TRUE;
}

gboolean StoreAdd(const char* keyring, const char* identifier, const char* secondary, GBytes* bytes, gpointer)
{
    gsize size = 0;
    auto* data = static_cast<const uint8_t*>(g_bytes_get_data(bytes, &size));
    PasskeyRecord record { identifier, secondary, std::vector<uint8_t>(data, data + size) };
    const bool added = AddPasskeyRecord(keyring, record);
    OPENSSL_cleanse(record.data.data(), record.data.size());
    return added;
}

gboolean StoreRemove(const char* keyring, const char* identifier, const char* secondary, gpointer)
{
    return RemovePasskeyRecord(keyring, identifier, secondary);
}

struct WellKnown {
    long status = 0;
    std::string mimeType, error;
    std::vector<uint8_t> body;
};

size_t WellKnownBody(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<std::vector<uint8_t>*>(context);
    const size_t length = size * count;
    // WebKit takes no more than 64 KiB of a .well-known resource.
    if (body.size() + length > 64 * 1024)
        return 0;
    body.insert(body.end(), data, data + length);
    return length;
}

// What a request may reach for the page: asked once the name is looked up and
// before anything is requested.
struct WellKnownPlace {
    const std::string& page;
    const std::string& url;
    bool proxied; // the address is the proxy's, which looks the name up
};

int CheckWellKnownPlace(void* data, char* connected, char*, int, int)
{
    const auto& place = *static_cast<const WellKnownPlace*>(data);
    return summit::MayFetchForPage(place.page, place.url, place.proxied || !connected ? "" : connected) ? CURL_PREREQFUNC_OK
                                                                                                    : CURL_PREREQFUNC_ABORT;
}

// One address of the way. Its redirect goes to next.
WellKnown FetchWellKnownStep(const std::string& page, const std::string& url, const std::string& userAgent, RequestRoute& route,
    long milliseconds, std::string& next)
{
    WellKnown response;
    // Not in the local network, unless the page is there itself. Through a
    // proxy only what the address itself says counts: looking the name up
    // here would tell the system's name server.
    if (!summit::MayFetchForPage(page, url, { })) {
        response.error = "the address is in the local network";
        return response;
    }
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> owned(curl_easy_init(), curl_easy_cleanup);
    CURL* handle = owned.get();
    if (!handle || !route.apply(handle, url)) {
        response.error = "could not start the request";
        return response;
    }
    WellKnownPlace place { page, url, route.throughProxy() };
    char errorBuffer[CURL_ERROR_SIZE] = { };
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    curl_easy_setopt(handle, CURLOPT_USERAGENT, userAgent.empty() ? summit::network::kBackgroundUserAgent : userAgent.c_str());
    curl_easy_setopt(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, milliseconds);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, errorBuffer);
    curl_easy_setopt(handle, CURLOPT_PREREQFUNCTION, CheckWellKnownPlace);
    curl_easy_setopt(handle, CURLOPT_PREREQDATA, &place);
    for (const char* bundle : { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/ca-bundle.pem",
             "/etc/ssl/cert.pem" }) {
        if (access(bundle, R_OK) == 0) {
            curl_easy_setopt(handle, CURLOPT_CAINFO, bundle);
            break;
        }
    }
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, WellKnownBody);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &response.body);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(curl_slist_append(nullptr, "Accept: application/json"), curl_slist_free_all);
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers.get());
    const CURLcode code = curl_easy_perform(handle);
    if (code != CURLE_OK) {
        response.error = *errorBuffer ? errorBuffer : curl_easy_strerror(code);
        response.body.clear();
        return response;
    }
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &response.status);
    char* text = nullptr;
    if (response.status >= 300 && response.status < 400 && curl_easy_getinfo(handle, CURLINFO_REDIRECT_URL, &text) == CURLE_OK && text)
        next = text;
    text = nullptr;
    if (curl_easy_getinfo(handle, CURLINFO_CONTENT_TYPE, &text) == CURLE_OK && text) {
        std::string mimeType(text);
        mimeType = mimeType.substr(0, mimeType.find(';'));
        while (!mimeType.empty() && (mimeType.back() == ' ' || mimeType.back() == '\t'))
            mimeType.pop_back();
        response.mimeType = std::move(mimeType);
    }
    return response;
}

// By the proxy and the name lookup of the page's own session, and not at all
// when they fail. WebAuthn (Level 3, 5.11) wants redirects followed, https
// only: each one is a request of its own here, since another address can have
// another proxy. No cookies, credentials or referrer; 10 seconds in all.
WellKnown FetchWellKnown(const std::string& page, std::string url, const std::string& userAgent, RequestRoute route)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    WellKnown response;
    for (int redirects = 0; redirects <= 5; ++redirects) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now()).count();
        if (left <= 0) {
            response = { };
            response.error = "no answer in time";
            return response;
        }
        std::string next;
        response = FetchWellKnownStep(page, url, userAgent, route, static_cast<long>(left), next);
        if (next.empty())
            return response;
        url = std::move(next);
    }
    response = { };
    response.error = "too many redirects";
    return response;
}

Tab* TabOfView(Browser& browser, WebKitWebView* view)
{
    for (auto& window : browser.windows()) {
        for (auto& tab : window->tabs()) {
            if (tab->view() == view)
                return tab.get();
        }
    }
    return nullptr;
}

void Fetch(WebKitWebView* view, const char* url, const char* userAgent, guint64 token, gpointer data)
{
    auto& browser = *static_cast<Browser*>(data);
    Tab* tab = TabOfView(browser, view);
    // Never from a Tor window: the page would choose a host for it to contact.
    if (!tab || tab->isTor()) {
        webkit_summit_passkeys_fetched(token, 0, nullptr, nullptr, tab ? "not from a Tor window" : "no window");
        return;
    }
    const char* page = webkit_web_view_get_uri(view);
    std::thread([page = std::string(page ? page : ""), url = std::string(url), userAgent = std::string(userAgent ? userAgent : ""),
                    route = browser.requestRoute(browser.session(*tab)), token] {
        auto response = FetchWellKnown(page, url, userAgent, route);
        RunOnMain([token, response = std::move(response)] {
            GBytes* body = g_bytes_new(response.body.data(), response.body.size());
            webkit_summit_passkeys_fetched(token, response.status, response.mimeType.c_str(), body,
                response.error.empty() ? nullptr : response.error.c_str());
            g_bytes_unref(body);
        });
    }).detach();
}

} // namespace

Passkeys::Passkeys(Browser& browser)
    : fBrowser(browser)
{
}

Passkeys::~Passkeys()
{
    webkit_summit_passkeys_set_store(nullptr, nullptr);
    webkit_summit_passkeys_set_fetcher(nullptr, nullptr);
}

std::string Passkeys::keyring()
{
    const char* suffix = std::getenv("SUMMIT_KEYRING_SUFFIX");
    return std::string("Summit passkeys") + (suffix ? suffix : "");
}

void Passkeys::install()
{
    static const WebKitSummitPasskeyStore store { StoreList, StoreAdd, StoreRemove };
    webkit_summit_passkeys_set_store(&store, nullptr);
    webkit_summit_passkeys_set_fetcher(Fetch, &fBrowser);
    // A finger the system's reader knows verifies the user (as air/OS's
    // fingerprint_server): pages then see a user-verifying authenticator.
    const char* fingerprint = std::getenv("SUMMIT_PASSKEY_FINGERPRINT");
    if (!fingerprint || strcmp(fingerprint, "0")) {
        Fingerprint::shared().refresh([](bool available) {
            g_message("Summit: passkeys %s", available ? "confirmed with a finger (fprintd knows one)" : "confirmed with a button (no fingerprint reader with a finger)");
            webkit_summit_passkeys_set_verifies_users(available);
        });
    }
}

bool Passkeys::fingerprintConfirms()
{
    return Fingerprint::shared().confirms();
}

void Passkeys::pageCreated(Tab& tab)
{
    WebKitWebView* view = tab.view();
    if (!view)
        return;
    webkit_summit_web_view_set_passkey_handler(view, handler, this, nullptr);
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager || g_object_get_data(G_OBJECT(manager), kWorld))
        return;
    g_object_set_data(G_OBJECT(manager), kWorld, GINT_TO_POINTER(1));
    if (!webkit_user_content_manager_register_script_message_handler_with_reply(manager, kHandler, kWorld))
        return;
    g_signal_connect(manager, "script-message-with-reply-received::summitPasskeys", G_CALLBACK(fieldMessage), this);
    // It starts with the person (#614), as on air/OS.
    const std::string source = summit::WhenUserStarts({ summit::kPasskeyFieldScript });
    auto* script = webkit_user_script_new_for_world(source.c_str(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_END, kWorld, nullptr, nullptr);
    if (summit::testing::PageScriptEnabled("passkeys"))
        webkit_user_content_manager_add_script(manager, script);
    webkit_user_script_unref(script);
}

void Passkeys::handler(WebKitWebView* view, const char* kind, GVariant* message, gpointer data)
{
    auto* self = static_cast<Passkeys*>(data);
    Tab* tab = TabOfView(self->fBrowser, view);
    const std::string what = kind ? kind : "";
    if (what == "request") {
        const uint64_t identifier = Identifier(message);
        if (!identifier)
            return;
        if (!String(message, "security_key_state").empty()) {
            self->securityKeyChanged(message);
            return;
        }
        if (Bool(message, "withdrawn")) {
            self->withdrawn(identifier, message);
            return;
        }
        if (!tab) {
            webkit_summit_passkey_answer(identifier, -1, FALSE);
            return;
        }
        self->requested(*tab, message);
    } else if (what == "changed" && tab)
        self->changed(*tab, message);
    else if (what == "unhandled" && tab)
        self->unhandled(*tab, Bool(message, "create"));
}

void Passkeys::requested(Tab& tab, GVariant* message)
{
    Request request;
    request.identifier = Identifier(message);
    request.tab = tab.id();
    request.create = Bool(message, "create");
    request.conditional = Bool(message, "conditional");
    request.securityKey = Bool(message, "security_key");
    request.platform = Bool(message, "platform", true);
    request.site = String(message, "rp_id");
    request.origin = String(message, "origin");
    request.topOrigin = String(message, "top_origin");
    const bool unrecorded = tab.unrecorded();
    auto logged = [&](const std::string& address) { return unrecorded ? std::string("(a private window's page)") : address; };
    if (request.create) {
        request.userName = String(message, "user_name");
        request.displayName = String(message, "user_display_name");
        request.exists = Bool(message, "exists");
        request.replaces = Bool(message, "replaces");
    } else {
        auto names = Strings(message, "account_name");
        auto displayNames = Strings(message, "account_display_name");
        for (size_t i = 0; i < names.size(); ++i)
            request.accounts.push_back({ names[i], i < displayNames.size() ? displayNames[i] : std::string() });
    }
    // A passkey without a prompt, right after a sign-in with a saved
    // password for the same account; otherwise declined quietly.
    if (request.create && request.conditional) {
        const bool allowed = !unrecorded && !request.exists && !request.userName.empty()
            && takePasswordSignIn(request.site, request.origin, request.userName);
        g_message("Summit: %s asks to add a passkey for %s without a prompt (request %llu): %s", logged(request.origin).c_str(),
            logged(request.site).c_str(), static_cast<unsigned long long>(request.identifier),
            allowed ? "made, after a password sign-in" : "declined, no recent password sign-in");
        webkit_summit_passkey_answer(request.identifier, allowed ? 0 : -1, FALSE);
        return;
    }
    // Offered in the sign-in field's AutoFill list, not a prompt; the page
    // waits until one is chosen there.
    if (request.conditional) {
        g_message("Summit: %s offers %zu passkey%s for %s in its sign-in field (request %llu)", logged(request.origin).c_str(),
            request.accounts.size(), request.accounts.size() == 1 ? "" : "s", logged(request.site).c_str(),
            static_cast<unsigned long long>(request.identifier));
        fConditional.push_back({ request.identifier, request.tab, request.site, request.accounts });
        return;
    }
    g_message("Summit: %s asks %s a passkey for %s (request %llu)", logged(request.origin).c_str(), request.create ? "to create" : "for",
        logged(request.site).c_str(), static_cast<unsigned long long>(request.identifier));
    if (request.platform && fingerprintConfirms() && !(request.create && request.exists) && (request.create || !request.accounts.empty()))
        request.fingerprint = "waiting";
    fRequests.push_back(std::move(request));
    show(tab.window());
}

void Passkeys::securityKeyChanged(GVariant* message)
{
    const uint64_t identifier = Identifier(message);
    Request* request = find(identifier);
    if (!request)
        return;
    const std::string state = String(message, "security_key_state"), status = String(message, "status"), error = String(message, "error");
    g_message("Summit: security key for passkey request %llu: %s%s%s%s%s", static_cast<unsigned long long>(identifier), state.c_str(),
        status.empty() ? "" : ", ", status.c_str(), error.empty() ? "" : ": ", error.c_str());
    const std::string shownState = request->keyState;
    std::string nextState = shownState;
    if (state == "pin" || state == "new_pin" || state == "account") {
        nextState = state;
        request->keyRetries = Int(message, "retries", -1);
        request->keyWrongPin = status == "pin_invalid";
        request->keyMinLength = Int(message, "min_length", 4);
        request->keyPinProblem = status == "pin_too_short" ? "The key refused that PIN as too short."
            : status == "pin_too_long" ? "The key refused that PIN as too long." : "";
        request->keyAccounts.clear();
        auto names = Strings(message, "account_name");
        auto displayNames = Strings(message, "account_display_name");
        for (size_t i = 0; i < names.size(); ++i)
            request->keyAccounts.push_back({ names[i], i < displayNames.size() ? displayNames[i] : std::string() });
        request->keyNote.clear();
    } else {
        // A wrong PIN is said in the PIN prompt the key asks for next.
        if (status == "pin_invalid" || status == "pin_too_short" || status == "pin_too_long")
            return;
        const std::string note = SecurityKeyNote(state, status, error, request->site);
        if (note.empty())
            return;
        request->keyNote = note;
        // A key that failed or locked up asks nothing more: back to the
        // first prompt.
        if (state == "failed" || status == "pin_blocked" || status == "pin_auth_blocked")
            nextState.clear();
    }
    request->keyState = nextState;
    Window* window = windowOf(request->tab);
    auto shown = std::find_if(fShown.begin(), fShown.end(), [&](auto& entry) { return entry.second == identifier; });
    if (!window || shown == fShown.end() || !window->delegate())
        return;
    if (nextState == shownState)
        window->delegate()->passkeyNoteChanged(identifier, request->keyNote);
    else
        window->delegate()->showPasskeyPrompt(fields(*request));
}

void Passkeys::withdrawn(uint64_t identifier, GVariant* message)
{
    const bool byKey = Bool(message, "security_key");
    const std::string error = String(message, "error");
    g_message("Summit: passkey request %llu withdrawn%s%s%s", static_cast<unsigned long long>(identifier),
        byKey ? ", answered by a security key" : "", error.empty() ? "" : ": ", error.c_str());
    uint64_t tabId = 0;
    if (Request* request = find(identifier)) {
        tabId = request->tab;
        // A key that refused the request (it already holds a passkey the
        // site excludes, for instance): the page got an error; say why.
        if (byKey && !error.empty()) {
            if (Window* window = windowOf(tabId); window && window->delegate())
                window->delegate()->notice("The security key could not be used for " + Shown(request->site) + ": " + Shown(error, 160));
        }
    }
    stopFinger(identifier);
    std::erase_if(fRequests, [&](const Request& request) { return request.identifier == identifier; });
    std::erase_if(fConditional, [&](const Conditional& conditional) {
        if (conditional.identifier != identifier)
            return false;
        fBrowser.autoFill().withdrawPasskeys(conditional.tab);
        return true;
    });
    auto shown = std::find_if(fShown.begin(), fShown.end(), [&](auto& entry) { return entry.second == identifier; });
    if (shown != fShown.end()) {
        Window* window = shown->first;
        fShown.erase(shown);
        if (window->delegate())
            window->delegate()->closePasskeyPrompt(identifier);
        show(*window);
    }
}

void Passkeys::changed(Tab& tab, GVariant* message)
{
    const std::string site = String(message, "rp_id");
    std::vector<std::string> parts;
    auto count = [&](const char* field, const char* verb) {
        const int number = Int(message, field, 0);
        if (number > 0)
            parts.push_back(std::string(verb) + " " + std::to_string(number) + (number == 1 ? " passkey" : " passkeys"));
    };
    // Hidden: the site no longer accepts them; they come back if it lists
    // them again.
    count("removed", "removed");
    count("hidden", "hid");
    count("restored", "showed again");
    count("renamed", "renamed the account of");
    if (parts.empty())
        return;
    std::string notice = "The site " + Shown(site);
    for (size_t i = 0; i < parts.size(); ++i)
        notice += (i ? ", " : " ") + parts[i];
    notice += " (Preferences › Privacy › Passwords).";
    if (!tab.unrecorded())
        g_message("Summit: %s", notice.c_str());
    if (auto* delegate = tab.window().delegate(); delegate && tab.window().selected() == &tab)
        delegate->notice(notice);
}

void Passkeys::unhandled(Tab& tab, bool create)
{
    if (tab.window().selected() != &tab || !tab.window().delegate())
        return;
    std::string notice = create ? "This page tried to create a passkey, but neither Summit nor a password manager could."
                                : "This page asked for a passkey, but neither Summit nor a password manager answered.";
    notice += " An extension such as 1Password provides its own passkeys";
    notice += tab.window().isPrivate() ? ", and must be allowed in private windows (Extensions)." : ".";
    tab.window().delegate()->notice(notice);
}

gboolean Passkeys::fieldMessage(WebKitUserContentManager* manager, JSCValue* value, WebKitScriptMessageReply* reply, gpointer data)
{
    auto* self = static_cast<Passkeys*>(data);
    g_autofree char* text = jsc_value_is_string(value) ? jsc_value_to_string(value) : nullptr;
    JSCValue* empty = jsc_value_new_string(jsc_value_get_context(value), "");
    webkit_script_message_reply_return_value(reply, empty);
    g_object_unref(empty);
    const auto body = nlohmann::json::parse(text ? text : "", nullptr, false);
    if (!body.is_object())
        return TRUE;
    // The shown tab of the manager's pages (a page opened by another shares
    // its opener's manager).
    Tab* tab = nullptr;
    for (auto& window : self->fBrowser.windows()) {
        Tab* selected = window->selected();
        if (selected && selected->view() && webkit_web_view_get_user_content_manager(selected->view()) == manager)
            tab = selected;
    }
    if (!tab)
        return TRUE;
    const std::string type = body.value("type", "");
    if (type == "leave")
        self->fBrowser.autoFill().withdrawPasskeys(tab->id());
    else if (type == "field") {
        auto number = [&](const char* key) { return body.contains(key) && body[key].is_number() ? body[key].get<double>() : 0.0; };
        self->fieldEntered(*tab, number("left"), number("top"), number("right"), number("bottom"));
    }
    return TRUE;
}

// The user went into a sign-in field marked for passkeys (autocomplete
// "webauthn") on a page whose conditional get() waits: its passkeys open in
// the AutoFill list under the field. The page only says where the field is;
// the choice is made in the list, which a page cannot reach.
void Passkeys::fieldEntered(Tab& tab, double left, double top, double right, double bottom)
{
    if (right <= left || bottom <= top)
        return;
    // Not while the window's passkey prompt asks.
    if (std::any_of(fShown.begin(), fShown.end(), [&](auto& entry) { return entry.first == &tab.window(); }))
        return;
    auto found = std::find_if(fConditional.rbegin(), fConditional.rend(), [&](const Conditional& conditional) {
        return conditional.tab == tab.id() && !conditional.accounts.empty();
    });
    if (found == fConditional.rend())
        return;
    std::vector<summit::autofill::Entry> rows;
    for (auto& account : found->accounts)
        rows.push_back({ AccountLabel(account.name, account.displayName), "Passkey saved in Summit", account.name, { } });
    const uint64_t identifier = found->identifier, tabId = tab.id();
    fBrowser.autoFill().offerPasskeys(tab, left, top, right, bottom, std::move(rows), [this, identifier, tabId](size_t account) {
        auto conditional = std::find_if(fConditional.begin(), fConditional.end(), [&](const Conditional& entry) {
            return entry.identifier == identifier && entry.tab == tabId;
        });
        if (conditional == fConditional.end())
            return;
        g_message("Summit: passkey %zu chosen in the sign-in field (request %llu)", account, static_cast<unsigned long long>(identifier));
        if (fingerprintConfirms()) {
            // The finger confirms it; the page waits on meanwhile.
            verifyConditional(identifier, tabId, account);
            return;
        }
        fConditional.erase(conditional);
        webkit_summit_passkey_answer(identifier, static_cast<gint>(account), FALSE);
    });
}

PasskeyPromptFields Passkeys::fields(const Request& request) const
{
    using Kind = PasskeyPromptFields::Kind;
    PasskeyPromptFields fields;
    fields.identifier = request.identifier;
    const std::string site = Shown(request.site);
    if (request.create)
        fields.kind = !request.platform ? Kind::SecurityKey : request.exists ? Kind::AlreadySaved : Kind::Create;
    else
        fields.kind = !request.accounts.empty() ? Kind::SignIn : request.securityKey ? Kind::SecurityKey : Kind::NoPasskey;
    std::vector<Account> accounts = request.accounts;
    if (request.keyState == "pin")
        fields.kind = Kind::SecurityKeyPin;
    else if (request.keyState == "new_pin")
        fields.kind = Kind::SecurityKeyNewPin;
    else if (request.keyState == "account") {
        fields.kind = Kind::SecurityKeyAccount;
        accounts = request.keyAccounts;
    } else if (request.keyState == "sent")
        fields.kind = Kind::SecurityKey;
    Tab* tab = tabOf(request.tab);
    const bool privateWindow = tab && tab->unrecorded();
    std::string explanation;
    fields.cancel = "Cancel";
    switch (fields.kind) {
    case Kind::Create:
        fields.heading = "Create a passkey for " + site + "?";
        explanation = "Summit keeps the passkey in your keyring and signs in to " + site + " with it, after asking you each time.";
        if (auto* service = fBrowser.syncService(); service && service->GetStatus().BacksUpPasskeys())
            explanation += " Summit Sync will back it up to your encrypted vault.";
        if (request.replaces)
            explanation += " It replaces the passkey saved for this account.";
        if (privateWindow)
            explanation += " The passkey stays after this private window closes.";
        fields.confirm = "Create";
        break;
    case Kind::AlreadySaved:
        fields.heading = "A passkey for " + site + " is already saved";
        explanation = "Summit already keeps a passkey for this account. Sign in with it instead.";
        fields.confirm = "OK";
        fields.cancel.clear();
        break;
    case Kind::SignIn:
        fields.heading = "Sign in to " + site + " with a passkey?";
        fields.confirm = "Sign In";
        break;
    case Kind::NoPasskey:
        fields.heading = "No passkey for " + site;
        explanation = "Summit keeps no passkey this site accepts. A password manager extension may have one, "
            "or the site may offer another way to sign in.";
        fields.confirm = "OK";
        fields.cancel.clear();
        break;
    case Kind::SecurityKey:
        fields.heading = "Use your security key";
        explanation = request.create ? "Insert your security key and touch it to create a passkey for " + site + " on it."
                                     : "Insert your security key and touch it to sign in to " + site + ".";
        break;
    case Kind::SecurityKeyPin:
        fields.heading = "Enter your security key's PIN";
        fields.confirm = "Continue";
        fields.pinFields = 1;
        break;
    case Kind::SecurityKeyNewPin:
        fields.heading = "Set a PIN for your security key";
        explanation = "The site asks for a PIN, and this security key has none yet. Choose one of at least "
            + std::to_string(std::max(1, request.keyMinLength)) + " characters.";
        fields.confirm = "Set PIN";
        fields.pinFields = 2;
        fields.minimumPinLength = std::max(1, request.keyMinLength);
        break;
    case Kind::SecurityKeyAccount:
        fields.heading = "Sign in to " + site + " with your security key";
        explanation = "The security key keeps more than one passkey for this site. Choose the account.";
        fields.confirm = "Sign In";
        break;
    }
    if (!explanation.empty())
        fields.lines.push_back(explanation);
    // The page that asks, when it is not the site itself (a subdomain), and
    // the page a frame of another site is in.
    const std::string pageHost = HostOfOrigin(request.origin), topHost = HostOfOrigin(request.topOrigin);
    if (!topHost.empty())
        fields.lines.push_back("Asked by " + Shown(pageHost.empty() ? request.site : pageHost) + ", in a frame of " + Shown(topHost));
    else if (!pageHost.empty() && pageHost != request.site)
        fields.lines.push_back("Asked by " + Shown(pageHost));
    if (fields.kind == Kind::Create || (fields.kind == Kind::SecurityKey && request.create))
        fields.lines.push_back("Account: " + AccountLabel(request.userName, request.displayName));
    if (fields.kind == Kind::SignIn || fields.kind == Kind::SecurityKeyAccount) {
        for (auto& account : accounts)
            fields.accounts.push_back(AccountLabel(account.name, account.displayName));
        if (fields.accounts.size() == 1) {
            fields.lines.push_back("Account: " + fields.accounts[0]);
            fields.accounts.clear();
        }
    }
    if (fields.kind == Kind::SecurityKeyPin) {
        std::string problem = request.keyWrongPin ? "Wrong PIN." : "";
        // The key locks itself after its last try: say how many are left
        // once it matters.
        if (request.keyRetries >= 0 && (request.keyWrongPin || request.keyRetries <= 3))
            problem += std::string(problem.empty() ? "" : " ") + std::to_string(request.keyRetries)
                + (request.keyRetries == 1 ? " try left before the key locks." : " tries left before the key locks.");
        fields.problem = problem;
    } else if (fields.kind == Kind::SecurityKeyNewPin)
        fields.problem = request.keyPinProblem;
    // Create and sign-in prompts: a security key may answer instead.
    if (request.securityKey && (fields.kind == Kind::Create || fields.kind == Kind::SignIn || fields.kind == Kind::AlreadySaved))
        fields.lines.push_back(fields.kind == Kind::SignIn ? "Or sign in with a security key: insert it and touch it."
                                                           : "Or create the passkey on a security key: insert it and touch it.");
    fields.note = request.keyNote;
    // A finger confirms: the glyph and what to do, no button while the reader
    // waits (Try Again once it gave up); the button again when it failed.
    if (fields.kind == Kind::Create || fields.kind == Kind::SignIn) {
        const std::string what = fields.kind == Kind::Create ? "to create the passkey" : "to sign in";
        if (request.fingerprint == "waiting" || request.fingerprint == "gave-up") {
            fields.fingerprint = true;
            if (request.fingerprint == "waiting") {
                fields.lines.insert(fields.lines.begin(), "Touch the fingerprint reader " + what + ".");
                fields.confirm.clear();
            } else {
                fields.confirm = "Try Again";
                fields.problem = "The fingerprint reader did not recognize a finger. Try Again, then touch it "
                    + what + ".";
            }
        } else if (request.fingerprint == "failed")
            fields.problem = "The fingerprint reader cannot be used: confirm with the button.";
    }
    return fields;
}

void Passkeys::show(Window& window)
{
    if (std::any_of(fShown.begin(), fShown.end(), [&](auto& entry) { return entry.first == &window; }))
        return;
    Tab* selected = window.selected();
    if (!selected || !window.delegate())
        return;
    auto found = std::find_if(fRequests.begin(), fRequests.end(), [&](const Request& request) { return request.tab == selected->id(); });
    if (found == fRequests.end())
        return;
    // Its passkeys in the AutoFill list go: the prompt asks now.
    fBrowser.autoFill().withdrawPasskeys(selected->id());
    fShown.emplace_back(&window, found->identifier);
    window.delegate()->showPasskeyPrompt(fields(*found));
    if (found->fingerprint == "waiting")
        verifyFinger(found->identifier);
}

void Passkeys::tabSelected(Window& window)
{
    show(window);
}

void Passkeys::confirm(uint64_t identifier, int account)
{
    Request* request = find(identifier);
    if (!request)
        return;
    // Where a finger confirms, the button only asks the reader again (Try
    // Again); a scripted confirm while it waits does nothing.
    if (request->fingerprint == "gave-up") {
        request->fingerprint = "waiting";
        request->keyNote.clear();
        reshow(identifier);
        verifyFinger(identifier);
        return;
    }
    if (request->fingerprint == "waiting") {
        reshow(identifier);
        return;
    }
    answer(identifier, account, false);
}

void Passkeys::answer(uint64_t identifier, int account, bool verified)
{
    Request* request = find(identifier);
    if (!request)
        return;
    stopFinger(identifier);
    const uint64_t tab = request->tab;
    g_message("Summit: passkey request %llu confirmed%s", static_cast<unsigned long long>(identifier), verified ? " with a finger" : "");
    std::erase_if(fRequests, [&](const Request& candidate) { return candidate.identifier == identifier; });
    webkit_summit_passkey_answer(identifier, std::max(0, account), verified);
    std::erase_if(fShown, [&](auto& entry) { return entry.second == identifier; });
    if (Window* window = windowOf(tab)) {
        if (window->delegate())
            window->delegate()->closePasskeyPrompt(identifier);
        show(*window);
    }
}

void Passkeys::decline(uint64_t identifier)
{
    Request* request = find(identifier);
    if (!request)
        return;
    stopFinger(identifier);
    const uint64_t tab = request->tab;
    g_message("Summit: passkey request %llu declined", static_cast<unsigned long long>(identifier));
    std::erase_if(fRequests, [&](const Request& candidate) { return candidate.identifier == identifier; });
    webkit_summit_passkey_answer(identifier, -1, FALSE);
    std::erase_if(fShown, [&](auto& entry) { return entry.second == identifier; });
    if (Window* window = windowOf(tab)) {
        if (window->delegate())
            window->delegate()->closePasskeyPrompt(identifier);
        show(*window);
    }
}

std::string Passkeys::answerPin(uint64_t identifier, const std::string& pin, const std::string& again)
{
    Request* request = find(identifier);
    if (!request)
        return {};
    const bool newPin = request->keyState == "new_pin";
    if (pin.empty())
        return "Enter the PIN.";
    if (newPin && pin != again)
        return "The two PINs differ.";
    // Characters, not bytes, as CTAP2 counts a PIN's length.
    const auto length = g_utf8_strlen(pin.c_str(), -1);
    if (newPin && length < std::max(1, request->keyMinLength))
        return "The PIN is too short: at least " + std::to_string(std::max(1, request->keyMinLength)) + " characters.";
    g_message("Summit: security key PIN given for passkey request %llu", static_cast<unsigned long long>(identifier));
    request->keyState = "sent";
    request->keyNote = "Checking the PIN…";
    webkit_summit_passkey_answer_security_key(identifier, pin.c_str(), -1);
    if (Window* window = windowOf(request->tab); window && window->delegate())
        window->delegate()->showPasskeyPrompt(fields(*request));
    return {};
}

void Passkeys::chooseKeyAccount(uint64_t identifier, int account)
{
    Request* request = find(identifier);
    if (!request)
        return;
    g_message("Summit: security key account %d chosen for passkey request %llu", account, static_cast<unsigned long long>(identifier));
    request->keyState = "sent";
    request->keyNote = "Signing in with the security key…";
    webkit_summit_passkey_answer_security_key(identifier, nullptr, account);
    if (Window* window = windowOf(request->tab); window && window->delegate())
        window->delegate()->showPasskeyPrompt(fields(*request));
}

void Passkeys::pageDestroying(Tab& tab)
{
    const uint64_t tabId = tab.id();
    std::vector<uint64_t> identifiers;
    for (auto& request : fRequests) {
        if (request.tab == tabId)
            identifiers.push_back(request.identifier);
    }
    for (auto& conditional : fConditional) {
        if (conditional.tab == tabId)
            identifiers.push_back(conditional.identifier);
    }
    std::erase_if(fRequests, [&](const Request& request) { return request.tab == tabId; });
    std::erase_if(fConditional, [&](const Conditional& conditional) { return conditional.tab == tabId; });
    fBrowser.autoFill().withdrawPasskeys(tabId);
    for (uint64_t identifier : identifiers) {
        stopFinger(identifier);
        webkit_summit_passkey_answer(identifier, -1, FALSE);
        auto shown = std::find_if(fShown.begin(), fShown.end(), [&](auto& entry) { return entry.second == identifier; });
        if (shown == fShown.end())
            continue;
        Window* window = shown->first;
        fShown.erase(shown);
        if (window->delegate())
            window->delegate()->closePasskeyPrompt(identifier);
    }
}

// Shows the request's prompt again with its fields as they are now.
void Passkeys::reshow(uint64_t identifier)
{
    Request* request = find(identifier);
    if (!request)
        return;
    for (auto& [window, shown] : fShown) {
        if (shown == identifier && window->delegate())
            window->delegate()->showPasskeyPrompt(fields(*request));
    }
}

void Passkeys::stopFinger(uint64_t identifier)
{
    if (fVerifying != identifier || !identifier)
        return;
    fVerifying = 0;
    Fingerprint::shared().stop();
}

// The reader waits for a finger for the prompt's request: a known one
// confirms it with the account chosen in the prompt (user verified).
void Passkeys::verifyFinger(uint64_t identifier)
{
    fVerifying = identifier;
    Fingerprint::shared().verify([this, identifier](Fingerprint::Event event, int triesLeft) {
        Request* request = find(identifier);
        if (!request)
            return;
        auto setNote = [&](const std::string& note) {
            request->keyNote = note;
            for (auto& [window, shown] : fShown) {
                if (shown == identifier && window->delegate())
                    window->delegate()->passkeyNoteChanged(identifier, note);
            }
        };
        switch (event) {
        case Fingerprint::Event::Match: {
            fVerifying = 0;
            int account = 0;
            if (Window* window = windowOf(request->tab); window && window->delegate())
                account = window->delegate()->passkeyPromptAccount(identifier);
            answer(identifier, account, true);
            return;
        }
        case Fingerprint::Event::NoMatch:
            setNote(std::string("Not recognized. Try again.")
                + (triesLeft <= 2 ? " " + std::to_string(triesLeft) + (triesLeft == 1 ? " try left." : " tries left.") : ""));
            return;
        case Fingerprint::Event::Retry:
            setNote("Lift your finger, then touch the reader again.");
            return;
        case Fingerprint::Event::GaveUp:
            fVerifying = 0;
            request->fingerprint = "gave-up";
            request->keyNote.clear();
            reshow(identifier);
            return;
        case Fingerprint::Event::Failed:
            fVerifying = 0;
            request->fingerprint = "failed";
            request->keyNote.clear();
            reshow(identifier);
            return;
        }
    });
}

// A passkey chosen in a sign-in field's AutoFill list: the reader waits for a
// finger for two minutes, the page meanwhile; without one, the passkey can
// be chosen again.
void Passkeys::verifyConditional(uint64_t identifier, uint64_t tabId, size_t account)
{
    auto notice = [this, tabId](const std::string& text) {
        if (Window* window = windowOf(tabId); window && window->delegate())
            window->delegate()->notice(text);
    };
    auto found = std::find_if(fConditional.begin(), fConditional.end(), [&](const Conditional& entry) { return entry.identifier == identifier; });
    if (found == fConditional.end())
        return;
    notice("Touch the fingerprint reader to sign in to " + Shown(found->site) + " with the passkey.");
    fVerifying = identifier;
    Fingerprint::shared().verify([this, identifier, account, notice](Fingerprint::Event event, int) {
        if (event == Fingerprint::Event::NoMatch || event == Fingerprint::Event::Retry)
            return;
        fVerifying = 0;
        auto conditional = std::find_if(fConditional.begin(), fConditional.end(), [&](const Conditional& entry) { return entry.identifier == identifier; });
        if (conditional == fConditional.end())
            return;
        if (event != Fingerprint::Event::Match) {
            notice("The fingerprint reader did not confirm the passkey, so it was not used.");
            return;
        }
        fConditional.erase(conditional);
        g_message("Summit: passkey %zu confirmed with a finger (request %llu)", account, static_cast<unsigned long long>(identifier));
        webkit_summit_passkey_answer(identifier, static_cast<gint>(account), TRUE);
    }, 120);
}

void Passkeys::notePasswordSignIn(const std::string& origin, const std::string& user)
{
    const int64_t now = g_get_monotonic_time();
    std::erase_if(fSignIns, [&](const SignIn& signIn) {
        return now - signIn.when > kSignInWindow || (signIn.origin == origin && signIn.user == user);
    });
    fSignIns.push_back({ origin, user, now });
    if (fSignIns.size() > 32)
        fSignIns.erase(fSignIns.begin());
}

bool Passkeys::takePasswordSignIn(const std::string& rpID, const std::string& origin, const std::string& user)
{
    auto lower = [](std::string text) {
        for (auto& character : text)
            character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        return text;
    };
    const int64_t now = g_get_monotonic_time();
    const std::string site = lower(rpID), account = lower(user);
    auto found = std::find_if(fSignIns.begin(), fSignIns.end(), [&](const SignIn& signIn) {
        if (now - signIn.when > kSignInWindow || lower(signIn.user) != account)
            return false;
        std::string host = lower(HostOfOrigin(signIn.origin));
        if (const auto port = host.rfind(':'); port != std::string::npos && host.find(']') == std::string::npos)
            host.erase(port);
        return host == site || host.ends_with("." + site) || signIn.origin == origin;
    });
    if (found == fSignIns.end())
        return false;
    fSignIns.erase(found);
    return true;
}

auto Passkeys::find(uint64_t identifier) -> Request*
{
    auto found = std::find_if(fRequests.begin(), fRequests.end(), [&](const Request& request) { return request.identifier == identifier; });
    return found == fRequests.end() ? nullptr : &*found;
}

Window* Passkeys::windowOf(uint64_t tab) const
{
    for (auto& window : fBrowser.windows()) {
        if (window->find(tab))
            return window.get();
    }
    return nullptr;
}

Tab* Passkeys::tabOf(uint64_t tab) const
{
    for (auto& window : fBrowser.windows()) {
        if (Tab* found = window->find(tab))
            return found;
    }
    return nullptr;
}

void Passkeys::list(std::function<void(std::vector<Saved>, bool available)> answer)
{
    std::thread([answer = std::move(answer)]() mutable {
        std::vector<PasskeyRecord> records;
        const bool available = ListPasskeyRecords(keyring(), records);
        std::vector<Saved> saved;
        for (auto& record : records) {
            GBytes* bytes = g_bytes_new(record.data.data(), record.data.size());
            GVariant* variant = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
            if (g_variant_is_normal_form(variant)) {
                Saved entry { record.site, record.credential, String(variant, "user_name"), String(variant, "display_name"), 0 };
                gint64 created = 0;
                if (g_variant_lookup(variant, "created", "x", &created))
                    entry.created = created;
                saved.push_back(std::move(entry));
            }
            g_variant_unref(variant);
            g_bytes_unref(bytes);
            OPENSSL_cleanse(record.data.data(), record.data.size());
        }
        std::sort(saved.begin(), saved.end(), [](const Saved& a, const Saved& b) {
            return a.site != b.site ? a.site < b.site : a.user < b.user;
        });
        RunOnMain([answer = std::move(answer), saved = std::move(saved), available]() mutable {
            answer(std::move(saved), available);
        });
    }).detach();
}

void Passkeys::remove(const std::string& site, const std::string& credential, std::function<void(bool removed)> done)
{
    std::thread([site, credential, done = std::move(done)]() mutable {
        const bool removed = RemovePasskeyRecord(keyring(), site, credential);
        RunOnMain([done = std::move(done), removed] { done(removed); });
    }).detach();
}

} // namespace summit::desktop
