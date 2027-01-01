// Summit for Linux: containers the browser manages itself, as air/OS's
// (src/main.cpp, src/ui/BrowserWindowContainers.cpp): temporary containers
// and the container new tabs open in (#634), website rules that keep a site
// in its container and Preferences › Containers' changes (#635); and Safe
// Mode (#628). The rules themselves are core/ContainerRules.h; the
// containers are the engine's (the extension host's createContainer,
// updateContainer and removeContainer, whose contextualIdentities events
// reach Browser::containersChanged).
#include "Browser.h"

#include "ScriptCache.h"

#include "core/ContainerHistory.h"
#include "core/ContainerRules.h"
#include "core/LinkPrivacy.h"
#include "core/LogText.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <memory>
#include <random>

namespace summit::desktop {

namespace {

// A closed tab of a temporary container can be reopened in it this long.
constexpr int64_t kClosedTemporaryTabSeconds = 120;
// A temporary container made this recently stays though no tab holds it yet.
constexpr int64_t kTemporaryGraceSeconds = 10;
// The look at the temporary containers after one may have lost its last
// holder: a tab moved to another window is held again by then.
constexpr unsigned kTemporaryCheckSeconds = 3;
// A page that keeps going to a site a rule sends elsewhere: one move in this
// long unless the user starts it.
constexpr int64_t kRouteRetrySeconds = 10;

int64_t MonotonicSeconds()
{
    return g_get_monotonic_time() / G_USEC_PER_SEC;
}

// Why the engine could not do it.
std::string Problem(const nlohmann::json& answer)
{
    auto why = answer.find("error");
    return why != answer.end() && why->is_string() ? why->get<std::string>() : std::string("no answer");
}

bool sSafeModeRequested = false;

// A closed tab's key in Browser::fClosedContainers: a closed window's tabs
// are taken out one by one by closedWindowTabID, which is then the id of
// the ClosedSession that comes out.
template<typename Each> void ForEachClosedTab(const std::vector<ClosedSession>& sessions, Each each)
{
    for (const auto& session : sessions) {
        if (!session.window) {
            each(session.id);
            continue;
        }
        for (const auto& tab : session.tabs)
            each(tab.closedWindowTabID);
    }
}

} // namespace

void TakeSafeModeArgument(int& argc, char** argv)
{
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--safe-mode"))
            sSafeModeRequested = true;
        else
            argv[kept++] = argv[i];
    }
    argv[kept] = nullptr;
    argc = kept;
}

bool SafeModeRequested()
{
    return sSafeModeRequested;
}

// ---------------------------------------------------------------- containers

bool Browser::isTemporaryContainer(uint32_t id) const
{
    return id && std::find(fProfile.temporaryContainers.begin(), fProfile.temporaryContainers.end(), id) != fProfile.temporaryContainers.end();
}

uint32_t Browser::createContainer(const std::string& name, const std::string& color, const std::string& icon, std::string* error)
{
    if (!fExtensions || !fExtensions->ready() || name.empty()) {
        if (error)
            *error = name.empty() ? "no name" : "the extension host is not running";
        return 0;
    }
    const auto answer = fExtensions->hostRequest({ { "op", "createContainer" }, { "name", name }, { "color", color }, { "icon", icon } });
    uint32_t id = 0;
    if (auto found = answer.find("container"); found != answer.end() && found->is_number_integer() && found->get<int64_t>() > 0
        && found->get<int64_t>() <= UINT32_MAX)
        id = static_cast<uint32_t>(found->get<int64_t>());
    if (!id) {
        if (error)
            *error = Problem(answer);
        return 0;
    }
    // The list now (its event may still be on its way): a tab can open in it at once.
    containersChanged("created", id);
    return id;
}

bool Browser::updateContainer(uint32_t id, const std::string& name, const std::string& color, const std::string& icon, std::string* error)
{
    if (!fExtensions || !findContainer(id))
        return false;
    nlohmann::json request { { "op", "updateContainer" }, { "container", id } };
    if (!name.empty())
        request["name"] = name;
    if (!color.empty())
        request["color"] = color;
    if (!icon.empty())
        request["icon"] = icon;
    const auto answer = fExtensions->hostRequest(request);
    if (!answer.contains("container")) {
        g_warning("Summit: containers: could not change container %u: %s", id, log::Private(answer.dump()));
        if (error)
            *error = Problem(answer);
        return false;
    }
    // A temporary container the user changed is kept, as air/OS's.
    if (isTemporaryContainer(id)) {
        std::erase(fProfile.temporaryContainers, id);
        fTemporaryMade.erase(id);
        saveSoon();
    }
    containersChanged("updated", id);
    return true;
}

bool Browser::removeContainer(uint32_t id, std::string* error)
{
    if (!id || !fExtensions)
        return false;
    const auto answer = fExtensions->hostRequest({ { "op", "removeContainer" }, { "container", id } });
    if (!answer.contains("container")) {
        g_warning("Summit: containers: could not remove container %u: %s", id, log::Private(answer.dump()));
        // One the engine no longer has: the browser forgets it too.
        if (!findContainer(id)) {
            forgetContainer(id);
            return true;
        }
        if (error)
            *error = Problem(answer);
        return false;
    }
    // Its event closes its tabs and forgets it; here too if it is still on its way.
    if (findContainer(id))
        containersChanged("removed", id);
    return true;
}

void Browser::forgetContainer(uint32_t id)
{
    if (!id)
        return;
    const bool temporary = isTemporaryContainer(id);
    bool changed = std::erase_if(fProfile.containerRules, [id](const summit::ContainerRule& rule) { return rule.container == id; }) > 0;
    if (fProfile.newTabContainer == static_cast<int64_t>(id)) {
        fProfile.newTabContainer = summit::kNewTabsNoContainer;
        changed = true;
    }
    changed |= std::erase(fProfile.temporaryContainers, id) > 0;
    if (fContainerHistories)
        fContainerHistories->Removed(id);
    forgetContainerRecords(id);
    fTemporaryMade.erase(id);
    if (changed)
        saveSoon();
    if (temporary || fQuitting)
        return;
    // One that the person deleted leaves the copy beside the profile as well,
    // with its tabs and what was remembered of them.
    saveSession();
    saveProfile(true);
}

uint32_t Browser::newTemporaryContainer()
{
    if (fQuitting)
        return 0;
    std::random_device random;
    // Unlike any other container's name.
    std::set<std::string> names;
    for (const auto& container : fContainers)
        names.insert(container.name);
    std::string name;
    for (int attempt = 0; attempt < 20 && (name.empty() || names.contains(name)); ++attempt)
        name = summit::TemporaryContainerName(random());
    std::string error;
    const uint32_t id = createContainer(name, summit::TemporaryContainerColor(random()), summit::kTemporaryContainerIcon, &error);
    if (!id) {
        g_warning("Summit: could not make a temporary container: %s", log::Private(error));
        return 0;
    }
    fTemporaryMade[id] = MonotonicSeconds();
    fProfile.temporaryContainers.push_back(id);
    saveSoon();
    // Its tabs' marks as a temporary container's.
    containersChanged("updated", id);
    // Gone again if no tab opens in it.
    scheduleTemporaryCheck();
    return id;
}

Tab* Browser::openInContainer(Window& window, int64_t choice, const std::string& url, Tab* after, bool select)
{
    uint32_t container = 0;
    if (!window.isPrivate() && window.webApp().empty()) {
        if (choice == summit::kNewTabsTemporary) {
            container = newTemporaryContainer();
            if (!container) {
                if (window.delegate())
                    window.delegate()->notice("Summit could not make a temporary container.");
                return nullptr;
            }
        } else if (choice > 0 && choice <= UINT32_MAX)
            container = static_cast<uint32_t>(choice);
    }
    // A container that is gone: none (Window::newTab).
    return &window.newTab(url, select, after, 0, container);
}

Tab& Browser::openNewTab(Window& window)
{
    // The window's space opens its new tabs in its container (#685).
    if (const uint32_t container = window.spaceContainer())
        return window.newTabByUser({}, container);
    const int64_t choice = fProfile.newTabContainer;
    if (window.isPrivate() || !window.webApp().empty() || choice == summit::kNewTabsNoContainer)
        return window.newTabByUser({});
    if (choice == summit::kNewTabsTemporary) {
        if (const uint32_t made = newTemporaryContainer())
            return window.newTabByUser({}, made);
        return window.newTabByUser({});
    }
    return window.newTabByUser({}, choice > 0 && choice <= UINT32_MAX ? static_cast<uint32_t>(choice) : 0);
}

void Browser::reopenInContainer(Tab& tab, int64_t choice)
{
    if (tab.unrecorded() || tab.isTor() || !tab.window().webApp().empty() || choice == static_cast<int64_t>(tab.fContainer))
        return;
    if (choice > 0 && (choice > UINT32_MAX || !findContainer(static_cast<uint32_t>(choice))))
        return;
    // The page's address in a new tab of the container beside it, which
    // replaces it (its data, cookies and history stay in the old one).
    Window& window = tab.window();
    const uint64_t id = tab.fId;
    const std::string url = tab.restorableURL();
    const bool pinned = tab.fPinned;
    const std::string pinTarget = tab.fPinTarget;
    const std::string pinID = tab.fPinID;
    Tab* opened = openInContainer(window, choice, url, &tab, &tab == window.selected());
    if (!opened)
        return;
    // Chosen by the user: a website rule does not move its first page away.
    opened->fRouted = true;
    if (pinned && window.pinsOn() && !pinID.empty())
        window.pinToContainer(tab, *opened);
    else if (pinned) {
        markPinned(*opened, true, pinTarget);
        opened->fPinID = pinID;
    }
    StripChange quiet(window, {});
    window.closeTabs({ id });
}

std::string Browser::containerRuleSite(const Tab& tab)
{
    if (tab.unrecorded() || tab.isTor())
        return { };
    return summit::ContainerRuleSite(tab.restorableURL());
}

uint32_t Browser::siteRuleContainer(const Tab& tab) const
{
    const auto host = containerRuleSite(tab);
    if (host.empty())
        return 0;
    for (const auto& rule : fProfile.containerRules)
        if (rule.host == host)
            return rule.container;
    return 0;
}

void Browser::alwaysOpenSiteIn(Tab& tab, uint32_t container)
{
    const auto site = containerRuleSite(tab);
    if (site.empty() || !tab.window().webApp().empty())
        return;
    setContainerRule(site, container);
    // The page moves now, as its next visits will.
    if (container && tab.fContainer != container && siteRuleContainer(tab) == container)
        reopenInContainer(tab, container);
}

bool Browser::setContainerRule(const std::string& host, uint32_t container)
{
    const auto clean = summit::ContainerRuleHost(host);
    // Not a temporary container: it would not last.
    if (clean.empty() || (container && (!findContainer(container) || isTemporaryContainer(container))))
        return false;
    if (!summit::SetContainerRule(fProfile.containerRules, clean, container))
        return false;
    resolveContainerRules();
    saveSoon();
    return true;
}

void Browser::resolveContainerRules()
{
    std::vector<summit::NamedContainer> containers;
    for (const auto& container : fContainers)
        if (!isTemporaryContainer(container.id))
            containers.push_back({ container.id, container.name });
    if (summit::ResolveContainerRules(fProfile.containerRules, containers))
        saveSoon();
}

void Browser::setNewTabContainer(int64_t choice)
{
    if (choice != summit::kNewTabsNoContainer && choice != summit::kNewTabsTemporary
        && (choice < 0 || choice > UINT32_MAX || !findContainer(static_cast<uint32_t>(choice))))
        return;
    if (fProfile.newTabContainer == choice)
        return;
    fProfile.newTabContainer = choice;
    saveSoon();
}

void Browser::containerDataSizes(std::function<void(std::map<uint32_t, uint64_t>)> done)
{
    struct Request {
        std::map<uint32_t, uint64_t> sizes;
        size_t remaining = 0;
        std::function<void(std::map<uint32_t, uint64_t>)> done;
    };
    auto request = std::make_shared<Request>();
    request->done = std::move(done);
    std::vector<uint32_t> ids;
    for (const auto& container : fContainers)
        ids.push_back(container.id);
    request->remaining = ids.size();
    if (ids.empty()) {
        request->done({ });
        return;
    }
    for (uint32_t id : ids) {
        request->sizes[id] = 0;
        auto* session = this->session(false, false, id);
        auto* manager = session ? webkit_network_session_get_website_data_manager(session) : nullptr;
        if (!manager) {
            if (--request->remaining == 0)
                request->done(request->sizes);
            continue;
        }
        auto* pending = new std::pair<std::shared_ptr<Request>, uint32_t>(request, id);
        webkit_website_data_manager_fetch(manager, WEBKIT_WEBSITE_DATA_ALL, nullptr, [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::pair<std::shared_ptr<Request>, uint32_t>> pending(static_cast<std::pair<std::shared_ptr<Request>, uint32_t>*>(data));
            auto& [request, id] = *pending;
            GList* all = webkit_website_data_manager_fetch_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr);
            uint64_t total = 0;
            for (GList* item = all; item; item = item->next)
                total += webkit_website_data_get_size(static_cast<WebKitWebsiteData*>(item->data), WEBKIT_WEBSITE_DATA_ALL);
            g_list_free_full(all, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
            request->sizes[id] = total;
            if (--request->remaining == 0)
                request->done(request->sizes);
        }, pending);
    }
}

void Browser::clearContainerData(uint32_t id, std::function<void()> done)
{
    auto* session = findContainer(id) ? this->session(false, false, id) : nullptr;
    if (!session) {
        if (done)
            done();
        return;
    }
    g_message("Summit: clearing container %u's website data", id);
    clearWebsiteDataOf(session, WEBKIT_WEBSITE_DATA_ALL, { }, { }, std::move(done));
}

// ---------------------------------------------------------------- temporary containers' lifetime

void Browser::scheduleTemporaryCheck()
{
    if (fQuitting || fProfile.temporaryContainers.empty())
        return;
    // A moment after the last change.
    if (fTemporaryCheck)
        g_source_remove(fTemporaryCheck);
    fTemporaryCheck = g_timeout_add_seconds(kTemporaryCheckSeconds, [](gpointer data) -> gboolean {
        auto* browser = static_cast<Browser*>(data);
        browser->fTemporaryCheck = 0;
        browser->removeUnusedTemporaryContainers();
        return G_SOURCE_REMOVE;
    }, this);
}

void Browser::removeUnusedTemporaryContainers()
{
    if (fQuitting || !fExtensions || !fExtensions->ready() || fProfile.temporaryContainers.empty())
        return;
    // What holds them: each window's tabs, the closed tabs that can be
    // reopened in them, and Safe Mode's kept session.
    std::vector<std::set<uint32_t>> held;
    for (auto& window : fWindows) {
        std::set<uint32_t> containers;
        for (auto& tab : window->tabs())
            if (tab->fContainer)
                containers.insert(tab->fContainer);
        held.push_back(std::move(containers));
    }
    std::set<uint32_t> closed;
    ForEachClosedTab(fProfile.closedSessions, [&](uint64_t key) {
        if (auto found = fClosedContainers.find(key); found != fClosedContainers.end())
            closed.insert(found->second.container);
    });
    held.push_back(std::move(closed));
    // The saved session holds its tabs' containers while it is not the
    // normal windows' (Safe Mode keeps it, a WebDriver run never writes it)
    // and while no normal window is open: running in the background, or
    // before the restored windows open at the start.
    const bool normalWindow = std::any_of(fWindows.begin(), fWindows.end(), [](auto& window) { return !window->isPrivate() && window->webApp().empty(); });
    for (const auto& window : fWindowsToRestore)
        held.emplace_back(window.containers.begin(), window.containers.end());
    if (fKeepSavedSession || fAutomation || !normalWindow) {
        std::set<uint32_t> kept;
        for (const auto& window : fProfile.windows)
            kept.insert(window.containers.begin(), window.containers.end());
        held.push_back(std::move(kept));
    }
    // And the downloads that need them.
    held.push_back(fDownloads->containers());
    const int64_t now = MonotonicSeconds();
    const std::vector<std::pair<uint32_t, int64_t>> made(fTemporaryMade.begin(), fTemporaryMade.end());
    const auto unused = summit::UnusedTemporaryContainers(fProfile.temporaryContainers, held, made, now, kTemporaryGraceSeconds);
    // One made a moment ago that no tab holds yet is looked at again.
    bool waiting = false;
    for (const auto& [id, when] : made)
        if (now - when < kTemporaryGraceSeconds && isTemporaryContainer(id) && std::find(unused.begin(), unused.end(), id) == unused.end())
            waiting = true;
    for (uint32_t id : unused) {
        g_message("Summit: removing temporary container %u", id);
        removeContainer(id);
    }
    if (waiting)
        scheduleTemporaryCheck();
}

void Browser::forgetContainerRecords(uint32_t id)
{
    fSinceLastVisit->forgetContainer(id);
    forgetContainers([id](uint32_t container) { return container == id; });
}

bool Browser::containerGone(uint32_t id) const
{
    return id && !findContainer(id);
}

void Browser::forgetContainers(const std::function<bool(uint32_t container)>& gone)
{
    std::erase_if(fClosedContainers, [&](const auto& entry) { return gone(entry.second.container); });
    std::erase_if(fAllowedContainerCertificates, [&](const auto& entry) { return gone(entry.first); });
    scriptcache::RemoveContainers(gone);
    if (!fProfile.ForgetContainers(gone))
        return;
    refreshSpaces();
    saveSoon();
    if (fExtensions)
        fExtensions->sessionsChanged();
}

void Browser::dropOfGoneContainers(std::vector<summit::PageRecord>& pages, Window* window)
{
    if (!std::erase_if(pages, [this](const auto& page) { return containerGone(summit::ContainerOf(page)); }))
        return;
    if (window && window->delegate())
        window->delegate()->notice("Not reopened: its container has been removed");
}

void Browser::dropClosedTabs(const std::function<bool(uint32_t container, int64_t closed)>& drop)
{
    bool changed = false;
    std::erase_if(fProfile.closedSessions, [&](ClosedSession& session) {
        auto gone = [&](uint64_t key) {
            auto found = fClosedContainers.find(key);
            if (found == fClosedContainers.end() || !drop(found->second.container, found->second.closed))
                return false;
            fClosedContainers.erase(found);
            changed = true;
            return true;
        };
        if (!session.window)
            return gone(session.id);
        std::erase_if(session.tabs, [&](const summit::PageRecord& tab) { return gone(tab.closedWindowTabID); });
        return session.tabs.empty();
    });
    if (!changed)
        return;
    saveSoon();
    if (fExtensions)
        fExtensions->sessionsChanged();
}

void Browser::expireClosedTemporaryTabs()
{
    if (fClosedTemporaryExpiry)
        g_source_remove(std::exchange(fClosedTemporaryExpiry, 0));
    const int64_t now = MonotonicSeconds();
    dropClosedTabs([&](uint32_t container, int64_t closed) {
        return isTemporaryContainer(container) && now - closed >= kClosedTemporaryTabSeconds;
    });
    // The next one to go.
    int64_t next = 0;
    ForEachClosedTab(fProfile.closedSessions, [&](uint64_t key) {
        auto found = fClosedContainers.find(key);
        if (found == fClosedContainers.end() || !isTemporaryContainer(found->second.container))
            return;
        const int64_t left = std::max<int64_t>(1, kClosedTemporaryTabSeconds - (now - found->second.closed));
        if (!next || left < next)
            next = left;
    });
    if (next && !fQuitting) {
        fClosedTemporaryExpiry = g_timeout_add_seconds(static_cast<unsigned>(next), [](gpointer data) -> gboolean {
            auto* browser = static_cast<Browser*>(data);
            browser->fClosedTemporaryExpiry = 0;
            browser->expireClosedTemporaryTabs();
            return G_SOURCE_REMOVE;
        }, this);
    }
    scheduleTemporaryCheck();
}

void Browser::rememberClosedContainers(bool window, const std::vector<uint32_t>& containers)
{
    if (fProfile.closedSessions.empty() || std::none_of(containers.begin(), containers.end(), [](uint32_t id) { return id != 0; }))
        return;
    const auto& session = fProfile.closedSessions.back();
    const int64_t now = MonotonicSeconds();
    if (window) {
        for (size_t i = 0; i < session.tabs.size() && i < containers.size(); ++i)
            if (containers[i])
                fClosedContainers[session.tabs[i].closedWindowTabID] = { containers[i], now };
    } else if (containers.front())
        fClosedContainers[session.id] = { containers.front(), now };
    // Those no longer in the list (at most 25 are kept) go here too.
    std::set<uint64_t> present;
    ForEachClosedTab(fProfile.closedSessions, [&](uint64_t key) { present.insert(key); });
    std::erase_if(fClosedContainers, [&](const auto& entry) { return !present.contains(entry.first); });
    if (std::any_of(containers.begin(), containers.end(), [this](uint32_t id) { return isTemporaryContainer(id); }))
        expireClosedTemporaryTabs();
}

void Browser::loadClosedContainers()
{
    const int64_t now = MonotonicSeconds();
    for (const auto& session : fProfile.closedSessions)
        for (const auto& tab : session.tabs)
            if (tab.closedPlace && tab.closedPlace->container)
                fClosedContainers[session.window ? tab.closedWindowTabID : session.id] = { tab.closedPlace->container, now };
    // A temporary container's are gone after a quit; a crash left them (#634).
    dropClosedTabs([this](uint32_t container, int64_t) { return isTemporaryContainer(container); });
}

uint32_t Browser::closedContainer(uint64_t key)
{
    auto found = fClosedContainers.find(key);
    if (found == fClosedContainers.end())
        return 0;
    const uint32_t container = found->second.container;
    fClosedContainers.erase(found);
    // One that is gone: none.
    return findContainer(container) ? container : 0;
}

void Browser::prepareTemporaryContainers()
{
    if (fProfile.temporaryContainers.empty() || !fExtensions || !fExtensions->ready())
        return;
    // The session to restore (or Safe Mode's, kept for later) keeps its
    // tabs' temporary containers: new ones, empty, under the same names.
    // A WebDriver run keeps the session it does not write for the next start.
    const bool keep = fSafeMode || fAutomation || fProfile.restoreSession;
    std::set<uint32_t> referenced;
    if (keep)
        for (const auto& window : fProfile.windows)
            referenced.insert(window.containers.begin(), window.containers.end());
    const auto old = std::exchange(fProfile.temporaryContainers, { });
    std::map<uint32_t, uint32_t> remap;
    for (uint32_t id : old) {
        remap[id] = 0;
        const Container* found = findContainer(id);
        if (!found)
            continue;
        const Container copy = *found;
        if (referenced.contains(id)) {
            std::string error;
            if (const uint32_t made = createContainer(copy.name, copy.color, copy.icon, &error)) {
                remap[id] = made;
                fProfile.temporaryContainers.push_back(made);
                fTemporaryMade[made] = MonotonicSeconds();
            } else
                g_warning("Summit: could not make temporary container \"%s\" again: %s", log::Private(copy.name), log::Private(error));
        }
        g_message("Summit: removing last run's temporary container %u", id);
        fProfile.temporaryContainers.push_back(id); // still one, until it is gone
        removeContainer(id);
    }
    for (auto& window : fProfile.windows)
        for (auto& container : window.containers)
            if (auto found = remap.find(container); found != remap.end())
                container = found->second;
    saveProfile();
    scheduleTemporaryCheck();
}

// ---------------------------------------------------------------- website rules

bool Browser::routedNavigation(Tab& tab, bool userStarted, bool redirect)
{
    // As air/OS's Containers::RoutedNavigation: the first navigation of a
    // tab a rule opened stays, so do its redirects and what the page does by
    // itself, until the user starts one.
    if (!tab.fRouted)
        return false;
    if (!tab.fRoutedSeen) {
        tab.fRoutedSeen = true;
        return true;
    }
    if (userStarted && !redirect) {
        tab.fRouted = tab.fRoutedSeen = false;
        return false;
    }
    return true;
}

bool Browser::routeToContainer(Tab& tab, const std::string& url, bool redirect, bool formSubmission, bool userStarted)
{
    if (tab.unrecorded() || tab.isTor() || !tab.window().webApp().empty() || fProfile.containerRules.empty())
        return false;
    summit::ContainerNavigation navigation;
    navigation.url = url;
    navigation.tabContainer = tab.fContainer;
    navigation.redirect = redirect;
    navigation.formSubmission = formSubmission;
    navigation.userStarted = userStarted;
    navigation.routed = routedNavigation(tab, userStarted, redirect);
    const auto route = summit::RouteContainerNavigation(fProfile.containerRules, navigation);
    const Container* container = findContainer(route.container);
    if (route.action == summit::ContainerRoute::Action::Stay || !container)
        return false;
    Window& window = tab.window();
    const uint32_t id = route.container;
    const uint64_t source = tab.fId;
    if (route.action == summit::ContainerRoute::Action::NotMoved) {
        // A form's data is not sent again without the user knowing: the
        // page stays, and the notice offers the address in the container.
        if (auto* delegate = window.delegate()) {
            const uint64_t windowId = window.id();
            delegate->actionNotice("This site opens in the container “" + container->name + "”, but a form was sent from here, so it stayed in this tab.",
                { { "Open in " + container->name, [windowId, source, id, url] {
                       auto& browser = Browser::shared();
                       for (auto& each : browser.fWindows) {
                           if (each->id() != windowId)
                               continue;
                           Tab* after = each->find(source);
                           if (Tab* opened = browser.openInContainer(*each, id, url, after, true))
                               opened->fRouted = true;
                           return;
                       }
                   } } });
        }
        return false;
    }
    // A page retrying it: the tab is open already; not loaded here either.
    const int64_t now = MonotonicSeconds();
    if (!userStarted && tab.fLastRoute && now - tab.fLastRoute < kRouteRetrySeconds)
        return true;
    tab.fLastRoute = now;
    g_message("Summit: containers: %s opens in container %u", log::Site(summit::ContainerRuleSite(url)), id);
    // The tab closes when it showed nothing yet (a new tab, a link from
    // another application).
    const bool blank = !tab.fCanGoBack && !tab.fCanGoForward
        && (tab.fCommittedPage.empty() || tab.fCommittedPage == url || tab.fCommittedPage == "about:blank" || tab.fCommittedPage == homeUrl());
    Tab& opened = window.newTab(url, &tab == window.selected(), &tab, 0, id);
    // Its loads stay in it until the user navigates in it, so rules that
    // send sites back and forth move a navigation once.
    opened.fRouted = true;
    // Not inside the page's own navigation decision.
    g_idle_add_once([](gpointer data) {
        std::unique_ptr<std::pair<uint64_t, bool>> call(static_cast<std::pair<uint64_t, bool>*>(data));
        auto& browser = Browser::shared();
        for (auto& window : browser.fWindows) {
            Tab* tab = window->find(call->first);
            if (!tab)
                continue;
            if (call->second) {
                // Not a closed tab to reopen: it showed nothing.
                tab->fUrl.clear();
                window->closeTabs({ tab->fId });
            } else {
                // The address field shows the tab's own page again.
                browser.changed(*tab, AddressChanged);
            }
            return;
        }
    }, new std::pair<uint64_t, bool>(source, blank));
    return true;
}

// ---------------------------------------------------------------- Safe Mode

bool Browser::takeSafeModeStart()
{
    if (!fSafeMode || fSafeModeTaken)
        return false;
    fSafeModeTaken = true;
    return true;
}

bool Browser::openLastSessionFirst()
{
    finishRestoring();
    // Safe Mode keeps the session until it is asked for.
    if (fAutomation || fKeepSavedSession || !sessionWindowOpener)
        return false;
    // The windows saveSession() saves.
    auto anyNormal = [this] {
        return std::any_of(fWindows.begin(), fWindows.end(), [](auto& w) { return !w->isPrivate() && w->webApp().empty() && !w->fSmall; });
    };
    if (anyNormal())
        return false;
    auto session = savedSession();
    if (session.empty())
        return false;
    fSessionTaken = true;
    openSessionWindows(std::move(session), false);
    return anyNormal();
}

bool Browser::openLastSessionWith(const std::string& startPage)
{
    if (!openLastSessionFirst())
        return false;
    // The start saved it with the session the last time, perhaps under the
    // address it leads to.
    for (const auto& window : fWindows)
        for (const auto& tab : window->tabs())
            if (tab->restorableURL() == startPage || summit::linkprivacy::SameSite(tab->restorableURL(), startPage))
                return true;
    if (auto* window = outsideWindow())
        window->newTab(startPage, false);
    return true;
}

Window* Browser::newNormalWindow()
{
    openWaitingSession();
    if (!windowFactory)
        return nullptr;
    fOpeningOrdinary = true;
    Window* window = windowFactory(false);
    fOpeningOrdinary = false;
    return window;
}

void Browser::savedSessionOpened()
{
    if (!fKeepSavedSession)
        return;
    fKeepSavedSession = false;
    saveSoon();
    scheduleTemporaryCheck();
}

void Browser::showSafeModeNotice(Window& window)
{
    auto* delegate = window.delegate();
    if (!fSafeMode || !delegate)
        return;
    const bool session = fKeepSavedSession && !fProfile.windows.empty();
    const bool extensionsOff = fExtensions && fExtensions->offForSafeMode();
    if (!session && !extensionsOff)
        return;
    std::string text = "Summit started in Safe Mode: ";
    if (extensionsOff)
        text += session ? "extensions are off and the last session was not restored." : "extensions are off.";
    else
        text += "the last session was not restored.";
    // Then what is still off, in the same window (or another normal one).
    const uint64_t windowId = window.id();
    auto again = [windowId] {
        auto& browser = Browser::shared();
        Window* shown = nullptr;
        for (auto& each : browser.fWindows) {
            if (each->id() == windowId)
                shown = each.get();
        }
        if (!shown)
            shown = browser.fFocused && !browser.fFocused->isPrivate() ? browser.fFocused : nullptr;
        if (shown)
            browser.showSafeModeNotice(*shown);
    };
    std::vector<WindowDelegate::NoticeAction> actions;
    if (session) {
        actions.push_back({ "Restore Last Session", [again] {
            auto& browser = Browser::shared();
            if (!browser.fKeepSavedSession)
                return;
            // The windows of the last session, beside the Safe Mode one; the
            // session is the windows open from now on.
            const auto windows = browser.openableSession();
            browser.fKeepSavedSession = false;
            browser.openSessionWindows(windows, false);
            browser.saveSoon();
            // The windows hold their temporary containers now.
            browser.scheduleTemporaryCheck();
            again();
        } });
    }
    if (extensionsOff) {
        actions.push_back({ "Turn Extensions Back On", [again] {
            auto& browser = Browser::shared();
            if (browser.fExtensions)
                browser.fExtensions->turnOnAfterSafeMode();
            again();
        } });
    }
    delegate->actionNotice(text, std::move(actions));
}

} // namespace summit::desktop
