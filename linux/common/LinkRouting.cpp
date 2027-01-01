// Where links open (#715, core's LinkRouting.h) and small windows (#716), for
// GNOME and KDE. docs/linux.md.
#include "Browser.h"
#include "Pages.h"
#include "Protections.h"
#include "WorldScripts.h"

#include "core/Address.h"
#include "core/BrowserProfiles.h"
#include "core/LinkPrivacy.h"
#include "core/LinkRouting.h"
#include "core/TabHygiene.h"

#include <algorithm>
#include <cstring>

namespace summit::desktop {

namespace routing = summit::routing;

namespace {

bool SameName(const std::string& a, const std::string& b)
{
    return !g_ascii_strcasecmp(a.c_str(), b.c_str());
}

} // namespace

// ---------------------------------------------------------------- rules (#715)

std::vector<std::string> TakePrivateURLArguments(int& argc, char** argv)
{
    constexpr std::string_view option = "--private-url=", window = "--private-window";
    std::vector<std::string> urls;
    // An address beside --private-window; empty for an option and its value.
    const auto beside = [&](int i) -> std::string {
        if (argv[i][0] == '-' || !argv[i][0] || (argv[i - 1][0] == '-' && argv[i - 1][1] != '-' && i > 1))
            return {};
        if (g_file_test(argv[i], G_FILE_TEST_EXISTS) || g_str_has_prefix(argv[i], "file:")) {
            g_autoptr(GFile) file = g_file_new_for_commandline_arg(argv[i]);
            g_autofree char* uri = g_file_get_uri(file);
            return uri;
        }
        return summit::ResolveExternalAddress(argv[i]).url;
    };
    const bool asked = std::any_of(argv + 1, argv + argc, [&](const char* argument) { return argument == window; });
    std::vector<bool> taken(argc);
    for (int i = 1; i < argc; ++i) {
        std::string url;
        if (g_str_has_prefix(argv[i], option.data())) {
            url = summit::WebActionURL(argv[i] + option.size());
            taken[i] = true;
        } else if (asked)
            taken[i] = !(url = beside(i)).empty();
        if (!url.empty())
            urls.push_back(std::move(url));
    }
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (taken[i]) {
            char* const value = argv[i] + (g_str_has_prefix(argv[i], option.data()) ? option.size() : 0);
            std::fill_n(value, strlen(value), ' ');
        } else if (urls.empty() || argv[i] != window)
            argv[kept++] = argv[i];
    }
    argv[kept] = nullptr;
    argc = kept;
    return urls;
}

GVariant* StringsVariant(const std::vector<std::string>& texts)
{
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE_STRING_ARRAY);
    for (const auto& text : texts)
        if (g_utf8_validate(text.c_str(), -1, nullptr))
            g_variant_builder_add(&builder, "s", text.c_str());
    return g_variant_builder_end(&builder);
}

std::vector<std::string> Strings(GVariant* array)
{
    std::vector<std::string> texts;
    gsize count = 0;
    g_autofree const char** items = g_variant_get_strv(array, &count);
    texts.assign(items, items + count);
    return texts;
}

bool Browser::openRouted(const std::string& url, const routing::Decision& decision, Tab* from, bool select)
{
    // A name this computer lacks: as if the rule were not there. A rule for a
    // private window opens one all the same, here.
    const bool isPrivate = decision.target == routing::Target::PrivateWindow;
    if (!decision.profile.empty()) {
        const auto all = profiles();
        const auto found = std::find_if(all.entries.begin(), all.entries.end(), [&](const auto& entry) { return SameName(entry.name, decision.profile); });
        if (found == all.entries.end()) {
            if (!isPrivate)
                return false;
        } else if (found->id != CurrentProfileID()) {
            if (openProfile(found->id, url, isPrivate).empty())
                return true;
            if (!isPrivate)
                return false;
        }
    }
    if (isPrivate)
        return openInPrivateWindow(url);
    uint32_t container = 0;
    if (!decision.container.empty()) {
        const auto found = std::find_if(fContainers.begin(), fContainers.end(), [&](const auto& entry) { return SameName(entry.name, decision.container); });
        if (found == fContainers.end())
            return false;
        container = found->id;
    }
    const summit::SpaceEntry* space = nullptr;
    if (!decision.space.empty()) {
        for (const auto& entry : spaces())
            if (SameName(entry.space.name, decision.space))
                space = &entry;
        if (!space)
            return false;
        // Into a locked one the link would open unseen (#1377).
        if (!mayShowSpace(space->id))
            space = nullptr;
    }

    Window* window = nullptr;
    switch (decision.target) {
    case routing::Target::Default:
        return false;
    case routing::Target::SmallWindow:
        return openSmallWindow(url, false, container);
    case routing::Target::PrivateWindow:
        return false; // above
    case routing::Target::Window:
        window = newNormalWindow();
        break;
    case routing::Target::Tab:
        // Where a followed link would load is right already.
        if (from && from->container() == container && (!space || from->window().spaceOf(*from).id == space->id))
            return false;
        window = from ? &from->window().tabHome() : outsideWindow();
        break;
    }
    if (!window)
        return false;
    {
        StripChange quiet(*window, {});
        Tab& tab = window->newTab(url, select && !space, from && &from->window() == window && !space ? from : nullptr, 0, container);
        if (from)
            tab.fOpenerId = from->fId;
        if (space) {
            window->moveTabToSpace(tab, space->id);
            // (Which shows its space.)
            if (select)
                window->select(tab);
        }
    }
    if ((!from || (select && &from->window() != window)) && window->delegate())
        window->delegate()->presentWindow();
    return true;
}

bool Browser::routeOutside(const std::string& url)
{
    if (fProfile.linkRouting.Empty())
        return false;
    // Known redirectors are taken off first: a rule means the page.
    const std::string address = fProtections->filterNavigation(url, "", false).value_or(url);
    return openRouted(address, routing::Route(fProfile.linkRouting, { address, "", true }), nullptr, true);
}

bool Browser::routeFollowed(Tab& tab, const std::string& url, bool select)
{
    if (tab.unrecorded() || !tab.window().webApp().empty()
        || std::none_of(fProfile.linkRouting.rules.begin(), fProfile.linkRouting.rules.end(), [](const auto& rule) { return rule.enabled && rule.pages; }))
        return false;
    const std::string address = fProtections->filterNavigation(url, tab.url(), false).value_or(url);
    if (summit::linkprivacy::SameSite(address, tab.url()))
        return false;
    const auto decision = routing::Route(fProfile.linkRouting, { address, "", false });
    if (decision.rule < 0)
        return false;
    return openRouted(address, decision, &tab, select);
}

std::optional<std::string> Browser::rewrittenAddress(const std::string& url) const
{
    return fProfile.linkRouting.rewrites.empty() ? std::nullopt : routing::Rewrite(fProfile.linkRouting, url);
}

Window* Browser::outsideWindow()
{
    auto browserWindow = [](Window* window) { return window && !window->isPrivate() && window->webApp().empty() && !window->fSmall; };
    auto open = [&]() -> Window* {
        if (browserWindow(fFocused))
            return fFocused;
        for (auto it = fWindows.rbegin(); it != fWindows.rend(); ++it)
            if (browserWindow(it->get()))
                return it->get();
        return nullptr;
    };
    if (auto* window = open())
        return window;
    openLastSessionFirst();
    if (auto* window = open())
        return window;
    return newNormalWindow();
}

// ---------------------------------------------------------------- small windows (#716)

Window* Browser::makeSmallWindow(bool isPrivate)
{
    const bool above = canKeepAbove && fProfile.smallWindowsAbove;
    // One that is not above others itself is still seen over the one it is
    // opened from.
    Window* window = openWindowOver(above ? nullptr : fFocused, isPrivate);
    if (!window)
        return nullptr;
    window->fSmall = true;
    // For extensions, too, a window without tabs.
    window->setType("popup");
    window->askSize(520, 720);
    window->setKeepAbove(above);
    return window;
}

Window* Browser::openWindowOver(Window* front, bool isPrivate)
{
    if (!windowFactory)
        return nullptr;
    fOpeningOver = front && front->fKeepAbove ? front : nullptr;
    Window* window = windowFactory(isPrivate);
    fOpeningOver = nullptr;
    return window;
}

void Window::setKeepAbove(bool above)
{
    if (above == fKeepAbove || (above && (!fSmall || !fBrowser->canKeepAbove)))
        return;
    fKeepAbove = above;
    if (fDelegate)
        fDelegate->setKeepAbove(above);
}

Window* Browser::openSmallWindow(const std::string& url, bool isPrivate, uint32_t container)
{
    Window* window = makeSmallWindow(isPrivate);
    if (window) {
        window->newTab(url, true, nullptr, 0, container);
        if (window->delegate())
            window->delegate()->presentWindow();
    }
    return window;
}

bool Browser::canBeSmall(const Tab& tab) const
{
    const Window& window = tab.window();
    return !window.fSmall && !window.isTor() && window.webApp().empty() && window.type() == "normal";
}

void Browser::moveToSmallWindow(Tab& tab)
{
    if (!canBeSmall(tab))
        return;
    // Its window's only tab: that window would close under the new one.
    if (Window* window = makeSmallWindow(tab.isPrivate())) {
        transferTab(tab, *window, 0);
        if (window->delegate())
            window->delegate()->presentWindow();
    }
}

std::vector<summit::HygieneTab> Browser::smallWindows() const
{
    std::vector<summit::HygieneTab> list;
    for (const auto& window : fWindows) {
        if (!window->fSmall || window->fClosing)
            continue;
        summit::HygieneTab entry;
        // One that no page has come to yet stays, as a tab does, and one of a
        // container with a history of its own.
        entry.record = summit::TabRecord::Allowed;
        entry.id = static_cast<int64_t>(window->fId);
        entry.lastUsed = window->fLastFocused;
        entry.shown = window->fDelegate && window->fDelegate->windowIsActive();
        for (const auto& tab : window->fTabs) {
            entry.audible |= tab->fPlayingAudio && !tab->fMuted;
            entry.capturing |= tab->capturing();
            if (const auto record = tab->mayRecord(); record == summit::TabRecord::Undecided || record == summit::TabRecord::OwnHistory)
                entry.record = record;
        }
        list.push_back(std::move(entry));
    }
    return list;
}

void Browser::scheduleSmallWindows()
{
    const int hours = summit::SmallWindowHours(fProfile.smallWindowHours);
    const int64_t due = !hours || fQuitting ? 0 : summit::NextSmallWindowClose(smallWindows(), hours);
    if (due == fSmallWindowsDue && (fSmallWindowsSource || !due))
        return;
    if (fSmallWindowsSource)
        g_source_remove(std::exchange(fSmallWindowsSource, 0));
    fSmallWindowsDue = due;
    const int64_t delay = summit::CleanUpDelay(due, summit::TabUseNow());
    if (delay < 0)
        return;
    fSmallWindowsSource = g_timeout_add_seconds(static_cast<guint>(delay), +[](gpointer) -> gboolean {
        auto& browser = Browser::shared();
        browser.fSmallWindowsSource = 0;
        browser.fSmallWindowsDue = 0;
        browser.closeUnusedSmallWindows();
        browser.scheduleSmallWindows();
        return G_SOURCE_REMOVE;
    }, nullptr);
}

void Browser::closeUnusedSmallWindows()
{
    const int hours = summit::SmallWindowHours(fProfile.smallWindowHours);
    if (!hours || fQuitting)
        return;
    const int64_t now = summit::TabUseNow();
    for (int64_t id : summit::SmallWindowsToClose(smallWindows(), now, hours)) {
        const auto found = std::find_if(fWindows.begin(), fWindows.end(), [&](const auto& each) { return each->fId == uint64_t(id); });
        if (found == fWindows.end() || !(*found)->fDelegate)
            continue;
        Window& window = **found;
        std::vector<uint64_t> ids;
        std::vector<summit::CleanedTab> records;
        for (const auto& tab : window.fTabs) {
            ids.push_back(tab->fId);
            if (!window.fPrivate && !window.fTor && !tab->fUrl.empty() && tab->fUrl != "about:blank")
                records.emplace_back(tab->closedURL(), tab->fTitle, tab->fSpace, tab->fContainer, tab->mayRecord());
        }
        g_message("Summit: closed a small window not used for %d hours", hours);
        fProfile.RecordCleanedTabs(std::move(records), now);
        fPages->refresh(summit::kArchivePage);
        window.closeTogether(ids, {}, true); // with its last tab it goes
        saveSoon();
    }
}

void Browser::openInMainWindow(Window& small, const std::string& space)
{
    Tab* tab = small.selected();
    if (!small.fSmall || !tab)
        return;
    Window& home = small.tabHome();
    if (&home == &small || !transferTab(*tab, home, home.tabs().size()))
        return;
    if (!space.empty() && home.spacesOn()) {
        // It comes from another window: no change to undo in this one.
        StripChange quiet(home, {});
        home.moveTabToSpace(*tab, space);
        home.selectSpace(space);
    }
    home.select(*tab);
    if (home.delegate())
        home.delegate()->presentWindow();
}

Window& Window::tabHome()
{
    if (!fSmall || fClosing)
        return *this;
    // The window used last among those that may hold its tabs, else a new one.
    Window* home = nullptr;
    for (const auto& window : fBrowser->fWindows)
        if (window->fType == "normal" && window->fWebApp.empty() && window->fPrivate == fPrivate && window->fTor == fTor && !window->fClosing
            && (!home || (window->selected() && (!home->selected() || window->selected()->fSelectionOrder > home->selected()->fSelectionOrder))))
            home = window.get();
    if (!home && !fTor && fBrowser->windowFactory)
        home = fPrivate ? fBrowser->windowFactory(true) : fBrowser->newNormalWindow();
    return home ? *home : *this;
}

void Browser::scrollToEnd(Tab& tab, bool bottom)
{
    if (tab.view())
        webkit_web_view_evaluate_javascript(tab.view(), bottom ? "scrollTo(scrollX, (document.scrollingElement || document.documentElement).scrollHeight)"
                                                               : "scrollTo(scrollX, 0)",
            -1, HeldWorld("summit-scroll"), nullptr, nullptr, nullptr, nullptr);
}

} // namespace summit::desktop
