#include "Containers.h"
#include "OwnPages.h"
#include "Clearing.h"
#include "Downloads.h"
#include "ExtensionsWin.h"
#include "MainThread.h"
#include "PictureInPicture.h"
#include "Preferences.h"
#include "SinceLastVisit.h"
#include "SiteWarnings.h"
#include "core/ContainerRules.h"
#include "core/Pins.h"
#include <WebKit/WKPagePrivate.h>
#include <WebKit/WKString.h>
#include <WebKit/WKURL.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>

// Containers (#1032) as the other desktops have them (linux/common/
// Containers.cpp): temporary ones, the one new tabs open in, and the sites that
// always open in one. docs/windows.md.
extern "C" __declspec(dllimport) bool WKSummitWebsiteDataStoreUseOwnNetworkProcess(WKWebsiteDataStoreRef);

namespace summit::win {
using nlohmann::json;

namespace {
// A closed tab of a temporary container can come back in it this long, and one
// that was just made stays although no tab holds it yet.
constexpr int64_t kClosedSeconds = 120, kGraceSeconds = 10;
// The look at them after a tab closed: one that moves to another window is
// held again by then.
constexpr unsigned kCheckSeconds = 3;
// A page that keeps going to a site that opens elsewhere: once in this time.
constexpr int64_t kAgainSeconds = 10;

// engine/windows/platform/ExtensionsWin.h; an older engine has none of these.
using CreateStore = WKWebsiteDataStoreRef (*)(const char* directory, uint32_t container);
using SetContainers = bool (*)(const char* directory, WKWebsiteDataStoreRef (*factory)(uint32_t, void*), void* context);
using Attach = bool (*)(WKWebsiteDataStoreRef, bool attach);
CreateStore createStore;
SetContainers setContainers;
Attach attach;

bool findFunctions()
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKWebsiteDataStoreGetTypeID), &engine);
    if (!engine) return false;
    createStore = reinterpret_cast<CreateStore>(GetProcAddress(engine, "WKSummitCreateContainerStore"));
    setContainers = reinterpret_cast<SetContainers>(GetProcAddress(engine, "WKSummitExtensionsSetContainers"));
    attach = reinterpret_cast<Attach>(GetProcAddress(engine, "WKSummitExtensionsAttachContainer"));
    return createStore && setContainers && attach;
}

int64_t now() { return int64_t(GetTickCount64() / 1000); }

// The container the engine answers with, or 0.
uint32_t request(const json& command)
{
    const auto response = adopt(WKSummitExtensionsCopyResponse(command.dump(-1, ' ', false, json::error_handler_t::replace).c_str()));
    const auto answer = response ? json::parse(utf8(string(response.get())), nullptr, false) : json();
    if (!answer.is_object()) return 0;
    const auto id = answer.find("container");
    return id != answer.end() && id->is_number_integer() && id->get<int64_t>() > 0 && id->get<int64_t>() <= UINT32_MAX ? id->get<uint32_t>() : 0;
}

std::string afterScheme(const std::string& url)
{
    const auto at = url.find("://");
    return at == url.npos ? url : url.substr(at + 3);
}

bool ordinary(const Window& window) { return !window.privateMode && !window.tor; }
// An off-the-record visit has a session of its own, and nothing notes its site.
bool ordinary(const Tab& tab) { return ordinary(tab.window) && !tab.unrecorded(); }

// The tab made after `before`, wherever it opened: a small window's opens in
// another one.
Tab* newest(Application& app, int64_t before)
{
    Tab* found = nullptr;
    for (const auto& window : app.windows)
        for (const auto& tab : window->tabs)
            if (tab->id > before && (!found || tab->id > found->id)) found = tab.get();
    return found;
}

// Names compare as the rules for links do: without regard to case.
bool same(const std::string& a, const std::string& b) { return !_wcsicmp(wide(a).c_str(), wide(b).c_str()); }
}

std::unique_ptr<Containers> Containers::start(Application& app)
{
    wchar_t off[4] {};
    if (GetEnvironmentVariableW(L"SUMMIT_CONTAINERS", off, DWORD(std::size(off))) == 1 && *off == L'0') return nullptr;
    if (!app.extensions || !findFunctions()) return nullptr;
    std::unique_ptr<Containers> made(new Containers(app));
    std::error_code ignored;
    fs::create_directories(made->folder, ignored);
    // The engine reads the list, or writes a new profile's.
    if (!setContainers(utf8(made->folder.wstring()).c_str(), [](uint32_t id, void* self) { return static_cast<Containers*>(self)->store(id); }, made.get()))
        return nullptr;
    made->load();
    return made;
}

Containers::Containers(Application& application)
    : app(application), folder(app.path.parent_path() / L"Containers")
{
}

Containers::~Containers()
{
    if (timer) KillTimer(nullptr, timer);
}

void Containers::load()
{
    std::string text;
    if (std::ifstream in(folder / L"containers.json", std::ios::binary); in) text.assign(std::istreambuf_iterator<char>(in), {});
    const auto read = json::parse(text, nullptr, false);
    const auto all = read.is_object() ? read.find("identities") : read.end();
    // Not readable just now: what is known stays.
    if (!read.is_object() || all == read.end() || !all->is_array()) return;
    list.clear();
    for (const auto& entry : *all) {
        if (!entry.is_object()) continue;
        const auto id = entry.find("id");
        if (id == entry.end() || !id->is_number_integer() || id->get<int64_t>() <= 0 || id->get<int64_t>() > UINT32_MAX || find(id->get<uint32_t>())) continue;
        const auto word = [&](const char* key, const char* otherwise) {
            const auto value = entry.find(key);
            return value != entry.end() && value->is_string() ? value->get<std::string>() : std::string(otherwise);
        };
        list.push_back({ id->get<uint32_t>(), word("name", ""), word("color", "blue"), word("icon", "circle") });
    }
}

const Containers::Container* Containers::find(uint32_t id) const
{
    const auto found = std::ranges::find(list, id, &Container::id);
    return id && found != list.end() ? &*found : nullptr;
}

bool Containers::temporary(uint32_t id) const
{
    return id && std::ranges::find(app.profile.temporaryContainers, id) != app.profile.temporaryContainers.end();
}

uint32_t Containers::named(const std::string& name) const
{
    for (const auto& one : list)
        if (!name.empty() && same(one.name, name)) return one.id;
    return 0;
}

std::string Containers::pinName(uint32_t id) const
{
    const auto* one = temporary(id) ? nullptr : find(id);
    return one ? one->name : std::string();
}

uint32_t Containers::pinNumber(const std::string& name) const
{
    return ContainerNamed(name, lasting(), app.profile.earlierContainerNames);
}

ContainerNames Containers::lasting() const
{
    ContainerNames names;
    for (const auto& one : list)
        if (!temporary(one.id)) names[one.id] = one.name;
    return names;
}

uint32_t Containers::ofPin(const std::string& id) const
{
    const auto pin = app.profile.pins.find(id);
    return pin == app.profile.pins.end() ? 0 : ContainerOfPin(id, pin->second, app.profile.pinsWithoutContainer, [this](const std::string& name) { return pinNumber(name); });
}

uint32_t Containers::ofPinTab(const Tab& tab) const
{
    const auto pin = app.profile.pins.find(tab.pin);
    return tab.pin.empty() || pin == app.profile.pins.end() || !tab.window.mayPin(tab) ? tab.container
        : ContainerOfPinTab(tab.container, tab.containerMissing(), pin->second, ofPin(tab.pin));
}

void Containers::findAgain()
{
    for (size_t i = 0; i < app.windows.size(); ++i)
        for (size_t at = 0; at < app.windows[i]->tabs.size(); ++at)
            if (auto& tab = *app.windows[i]->tabs[at]; tab.containerMissing() && tab.containerAgain() && tab.warning && tab.warning->missingContainer) tab.leaveQuestion();
}

std::string Application::containerName(uint32_t id) const { return containers ? containers->pinName(id) : std::string(); }
uint32_t Application::containerNumber(const std::string& name) const { return containers ? containers->pinNumber(name) : 0; }
uint32_t Application::containerOfPin(const std::string& id) const { return containers ? containers->ofPin(id) : 0; }

// ---- Stores ----

WKWebsiteDataStoreRef Containers::store(uint32_t id)
{
    if (const auto found = made.find(id); found != made.end()) return found->second.get();
    // An extension's new one, whose event is still on its way.
    if (!find(id)) load();
    if (!find(id)) return nullptr;
    // The engine keeps its data in one folder, and names it for extensions.
    auto created = adopt(createStore(utf8((folder / std::to_wstring(id)).wstring()).c_str(), id));
    if (!created) return nullptr;
    auto* store = created.get();
    // Connections, TLS sessions and what servers said of theirs stay apart too.
    WKSummitWebsiteDataStoreUseOwnNetworkProcess(store);
    // Before attach, which asks for this very store.
    made.emplace(id, std::move(created));
    attach(store, true);
    app.applyProxy();
    app.applyTracking();
    return store;
}

std::vector<WKWebsiteDataStoreRef> Containers::stores() const
{
    std::vector<WKWebsiteDataStoreRef> all;
    for (const auto& [id, store] : made) all.push_back(store.get());
    return all;
}

uint32_t Containers::of(WKWebsiteDataStoreRef store) const
{
    for (const auto& [id, each] : made) if (each.get() == store) return id;
    return 0;
}

void Containers::each(const std::function<void(uint32_t, WKWebsiteDataStoreRef)>& call) const
{
    for (const auto& [id, store] : made) call(id, store.get());
}

std::vector<WKWebsiteDataStoreRef> Containers::storesWithData()
{
    // One that was never used gets no store by this.
    std::vector<uint32_t> known;
    for (const auto& one : list) known.push_back(one.id);
    std::error_code ignored;
    for (auto id : known)
        if (fs::exists(folder / std::to_wstring(id), ignored)) store(id);
    return stores();
}

void Containers::clearData(uint32_t id, std::function<void()> done)
{
    auto* data = store(id);
    if (!data || !removeSiteData({ data }, true, true, {}, done)) done();
}

// ---- The list ----

uint32_t Containers::create(const std::string& name, const std::string& color, const std::string& icon)
{
    if (name.empty()) return 0;
    const auto id = request({ { "op", "createContainer" }, { "name", name }, { "color", color }, { "icon", icon } });
    // Its event comes later; a tab can open in it at once.
    if (id) changed("created", id);
    return id;
}

uint32_t Containers::createTemporary()
{
    std::random_device random;
    std::string name;
    for (int attempt = 0; attempt < 20 && (name.empty() || named(name)); ++attempt) name = TemporaryContainerName(random());
    const auto id = create(name, TemporaryContainerColor(random()), kTemporaryContainerIcon);
    if (!id) return 0;
    madeAt[id] = now();
    app.profile.temporaryContainers.push_back(id);
    app.schedule();
    changed("updated", id);
    // Gone again if no tab opens in it.
    later(unsigned(kGraceSeconds) + 1);
    return id;
}

bool Containers::update(uint32_t id, const std::string& name, const std::string& color, const std::string& icon)
{
    if (!find(id)) return false;
    json command { { "op", "updateContainer" }, { "container", id } };
    if (!name.empty()) command["name"] = name;
    if (!color.empty()) command["color"] = color;
    if (!icon.empty()) command["icon"] = icon;
    if (!request(command)) return false;
    // A temporary one that the person changed stays.
    if (std::erase(app.profile.temporaryContainers, id)) {
        madeAt.erase(id);
        closedAt.erase(id);
        app.schedule();
    }
    changed("updated", id);
    return true;
}

void Containers::remove(uint32_t id)
{
    if (!id) return;
    if (request({ { "op", "removeContainer" }, { "container", id } }) || !find(id)) changed("removed", id);
}

void Containers::changed(const std::string& event, uint32_t id)
{
    const bool known = find(id);
    const auto before = lasting();
    load();
    if (NoteContainerNames(app.profile.earlierContainerNames, before, lasting())) app.schedule();
    // Its number can have been another's. create() tells before the event does.
    if (event == "created" && !known) {
        if (app.sinceLastVisit) app.sinceLastVisit->forgetContainer(id);
        if (app.profile.ForgetContainers([id](uint32_t container) { return container == id; })) app.schedule();
    }
    if (event == "removed" && !find(id)) {
        for (const auto& window : app.windows) {
            if (!ordinary(*window) || window->closing) continue;
            if (window->preview.tab && window->preview.tab->container == id) window->closePreview();
            std::vector<int64_t> closing;
            for (const auto& tab : window->tabs)
                if (tab->container == id) closing.push_back(tab->id);
            if (closing.empty()) continue;
            if (closing.size() == window->tabs.size()) window->open({}, true, nullptr, nullptr, 0u);
            window->remove(closing);
        }
        made.erase(id);
        app.fingerprintingGiven.erase(id);
        app.hardenedGiven.erase(id);
        forget(id);
    }
    resolveRules();
    findAgain();
    for (const auto& window : app.windows) {
        if (window->closing || !ordinary(*window)) continue;
        window->layout();
        window->invalidate();
    }
    refreshPreferences();
}

void Containers::forget(uint32_t id)
{
    auto& profile = app.profile;
    std::erase_if(profile.containerRules, [id](const ContainerRule& rule) { return rule.container == id; });
    if (profile.newTabContainer == int64_t(id)) profile.newTabContainer = kNewTabsNoContainer;
    const bool lasting = !std::erase(profile.temporaryContainers, id);
    // Its closed and cleaned tabs would open again outside it.
    profile.ForgetContainers([id](uint32_t container) { return container == id; });
    if (app.sinceLastVisit) app.sinceLastVisit->forgetContainer(id);
    if (app.ownHistories) app.ownHistories->Removed(id);
    madeAt.erase(id);
    closedAt.erase(id);
    // Its tabs were in the file, and are in the copy beside it.
    if (lasting) app.scheduleRemoval();
    else app.schedule();
    if (app.cleanedPage) app.cleanedPage->changed();
}

// ---- Tabs ----

uint32_t Containers::forNewTab(const Window& window)
{
    if (const auto id = window.spaceContainer()) return id;
    const auto choice = app.profile.newTabContainer;
    return choice == kNewTabsTemporary ? createTemporary() : choice > 0 && choice <= UINT32_MAX ? known(uint32_t(choice)) : 0;
}

void Containers::setForNewTab(int64_t choice)
{
    if (choice != kNewTabsNoContainer && choice != kNewTabsTemporary && (choice < 0 || choice > UINT32_MAX || !find(uint32_t(choice)))) return;
    app.profile.newTabContainer = choice;
    app.schedule();
}

Tab* Containers::open(Window& window, int64_t choice, const std::string& url, Tab* opener, bool select)
{
    uint32_t id = 0;
    if (ordinary(window)) {
        if (choice == kNewTabsTemporary) {
            if (!(id = createTemporary())) {
                window.showToast(L"Summit could not make a temporary container.");
                return nullptr;
            }
        } else if (choice > 0 && choice <= UINT32_MAX) id = known(uint32_t(choice));
    }
    const auto before = Tab::newID();
    window.open({ url }, select, nullptr, opener, id);
    return newest(app, before);
}

// The tab goes on in another container, with the address alone: its back list
// belongs to the cookies it leaves.
void Containers::put(Tab& tab, uint32_t id, const std::string& url)
{
    auto& window = tab.window;
    const bool front = window.tab() == &tab && !window.editing && GetForegroundWindow() == window.hwnd;
    const bool load = tab.page || tab.failed || window.onScreen(tab);
    if (app.pip && app.pip->shows(tab)) app.pip->end();
    if (window.preview.source == tab.id) window.closePreview();
    tab.unload();
    tab.dropPlaceholder();
    const auto left = std::exchange(tab.container, id);
    tab.record.url = url;
    tab.record.sessionState.clear();
    tab.placed = true;
    tab.placedURL.clear();
    if (load) tab.navigate(url, true);
    if (front && tab.child) tab.focus();
    window.layout();
    window.invalidate();
    if (window.tab() == &tab) window.chrome();
    tabClosed(left);
    app.schedule();
}

void Containers::reopen(Tab& tab, int64_t choice)
{
    if (!ordinary(tab) || tab.record.url.empty() || choice == int64_t(tab.container)) return;
    uint32_t id = 0;
    if (choice == kNewTabsTemporary) {
        if (!(id = createTemporary())) return tab.window.showToast(L"Summit could not make a temporary container.");
    } else if (choice > 0 && !(id = known(uint32_t(choice)))) return;
    // A pinned tab's pin opens there from now on. A temporary container is
    // this tab's alone.
    const auto pin = tab.pin;
    const bool keeps = !pin.empty() && tab.window.mayPin(tab) && tab.window.tabOfPin(pin) == &tab && !temporary(id);
    // Out of one that this device does not have: an answer for it alone.
    const bool answer = !id && tab.containerMissing();
    if (keeps && (answer ? OpenPinWithoutContainer(app.profile, pin) : ForgetPinAnswer(app.profile, pin))) app.schedule();
    put(tab, id, tab.record.url);
    if (answer) return findAgain();
    if (keeps && tab.window.changePins([&](PinMap& pins, const auto&) {
            const auto found = pins.find(pin);
            if (found == pins.end()) return false;
            found->second.container = pinName(id);
            return true;
        })) app.pinsChanged();
}

// ---- Sites that always open in one ----

std::string Containers::site(const Tab& tab)
{
    return ordinary(tab) ? ContainerRuleSite(tab.record.url) : std::string();
}

uint32_t Containers::ruleOf(const Tab& tab) const
{
    const auto host = site(tab);
    for (const auto& rule : app.profile.containerRules)
        if (!host.empty() && rule.host == host) return known(rule.container);
    return 0;
}

bool Containers::setRule(const std::string& host, uint32_t id)
{
    const auto clean = ContainerRuleHost(host);
    // Not a temporary one: it would not last.
    if (clean.empty() || (id && (!find(id) || temporary(id))) || !SetContainerRule(app.profile.containerRules, clean, id)) return false;
    resolveRules();
    app.schedule();
    return true;
}

void Containers::alwaysOpenIn(Tab& tab, uint32_t id)
{
    const auto host = site(tab);
    if (host.empty()) return;
    setRule(host, id);
    // This page goes there now, as its next visits will.
    if (id && tab.container != id && ruleOf(tab) == id) reopen(tab, id);
}

void Containers::resolveRules()
{
    std::vector<NamedContainer> lasting;
    for (const auto& one : list)
        if (!temporary(one.id)) lasting.push_back({ one.id, one.name });
    if (ResolveContainerRules(app.profile.containerRules, lasting)) app.schedule();
}

bool Containers::route(Tab& tab, const std::string& url, bool redirect, bool form, bool byPerson, bool added, bool clickedBehind)
{
    auto& window = tab.window;
    if (!ordinary(tab) || app.profile.containerRules.empty()) return false;
    // The first page of a tab that a rule or the person put here stays, with
    // its redirects and what it does by itself, until the person goes on.
    bool stays = false;
    if (!added && tab.placed) {
        const auto place = afterScheme(url); // the engine may go on over https
        stays = tab.placedURL.empty() || tab.placedURL == place || !byPerson || redirect;
        if (!stays) tab.placed = false, tab.placedURL.clear();
        else if (tab.placedURL.empty()) tab.placedURL = place;
    }
    ContainerNavigation navigation;
    navigation.url = url;
    navigation.tabContainer = tab.container;
    navigation.redirect = redirect;
    navigation.formSubmission = form;
    navigation.userStarted = byPerson;
    navigation.routed = stays;
    const auto way = RouteContainerNavigation(app.profile.containerRules, navigation);
    const auto* target = find(way.container);
    if (way.action == ContainerRoute::Action::Stay || !target) return false;
    const auto to = way.container;
    const auto id = tab.id;
    if (way.action == ContainerRoute::Action::NotMoved) {
        // What the form sends is not sent a second time without being asked.
        onMain([id, url, to] {
            auto* tab = tabWithID(id);
            const auto* self = Application::shared ? Application::shared->containers.get() : nullptr;
            const auto* target = self ? self->find(to) : nullptr;
            if (!tab || !target || tab->window.closing) return;
            const auto name = wide(DisplayText(target->name, 60));
            tab->window.showToast(L"This site opens in the container “" + name + L"”, but a form was sent from here, so it stayed in this tab.",
                L"Open in " + name, [id, url, to] {
                    auto* tab = tabWithID(id);
                    auto* self = Application::shared ? Application::shared->containers.get() : nullptr;
                    if (!tab || !self) return;
                    if (auto* opened = self->open(tab->window, to, url, tab)) opened->placed = true;
                });
        });
        return false;
    }
    // A page that tries again: its tab is open, and nothing loads here.
    if (!byPerson && tab.movedAt && now() - tab.movedAt < kAgainSeconds) return true;
    tab.movedAt = now();
    const bool previewed = window.preview.tab.get() == &tab;
    // A new tab, or one for a link of another program, has shown nothing yet:
    // it goes on there itself.
    const auto shown = tab.arrivedURL();
    const bool blank = !added && !previewed && (shown.empty() || shown == "about:blank")
        && !(tab.page && (WKPageCanGoBack(tab.page) || WKPageCanGoForward(tab.page)));
    const bool behind = added ? clickedBehind : !previewed && window.tab() != &tab;
    if (added && behind) window.lastClick = {};
    // Not inside the engine's question about this page.
    onMain([id, url, to, blank, behind] {
        auto* tab = tabWithID(id);
        auto* self = Application::shared ? Application::shared->containers.get() : nullptr;
        if (!tab || !self || tab->window.closing) return;
        if (blank) return self->put(*tab, to, url);
        // The preview closes with this, and its tab.
        if (auto* opened = self->open(tab->window, to, url, tab, !behind)) opened->placed = true;
    });
    return true;
}

// ---- How long temporary ones last ----

void Containers::later(unsigned seconds)
{
    if (timer) KillTimer(nullptr, timer);
    timer = SetTimer(nullptr, 0, seconds * 1000, [](HWND, UINT, UINT_PTR id, DWORD) {
        KillTimer(nullptr, id);
        auto* self = Application::shared ? Application::shared->containers.get() : nullptr;
        if (!self || self->timer != id) return;
        self->timer = 0;
        self->check();
    });
}

void Containers::tabClosed(uint32_t id)
{
    if (!temporary(id)) return;
    closedAt[id] = now();
    later(kCheckSeconds);
}

void Containers::dropClosed(const std::function<bool(uint32_t)>& gone)
{
    bool changed = false;
    std::erase_if(app.profile.closedSessions, [&](ClosedSession& session) {
        const auto count = std::erase_if(session.tabs, [&](const PageRecord& page) { return page.closedPlace && page.closedPlace->container && gone(page.closedPlace->container); });
        changed |= count > 0;
        return count && session.tabs.empty();
    });
    if (changed) app.schedule();
}

void Containers::check()
{
    auto& temporaries = app.profile.temporaryContainers;
    if (temporaries.empty()) return;
    const auto time = now();
    std::erase_if(closedAt, [&](const auto& entry) { return time - entry.second >= kClosedSeconds; });
    std::erase_if(madeAt, [&](const auto& entry) { return time - entry.second > kGraceSeconds; });
    dropClosed([&](uint32_t id) { return temporary(id) && !closedAt.contains(id); });
    // What holds them: tabs, closed tabs, downloads that run, and the session
    // that is saved as long as its windows are not open.
    std::vector<std::set<uint32_t>> held(2);
    bool open = false;
    for (const auto& window : app.windows) {
        if (!ordinary(*window) || window->closing) continue;
        open |= !window->compact;
        for (const auto& tab : window->tabs) held[0].insert(tab->container);
        if (window->preview.tab) held[0].insert(window->preview.tab->container);
    }
    for (const auto& [id, when] : closedAt) held[0].insert(id);
    if (app.downloads)
        for (const auto& item : app.downloads->items())
            if (item->active()) held[1].insert(item->record.container);
    if (!open || app.sessionWaits || app.restoring)
        for (const auto& window : app.profile.windows) held.push_back({ window.containers.begin(), window.containers.end() });
    const std::vector<std::pair<uint32_t, int64_t>> fresh(madeAt.begin(), madeAt.end());
    for (auto id : UnusedTemporaryContainers(temporaries, held, fresh, time, kGraceSeconds)) remove(id);
    // Again when the next one may go; nothing says when a download ends.
    int64_t next = std::ranges::any_of(temporaries, [&](auto id) { return held[1].contains(id); }) ? 60 : 0;
    const auto at = [&](int64_t left) { next = next ? std::min(next, left) : left; };
    for (const auto& [id, when] : closedAt) at(kClosedSeconds - (time - when));
    for (const auto& [id, when] : madeAt) at(kGraceSeconds + 1 - (time - when));
    if (next) later(unsigned(std::max<int64_t>(1, next)));
}

void Containers::prepareTemporary()
{
    auto& profile = app.profile;
    // A crash left them: nothing of last time's opens again in its container.
    dropClosed([this](uint32_t id) { return temporary(id); });
    std::set<uint32_t> used;
    if (profile.restoreSession)
        for (const auto& window : profile.windows) used.insert(window.containers.begin(), window.containers.end());
    const auto old = std::exchange(profile.temporaryContainers, {});
    if (old.empty()) return;
    std::map<uint32_t, uint32_t> instead;
    for (auto id : old) {
        instead[id] = 0;
        const auto* found = find(id);
        if (!found) continue;
        // Empty ones under the same names.
        if (const auto copy = *found; used.contains(id))
            if (const auto created = create(copy.name, copy.color, copy.icon)) {
                instead[id] = created;
                profile.temporaryContainers.push_back(created);
                madeAt[created] = now();
            }
        remove(id);
    }
    for (auto& window : profile.windows)
        for (auto& id : window.containers)
            if (const auto found = instead.find(id); found != instead.end()) id = found->second;
    // At once: a new one that the profile does not know as temporary would stay.
    app.save();
    later(unsigned(kGraceSeconds) + 1);
}

} // namespace summit::win
