// The questions before closing a window or a group of several tabs, and
// quitting while files download (#729), core's CloseQuestions.h, for GNOME
// and KDE. docs/linux.md.
#include "common/Browser.h"
#include "common/Downloads.h"

#include "core/CloseQuestions.h"
#include "core/UploadFolder.h"

#include <algorithm>
#include <memory>
#include <set>

namespace summit::desktop {

namespace {

// A D-Bus answer, only if it comes at once: nothing waits for a service that
// does not run.
bool Asks(GBusType type, const char* name, const char* path, const char* interface, const char* method, GVariant* arguments)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(type, nullptr, nullptr);
    if (!bus) {
        if (arguments)
            g_variant_unref(g_variant_ref_sink(arguments));
        return false;
    }
    g_autoptr(GVariant) answer = g_dbus_connection_call_sync(bus, name, path, interface, method, arguments, nullptr,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 200, nullptr, nullptr);
    if (!answer || g_variant_n_children(answer) != 1)
        return false;
    g_autoptr(GVariant) value = g_variant_get_child_value(answer, 0);
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
        GVariant* inner = g_variant_get_variant(value);
        g_variant_unref(value);
        value = inner;
    }
    return g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(value);
}

// The computer shuts down, or the person logs out: Plasma asks every window
// to close then, GNOME ends the program (SIGTERM, which never asks).
bool SessionEnding()
{
    return Asks(G_BUS_TYPE_SESSION, "org.kde.ksmserver", "/KSMServer", "org.kde.KSMServerInterface", "isShuttingDown", nullptr)
        || Asks(G_BUS_TYPE_SYSTEM, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.DBus.Properties", "Get",
            g_variant_new("(ss)", "org.freedesktop.login1.Manager", "PreparingForShutdown"));
}

size_t RunningDownloads(Downloads& downloads)
{
    return size_t(std::count_if(downloads.items().begin(), downloads.items().end(), [](const auto& item) {
        return item->download && item->record.state == DownloadStatus::State::Active;
    }));
}

// How long a page may take to say whether it may go. The engine lets one that
// doesn't answer go much sooner; this is for a page it says nothing about.
constexpr guint kPageAnswerSeconds = 3;

} // namespace

// Tabs that are to close, whose pages are asked first (#1306).
struct Browser::PageAsk {
    std::set<uint64_t> tabs, waiting; // all; those without an answer
    // The pages that want a question, their dialogs held until it's answered.
    std::vector<std::pair<uint64_t, WebKitScriptDialog*>> held;
    std::function<void()> then;
    uint64_t window = 0;
    guint source = 0;
    bool shown = false;

    void answer(bool leave)
    {
        for (auto& [tab, dialog] : std::exchange(held, {})) {
            webkit_script_dialog_confirm_set_confirmed(dialog, leave);
            webkit_script_dialog_close(dialog);
            webkit_script_dialog_unref(dialog);
        }
    }
    ~PageAsk()
    {
        if (source)
            g_source_remove(source);
        answer(true);
    }
};

namespace {

std::vector<uint64_t> TabIDs(const Window& window)
{
    std::vector<uint64_t> ids;
    for (const auto& tab : window.tabs())
        ids.push_back(tab->id());
    return ids;
}

} // namespace

bool Browser::askPages(Window& window, const std::vector<uint64_t>& ids, std::function<void()> then)
{
    if (fAutomation || fQuitting)
        return false;
    auto ask = std::make_shared<PageAsk>();
    for (uint64_t id : ids) {
        // Asked already: its question shows, or comes.
        for (const auto& other : fPageAsks) {
            if (!other->tabs.contains(id))
                continue;
            if (Tab* tab = other->shown ? findTab(id) : nullptr; tab && tab->window().fDelegate)
                tab->window().fDelegate->presentWindow();
            return true;
        }
        Tab* tab = findTab(id);
        if (tab && tab->fView && !tab->fCrashed && !tab->fEmptiedForSite && !tab->fEndedForSite)
            ask->waiting.insert(id);
    }
    if (ask->waiting.empty())
        return false;
    ask->tabs.insert(ids.begin(), ids.end());
    ask->then = std::move(then);
    ask->window = window.id();
    fPageAsks.push_back(ask);
    auto* late = new std::weak_ptr<PageAsk>(ask);
    ask->source = g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, kPageAnswerSeconds, [](gpointer data) -> gboolean {
        if (auto ask = static_cast<std::weak_ptr<PageAsk>*>(data)->lock()) {
            ask->source = 0;
            ask->waiting.clear();
            Browser::shared().pagesAnswered(ask);
        }
        return G_SOURCE_REMOVE;
    }, late, [](gpointer data) { delete static_cast<std::weak_ptr<PageAsk>*>(data); });
    for (uint64_t id : std::set<uint64_t>(ask->waiting))
        if (Tab* tab = findTab(id); tab && tab->fView)
            webkit_web_view_try_close(tab->fView);
    return true;
}

bool Browser::pageAnswered(Tab& tab, WebKitScriptDialog* dialog)
{
    for (const auto& ask : fPageAsks) {
        const bool waited = ask->waiting.erase(tab.fId);
        // (A page may still ask when it was too late to be waited for: it's
        // told what the person says about the others.)
        if (!waited && !(dialog && ask->tabs.contains(tab.fId)))
            continue;
        if (dialog)
            ask->held.push_back({ tab.fId, webkit_script_dialog_ref(dialog) });
        pagesAnswered(ask);
        return true;
    }
    return false;
}

void Browser::pageAskGone(Tab& tab)
{
    for (const auto& ask : std::vector<std::shared_ptr<PageAsk>>(fPageAsks))
        if (ask->waiting.erase(tab.fId))
            pagesAnswered(ask);
}

void Browser::pagesAnswered(const std::shared_ptr<PageAsk>& ask)
{
    if (!ask->waiting.empty() || ask->shown)
        return;
    ask->shown = true;
    // Later: the engine is inside the page's answer.
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        Browser::shared().showPagesQuestion(*static_cast<std::shared_ptr<PageAsk>*>(data));
        return G_SOURCE_REMOVE;
    }, new std::shared_ptr<PageAsk>(ask), [](gpointer data) { delete static_cast<std::shared_ptr<PageAsk>*>(data); });
}

void Browser::showPagesQuestion(const std::shared_ptr<PageAsk>& ask)
{
    auto finish = [this, ask](bool leave) {
        std::erase(fPageAsks, ask);
        ask->answer(leave);
        if (auto then = std::exchange(ask->then, nullptr); then && leave)
            then();
    };
    // In the window of the first page that asks, which shows if it's the only one.
    Tab* tab = nullptr;
    for (const auto& [id, dialog] : ask->held)
        if ((tab = findTab(id)))
            break;
    if (!tab || !tab->window().fDelegate || fQuitting || SessionEnding()) {
        finish(true);
        return;
    }
    Window& window = tab->window();
    if (ask->held.size() == 1 && window.selected() != tab)
        window.select(*tab);
    if (window.id() != ask->window)
        window.fDelegate->presentWindow();
    const auto words = summit::AskBeforeLosingChanges(ask->held.size(), ask->tabs.size());
    window.fDelegate->askQuestion({ words.title, words.text, words.leave, words.stay }, finish);
}

bool Browser::ask(Window& window, summit::Closing closing, const summit::ClosingState& state, std::function<void()> then)
{
    if (fAutomation || fQuitting || !window.fDelegate)
        return false;
    if (window.fAskingToClose)
        return true;
    const auto question = summit::AskBeforeClosing(closing, state, fProfile);
    if (!question || SessionEnding())
        return false;
    window.fAskingToClose = true;
    window.fDelegate->confirmWithOption(question->title, question->text, question->confirm, "Don't ask again",
        [this, id = window.id(), closing, then = std::move(then)](bool goOn, bool never) {
            for (const auto& window : fWindows)
                if (window->id() == id)
                    window->fAskingToClose = false;
            if (!goOn)
                return;
            if (never) {
                summit::StopAsking(closing, fProfile);
                saveSoon();
            }
            then();
        });
    return true;
}

bool Browser::askBeforeClosing(Window& window, std::function<void()> then)
{
    if (window.fCloseAnswered)
        return false;
    summit::ClosingState state;
    state.tabs = window.tabs().size();
    state.windows = fWindows.size();
    state.privateWindow = window.isPrivate();
    state.lastWindow = !window.isPrivate() && std::none_of(fWindows.begin(), fWindows.end(), [&](const auto& other) {
        return other.get() != &window && !other->isPrivate() && other->webApp().empty();
    });
    // The last window's closing quits, and stops the downloads.
    if (fWindows.size() == 1 && !keepRunningForNotifications())
        state.downloads = RunningDownloads(*fDownloads);
    auto answered = [this, id = window.id(), then = std::move(then)] {
        for (const auto& window : fWindows) {
            if (window->id() == id) {
                window->fCloseAnswered = true;
                then();
                return;
            }
        }
    };
    // Then the pages.
    auto pages = [this, id = window.id(), answered] {
        for (const auto& window : fWindows)
            if (window->id() == id)
                return askPages(*window, TabIDs(*window), answered);
        return false;
    };
    const auto closing = state.downloads && fProfile.closeWarnings.downloads ? summit::Closing::Quit : summit::Closing::Window;
    return ask(window, closing, state, [pages, answered] {
        if (!pages())
            answered();
    }) || pages();
}

bool Browser::askBeforeQuitting(std::function<void()> then)
{
    Window* window = fFocused;
    if (!window && !fWindows.empty())
        window = fWindows.back().get();
    if (!window)
        return false;
    summit::ClosingState state;
    state.windows = fWindows.size();
    state.downloads = RunningDownloads(*fDownloads);
    auto pages = [this, then] {
        std::vector<uint64_t> ids;
        for (const auto& window : fWindows) {
            const auto its = TabIDs(*window);
            ids.insert(ids.end(), its.begin(), its.end());
        }
        Window* window = fFocused ? fFocused : fWindows.empty() ? nullptr : fWindows.back().get();
        return window && askPages(*window, ids, then);
    };
    return ask(*window, summit::Closing::Quit, state, [pages, then] {
        if (!pages())
            then();
    }) || pages();
}

void Browser::closeGroupAsking(Window& window, int64_t group)
{
    summit::ClosingState state;
    state.tabs = size_t(std::count_if(window.tabs().begin(), window.tabs().end(), [&](const auto& tab) { return window.inGroup(*tab, group); }));
    if (const auto* found = window.group(group))
        state.group = found->title;
    // Its window goes with the last tabs, and their undo with it.
    state.undoesTabs = state.tabs < window.tabs().size();
    state.privateWindow = window.isPrivate();
    auto close = [this, id = window.id(), group] {
        for (const auto& window : fWindows) {
            if (window->id() == id) {
                std::vector<uint64_t> ids;
                for (const auto& tab : window->tabs())
                    if (window->inGroup(*tab, group))
                        ids.push_back(tab->id());
                auto close = [this, id, group] {
                    for (const auto& window : fWindows) {
                        if (window->id() == id) {
                            window->closeGroup(group);
                            return;
                        }
                    }
                };
                if (!askPages(*window, ids, close))
                    close();
                return;
            }
        }
    };
    if (!ask(window, summit::Closing::Group, state, close))
        close();
}

} // namespace summit::desktop
