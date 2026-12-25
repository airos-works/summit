#include "common/ImportJob.h"

#include "common/Browser.h"
#include "common/Secrets.h"
#include "core/BookmarkIO.h"

#include <libsoup/soup.h>

#include <algorithm>
#include <set>
#include <thread>
#include <tuple>

namespace summit::desktop {
namespace {

// The key a Chromium browser keeps in KWallet. The wallet asks the person
// itself, so the calls wait as long as that takes.
void WalletKeys(const std::string& product, std::vector<std::string>& keys)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus)
        return;
    for (const char* version : { "6", "5" }) {
        const std::string name = std::string("org.kde.kwalletd") + version, path = std::string("/modules/kwalletd") + version;
        auto call = [&](const char* method, GVariant* arguments, const char* type) {
            return g_dbus_connection_call_sync(bus, name.c_str(), path.c_str(), "org.kde.KWallet", method, arguments, G_VARIANT_TYPE(type),
                G_DBUS_CALL_FLAGS_NONE, G_MAXINT, nullptr, nullptr);
        };
        g_autoptr(GVariant) wallet = call("networkWallet", nullptr, "(s)");
        if (!wallet)
            continue;
        const char* walletName = nullptr;
        g_variant_get(wallet, "(&s)", &walletName);
        g_autoptr(GVariant) opened = call("open", g_variant_new("(sxs)", walletName, gint64(0), "Summit"), "(i)");
        if (!opened)
            continue;
        gint32 handle = -1;
        g_variant_get(opened, "(i)", &handle);
        if (handle < 0)
            return; // refused
        const std::string folder = product + " Keys", entry = product + " Safe Storage";
        g_autoptr(GVariant) read = call("readPassword", g_variant_new("(isss)", handle, folder.c_str(), entry.c_str(), "Summit"), "(s)");
        if (read) {
            const char* secret = nullptr;
            g_variant_get(read, "(&s)", &secret);
            if (*secret)
                keys.emplace_back(secret);
        }
        g_autoptr(GVariant) closed = call("close", g_variant_new("(ibs)", handle, FALSE, "Summit"), "(i)");
        return;
    }
}

using CookieKey = std::tuple<std::string, std::string, std::string>;

CookieKey KeyOf(SoupCookie* cookie)
{
    auto text = [](const char* value) { return std::string(value ? value : ""); };
    return { text(soup_cookie_get_name(cookie)), text(soup_cookie_get_domain(cookie)), text(soup_cookie_get_path(cookie)) };
}

SoupCookie* MakeCookie(const summit::importing::Cookie& from)
{
    auto* cookie = soup_cookie_new(from.name.c_str(), from.value.c_str(), from.domain.c_str(), from.path.empty() ? "/" : from.path.c_str(), -1);
    if (!cookie)
        return nullptr;
    if (from.expires > 0)
        if (g_autoptr(GDateTime) expires = g_date_time_new_from_unix_utc(from.expires))
            soup_cookie_set_expires(cookie, expires);
    soup_cookie_set_secure(cookie, from.secure);
    soup_cookie_set_http_only(cookie, from.httpOnly);
    soup_cookie_set_same_site_policy(cookie, from.sameSite == "None" ? SOUP_SAME_SITE_POLICY_NONE
        : from.sameSite == "Strict" ? SOUP_SAME_SITE_POLICY_STRICT : SOUP_SAME_SITE_POLICY_LAX);
    return cookie;
}

} // namespace

struct ImportJob::BookmarkPart {
    summit::ImportedBookmarks read;
    std::string error;
    bool ok = false;
};

std::shared_ptr<ImportJob> ImportJob::start(const summit::importing::Source& source, uint32_t kinds,
    std::function<void(bool)> askPassword, std::function<void(const Report&)> finished)
{
    auto job = std::make_shared<ImportJob>();
    job->fSource = source;
    job->fKinds = kinds & source.kinds;
    job->fAskPassword = std::move(askPassword);
    job->fFinished = std::move(finished);
    std::thread([job] {
        job->read();
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::shared_ptr<ImportJob>> job(static_cast<std::shared_ptr<ImportJob>*>(data));
            (*job)->store();
        }, new std::shared_ptr<ImportJob>(job));
    }).detach();
    return job;
}

void ImportJob::read()
{
    namespace importing = summit::importing;
    using namespace summit::importing;
    if ((fKinds & BookmarksAndHistory) && !fCancelled) {
        fBookmarks = std::make_shared<BookmarkPart>();
        summit::BookmarkImportOptions options;
        options.sqliteLibrary = "libsqlite3.so.0";
        fBookmarks->ok = ReadBookmarks(fSource, options, fBookmarks->read, fBookmarks->error, fReport.notes);
    }
    if (!fCancelled)
        fEngine = ReadSearchEngine(fSource);
    const uint32_t kinds = fKinds & (importing::Passwords | importing::Cookies | importing::OpenTabs);
    if (!kinds || fCancelled)
        return;
    Helpers helpers;
    helpers.sqliteLibrary = "libsqlite3.so.0";
    helpers.cancelled = [this] { return fCancelled.load(); };
    helpers.keyring = [](const std::string& application, const std::string& product) {
        auto keys = ChromiumKeyringSecrets(application);
        WalletKeys(product, keys);
        return keys;
    };
    helpers.primaryPassword = [this](bool again) -> std::optional<std::string> {
        struct Ask { std::shared_ptr<ImportJob> job; bool again; };
        {
            std::lock_guard lock(fMutex);
            fAnswer.reset();
        }
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<Ask> ask(static_cast<Ask*>(data));
            if (ask->job->fCancelled || !ask->job->fAskPassword)
                ask->job->answerPassword(std::nullopt);
            else
                ask->job->fAskPassword(ask->again);
        }, new Ask { shared_from_this(), again });
        std::unique_lock lock(fMutex);
        fAnswered.wait(lock, [this] { return fAnswer.has_value() || fCancelled; });
        if (!fAnswer)
            return std::nullopt;
        auto answer = std::move(*fAnswer);
        fAnswer.reset();
        return answer;
    };
    fImported = std::make_unique<Imported>(Read(fSource, kinds, helpers));
}

void ImportJob::answerPassword(std::optional<std::string> password)
{
    {
        std::lock_guard lock(fMutex);
        fAnswer = std::move(password);
    }
    fAnswered.notify_all();
}

void ImportJob::cancel()
{
    {
        std::lock_guard lock(fMutex);
        fCancelled = true;
    }
    fAnswered.notify_all();
}

void ImportJob::store()
{
    namespace importing = summit::importing;
    using namespace summit::importing;
    if (fCancelled) {
        fImported.reset();
        fBookmarks.reset();
        fReport.cancelled = true;
        fFinished(fReport);
        return;
    }
    fPending = 1;
    if (fBookmarks) {
        if (fBookmarks->ok) {
            const bool bookmarks = summit::CountBookmarks(fBookmarks->read.bookmarks) > 0, history = !fBookmarks->read.history.empty();
            if (bookmarks || history)
                if (auto text = Browser::shared().addImportedBookmarks(fBookmarks->read); !text.empty())
                    fReport.done.push_back(std::move(text));
            if (!bookmarks)
                fReport.notes.push_back(fSource.browser + " has no bookmarks to import.");
            if (!history)
                fReport.notes.push_back(fSource.browser + " has no history to import.");
        } else
            fReport.notes.push_back(fBookmarks->error);
        fBookmarks.reset();
    }
    if (fImported) {
        for (auto& note : fImported->notes)
            fReport.notes.push_back(std::move(note));
        if ((fKinds & importing::Passwords) && !fImported->logins.empty()) {
            std::vector<SavedFormLogin> logins;
            for (auto& login : fImported->logins)
                logins.push_back({ login.origin, login.user, login.password });
            ++fPending;
            AddFormLogins(std::move(logins), [job = shared_from_this()](size_t added, size_t kept, bool available) {
                if (added || (available && !kept))
                    job->fReport.done.push_back("Imported " + importing::CountText(added, "password", "passwords") + ".");
                if (kept)
                    job->fReport.done.push_back(importing::CountText(kept, "account was", "accounts were") + " saved in Summit already and kept as " + (kept == 1 ? "it is." : "they are."));
                if (!available)
                    job->fReport.notes.push_back("Not every password could be saved: the desktop’s keyring did not answer. Unlock the keyring and import again.");
                job->step();
            });
        }
        if ((fKinds & Cookies) && !fImported->cookies.empty())
            storeCookies();
        if ((fKinds & OpenTabs) && !fImported->windows.empty())
            openWindows();
    }
    // What was asked for and not there; a note says why where something was.
    if (fImported)
        NoteMissing(fSource, fKinds, *fImported, fReport.notes);
    // Wipes its passwords and cookies.
    fImported.reset();
    if (!fEngine.note.empty())
        fReport.notes.push_back(fEngine.note);
    if (fEngine.engine && !UsesSearchEngine(Browser::shared().profile(), *fEngine.engine)) {
        fReport.engine = fEngine.engine;
        fReport.engineText = fSource.browser + " searches with " + fEngine.engine->name + ", Summit with " + summit::CurrentSearchEngine().name + ".";
    }
    step();
}

void ImportJob::storeCookies()
{
    struct Work {
        std::shared_ptr<ImportJob> job;
        std::vector<SoupCookie*> cookies;
        size_t pending = 1, added = 0, kept = 0, failed = 0;
        void step()
        {
            if (--pending)
                return;
            job->fReport.done.push_back("Imported " + importing::CountText(added, "cookie", "cookies") + "."
                + (kept ? " " + importing::CountText(kept, "was", "were") + " in Summit already." : ""));
            if (failed)
                job->fReport.notes.push_back(importing::CountText(failed, "cookie", "cookies") + " could not be stored.");
            job->step();
        }
    };
    auto work = std::make_shared<Work>();
    work->job = shared_from_this();
    for (const auto& cookie : fImported->cookies) {
        if (auto* made = MakeCookie(cookie))
            work->cookies.push_back(made);
        else
            ++work->failed;
    }
    ++fPending;
    // The ordinary windows' store. What it has already stays.
    auto* manager = webkit_network_session_get_cookie_manager(Browser::shared().session(false));
    webkit_cookie_manager_get_all_cookies(manager, nullptr, [](GObject* object, GAsyncResult* result, gpointer data) {
        std::unique_ptr<std::shared_ptr<Work>> holder(static_cast<std::shared_ptr<Work>*>(data));
        auto& work = *holder;
        auto* manager = WEBKIT_COOKIE_MANAGER(object);
        g_autoptr(GError) error = nullptr;
        GList* existing = webkit_cookie_manager_get_all_cookies_finish(manager, result, &error);
        std::set<CookieKey> known;
        for (GList* item = existing; item; item = item->next)
            known.insert(KeyOf(static_cast<SoupCookie*>(item->data)));
        g_list_free_full(existing, reinterpret_cast<GDestroyNotify>(soup_cookie_free));
        for (auto* cookie : work->cookies) {
            if (error)
                ++work->failed;
            else if (known.contains(KeyOf(cookie)))
                ++work->kept;
            else {
                ++work->pending;
                webkit_cookie_manager_add_cookie(manager, cookie, nullptr, [](GObject* object, GAsyncResult* result, gpointer data) {
                    std::unique_ptr<std::shared_ptr<Work>> work(static_cast<std::shared_ptr<Work>*>(data));
                    ++(webkit_cookie_manager_add_cookie_finish(WEBKIT_COOKIE_MANAGER(object), result, nullptr) ? (*work)->added : (*work)->failed);
                    (*work)->step();
                }, new std::shared_ptr<Work>(work));
            }
            soup_cookie_free(cookie);
        }
        work->cookies.clear();
        work->step();
    }, new std::shared_ptr<Work>(work));
}

void ImportJob::openWindows()
{
    auto& browser = Browser::shared();
    size_t opened = 0, windows = 0;
    for (const auto& from : fImported->windows) {
        auto* window = from.tabs.empty() ? nullptr : browser.newNormalWindow();
        if (!window)
            continue;
        ++windows;
        StripChange quiet(*window, {});
        // Only the selected tab loads now, the others when first shown. It is
        // made first: a window loads the first tab it gets.
        const size_t shown = from.selected < from.tabs.size() ? from.selected : 0;
        std::vector<Tab*> made(from.tabs.size());
        auto make = [&](size_t i) { made[i] = &window->newTab(from.tabs[i].url, i == shown, nullptr, 0, 0, from.tabs[i].title); };
        make(shown);
        for (size_t i = 0; i < made.size(); ++i)
            if (i != shown) {
                make(i);
                if (i < shown)
                    window->move(*made[i], i);
            }
        for (size_t i = 0; i < made.size(); ++i)
            if (from.tabs[i].pinned) {
                // In every space, as in the other browser.
                if (window->pinsOn())
                    window->pinTab(*made[i], true, summit::kFavorites);
                else
                    browser.setPinned(*made[i], true);
            }
        opened += made.size();
        fReport.window = window->id();
        if (window->delegate())
            window->delegate()->presentWindow();
    }
    if (opened)
        fReport.done.push_back("Opened " + importing::CountText(opened, "tab", "tabs") + " in " + importing::CountText(windows, "new window", "new windows") + ". Each loads when you go to it.");
}

std::string ImportJob::useEngine(const summit::importing::FoundEngine& engine)
{
    auto& browser = Browser::shared();
    if (auto wrong = importing::UseSearchEngine(browser.profile(), engine); !wrong.empty())
        return wrong;
    browser.saveSoon();
    return "Summit searches with " + engine.name + " now. Private windows keep their search engine.";
}

void ImportJob::step()
{
    if (--fPending)
        return;
    if (fReport.done.empty() && fReport.notes.empty())
        fReport.done.push_back("There was nothing to import from " + fSource.Label() + ".");
    if (const auto finished = std::exchange(fFinished, nullptr))
        finished(fReport);
}

} // namespace summit::desktop
