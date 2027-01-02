#include "ExtensionCommands.h"
#include "Clearing.h"
#include "ExtensionDesk.h"
#include "Downloads.h"
#include <WebKit/WKArray.h>
#include <WebKit/WKMutableArray.h>
#include <WebKit/WKWebsiteDataStoreRef.h>
#include "ExtensionSidebar.h"
#include "ExtensionsWin.h"
#include "Extensions.h"
#include "MainThread.h"
#include "Preferences.h"
#include "core/Address.h"
#include "core/Commands.h"
#include "core/ExtensionArchiveInstall.h"
#include "core/Shortcuts.h"
#include <WebKit/WKPage.h>
#include <charconv>
#include <cmath>

extern "C" __declspec(dllimport) void WKSummitRemoveExtensionBrowsingData(WKWebsiteDataStoreRef, WKArrayRef kinds,
    WKArrayRef hosts, WKArrayRef excluded, double since, void* context, void (*done)(void*));

// What extensions ask of the browser (#946): ExtensionCommands.h, docs/extensions.md.
namespace summit::win {
namespace {
using json = nlohmann::json;
using Keys = ExtensionShortcutKeys;

// UIProcess/API/haiku/WebKitContext.h.
enum : int {
    OpenTab = 1, CloseTabs, ActivateTab, NavigateTab, ReloadTab, GoBack, GoForward, OpenWindow, CloseWindow,
    FocusWindow, SetWindowState, MoveTab, SetZoom, SetPinned, SetWindowFrame, History, BookmarksCommand, Search,
    BrowsingData, Sessions, DiscardTab, SetReader, DetectLanguage, Sidebar, DownloadsUI, DevTools, TabGroups, Favicon,
    Management, Tabs, ExtensionUI, Namespace
};

// A field is a list of values.
const json* first(const json& fields, const char* name)
{
    const auto it = fields.find(name);
    if (it == fields.end()) return nullptr;
    if (!it->is_array()) return &*it;
    return it->empty() ? nullptr : &it->front();
}

double number(const json& fields, const char* name, double fallback)
{
    const auto* value = first(fields, name);
    if (value && value->is_number()) return value->get<double>();
    if (value && value->is_string()) {
        const auto& text = value->get_ref<const std::string&>();
        int64_t result = 0;
        if (std::from_chars(text.data(), text.data() + text.size(), result).ec == std::errc()) return double(result);
    }
    return fallback;
}

// Ids of pages and windows are texts, as large as 64 bits. A window comes as {"target": id}.
uint64_t identifier(const json& value)
{
    if (value.is_object()) return value.contains("target") ? identifier(value["target"]) : 0;
    if (value.is_number_unsigned()) return value.get<uint64_t>();
    uint64_t result = 0;
    if (value.is_string()) {
        const auto& text = value.get_ref<const std::string&>();
        std::from_chars(text.data(), text.data() + text.size(), result);
    }
    return result;
}

uint64_t identifier(const json& fields, const char* name)
{
    const auto* value = first(fields, name);
    return value ? identifier(*value) : 0;
}

bool flag(const json& fields, const char* name, bool fallback = false)
{
    const auto* value = first(fields, name);
    return value && value->is_boolean() ? value->get<bool>() : fallback;
}

std::vector<json> all(const json& fields, const char* name)
{
    const auto it = fields.find(name);
    if (it == fields.end()) return {};
    return it->is_array() ? it->get<std::vector<json>>() : std::vector<json> { *it };
}

std::string addressOf(const std::string& url) { return url.empty() ? url : ResolveAddress(url).url; }

const char* statusOf(BrowserDataAnswer::Status status)
{
    return status == BrowserDataAnswer::Status::Ok ? "B_OK" : status == BrowserDataAnswer::Status::BadValue ? "B_BAD_VALUE" : "B_NOT_SUPPORTED";
}

class Store final : public ProfileStore {
public:
    explicit Store(Application& app) : fApp(app) { }
    void Read(const std::function<void(const Profile&)>& function) const override { function(fApp.profile); }
    void Change(Kind kind, const std::function<bool(Profile&)>& function) override
    {
        const auto pages = fApp.profile.history.size();
        if (!function(fApp.profile)) return;
        fApp.schedule();
        if (kind == Kind::Bookmarks) fApp.bookmarksChanged();
        else if (kind == Kind::History && fApp.profile.history.size() < pages) {
            forgetIcons();
            fApp.applyHardened();
        }
    }
    void ClearHistory() override { fApp.forgetHistory(); }

private:
    Application& fApp;
};

// The container an extension named (cookieStoreId), 0 for none.
uint32_t containerOf(const json& fields)
{
    const auto id = number(fields, "container", 0);
    return id > 0 && id <= UINT32_MAX ? uint32_t(id) : 0;
}
int commandOf(const json& fields) { return int(number(fields, "command", 0)); }

void setState(Window& window, const std::string& state)
{
    if (window.fullscreen != (state == "fullscreen")) window.toggleFullscreen();
    if (state == "minimized") ShowWindow(window.hwnd, SW_MINIMIZE);
    else if (state == "maximized") ShowWindow(window.hwnd, SW_MAXIMIZE);
    else if (state == "normal" && (IsIconic(window.hwnd) || IsZoomed(window.hwnd))) ShowWindow(window.hwnd, SW_RESTORE);
}

// In CSS pixels of the screen, as in Chrome; what is missing stays.
void setFrame(Window& window, const json& fields)
{
    const double left = number(fields, "left", NAN), top = number(fields, "top", NAN), width = number(fields, "width", NAN), height = number(fields, "height", NAN);
    RECT frame {};
    if ((std::isnan(left) && std::isnan(top) && std::isnan(width) && std::isnan(height)) || window.fullscreen) return;
    if (IsZoomed(window.hwnd) || IsIconic(window.hwnd)) ShowWindow(window.hwnd, SW_RESTORE);
    GetWindowRect(window.hwnd, &frame);
    const auto pixels = [&](double value, LONG now) { return std::isnan(value) ? int(now) : int(std::lround(std::clamp(value, -30000., 30000.) * window.dpi / 96)); };
    RECT wanted { pixels(left, frame.left), pixels(top, frame.top), 0, 0 };
    wanted.right = wanted.left + std::max(window.px(200), pixels(width, frame.right - frame.left));
    wanted.bottom = wanted.top + std::max(window.px(150), pixels(height, frame.bottom - frame.top));
    // Never out of reach.
    MONITORINFO monitor { sizeof(monitor) };
    if (GetMonitorInfoW(MonitorFromRect(&wanted, MONITOR_DEFAULTTONEAREST), &monitor)) {
        const auto& area = monitor.rcWork;
        OffsetRect(&wanted, std::clamp(wanted.left, area.left - (wanted.right - wanted.left) + window.px(100), area.right - window.px(100)) - wanted.left,
            std::clamp(wanted.top, area.top, area.bottom - window.px(50)) - wanted.top);
    }
    SetWindowPos(window.hwnd, nullptr, wanted.left, wanted.top, wanted.right - wanted.left, wanted.bottom - wanted.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

}

ExtensionCommands::ExtensionCommands(Application& app, Call call, std::function<void()> sync)
    : fApp(app), fCall(std::move(call)), fSync(std::move(sync))
{
    fBookmarks.Changes(app.profile.bookmarks);
}

Window* ExtensionCommands::windowNamed(const json& fields, const char* name) const
{
    const auto id = identifier(fields, name);
    for (const auto& window : fApp.windows)
        if (id && uint64_t(reinterpret_cast<uintptr_t>(window->hwnd)) == id && !window->privateMode && !window->closing) return window.get();
    return nullptr;
}

Window* ExtensionCommands::current() const
{
    const auto front = GetForegroundWindow();
    for (const auto& window : fApp.windows) if (window->hwnd == front && !window->privateMode && !window->closing) return window.get();
    return fApp.outsideWindow();
}

Tab* ExtensionCommands::tabNamed(uint64_t page) const
{
    if (!page) return nullptr;
    for (const auto& window : fApp.windows) {
        if (window->privateMode || window->closing) continue;
        for (const auto& tab : window->tabs) if (tab->extensionID() == page) return tab.get();
    }
    return nullptr;
}

void ExtensionCommands::respond(const std::string& id, const char* status, const std::vector<Tab*>& tabs, const std::string& error, const std::string& data)
{
    json request { { "op", "respond" }, { "identifier", id }, { "status", status }, { "error", error }, { "pages", json::array() } };
    for (const auto* tab : tabs)
        if (const auto page = tab ? tab->extensionID() : 0) request["pages"].push_back(std::to_string(page));
    if (!data.empty()) request["data"] = data;
    fCall(std::move(request), {});
}

void ExtensionCommands::run(const json& fields)
{
    const auto id = ExtensionField(fields, "identifier");
    const auto pages = all(fields, "page_identifier");
    auto* tab = pages.empty() ? nullptr : tabNamed(identifier(pages.front()));
    const auto missing = [&] { respond(id, "B_ENTRY_NOT_FOUND", {}, "The tab is not open."); };
    const auto done = [&] {
        fSync();
        respond(id, "B_OK");
    };
    switch (const int command = commandOf(fields)) {
    case OpenTab: {
        auto* window = windowNamed(fields, "window");
        if (!window || !window->webApp.empty()) window = current();
        if (!window) return respond(id, "B_ERROR", {}, "There is no browser window.");
        auto* made = window->open({ addressOf(ExtensionField(fields, "url")) }, flag(fields, "active", true), nullptr, tabNamed(identifier(fields, "opener_page_identifier")), containerOf(fields));
        if (made) made->placed = true;
        if (!made) return respond(id, "B_ERROR", {}, "The tab could not be opened.");
        if (!made->page) made->load(); // a tab behind the others: the answer names its page
        if (const int index = int(number(fields, "index", -1)); index >= 0) window->moveBy(*made, index - int(window->indexOf(made->id)));
        fSync();
        return respond(id, "B_OK", { made });
    }
    case CloseTabs: {
        std::map<Window*, std::vector<int64_t>> closing;
        for (const auto& page : pages) if (auto* one = tabNamed(identifier(page))) closing[&one->window].push_back(one->id);
        for (const auto& [window, ids] : closing) {
            // A window goes with its last tab.
            if (ids.size() >= window->tabs.size()) PostMessageW(window->hwnd, WM_CLOSE, 0, 0);
            else window->remove(ids);
        }
        return done();
    }
    case ActivateTab:
        if (!tab) return missing();
        // Several selected tabs are one here.
        if (fields.contains("highlight_tab") && !flag(fields, "highlight_tab"))
            return respond(id, "B_BAD_VALUE", {}, "Cannot unhighlight all tabs.");
        tab->window.showTab(tab->id);
        return done();
    case NavigateTab:
        if (!tab) return missing();
        tab->navigate(addressOf(ExtensionField(fields, "url")));
        return done();
    case ReloadTab:
        if (!tab) return missing();
        tab->reload(flag(fields, "bypass_cache"), LoadStart::Page);
        return done();
    case GoBack: case GoForward:
        if (!tab) return missing();
        if (!tab->page) tab->load();
        else if (command == GoBack) WKPageGoBack(tab->page);
        else WKPageGoForward(tab->page);
        return done();
    case MoveTab: {
        if (!tab) return missing();
        const int index = int(number(fields, "index", -1));
        const auto moved = tab->id;
        auto* target = windowNamed(fields, "target_window");
        if (target && target != &tab->window) {
            if (!target->takesTabsOf(tab->window)) return respond(id, "B_NOT_ALLOWED", {}, "The tab cannot move to that window.");
            fApp.moveToWindow(*tab, *target);
            tab = target->findTab(moved);
            if (!tab) return respond(id, "B_ERROR", {}, "The tab could not be moved to that window.");
        }
        auto& window = tab->window;
        window.moveBy(*tab, (index < 0 ? int(window.tabs.size()) - 1 : std::min(index, int(window.tabs.size()) - 1)) - int(window.indexOf(moved)));
        return done();
    }
    case SetZoom: {
        if (!tab) return missing();
        const double zoom = number(fields, "zoom", 0);
        tab->setZoom(zoom > 0 ? std::clamp(zoom, 0.25, 5.) : 1);
        return done();
    }
    case SetPinned:
        if (!tab) return missing();
        tab->window.pin(*tab, flag(fields, "pinned"));
        return done();
    case DiscardTab: {
        if (!tab && !pages.empty()) return missing();
        // Without a tab, the one behind the others that was used least recently.
        if (!tab)
            for (const auto& window : fApp.windows)
                if (!window->privateMode && !window->closing)
                    for (const auto& one : window->tabs)
                        if (one->page && !one->unrecorded() && !one->audible && !window->onScreen(*one) && (!tab || one->lastUsed < tab->lastUsed)) tab = one.get();
        if (!tab || tab->window.onScreen(*tab)) return respond(id, "B_NOT_ALLOWED", {}, "The tab cannot be unloaded while it is shown.");
        if (!tab->page) return respond(id, "B_OK", { tab });
        fApp.unloadIfIdle(tab->id, [this, id](Tab* gone) {
            if (!gone) return respond(id, "B_NOT_ALLOWED", {}, "The tab cannot be unloaded: it plays sound, is used for a call, or has text that was not sent.");
            gone->makePlaceholder(); // the answer names its page
            fSync();
            respond(id, "B_OK", { gone });
        });
        return;
    }
    case OpenWindow: case CloseWindow: case FocusWindow: case SetWindowState: case SetWindowFrame:
        return window(command, fields);
    default:
        return data(command, fields);
    }
}

void ExtensionCommands::window(int command, const json& fields)
{
    const auto id = ExtensionField(fields, "identifier");
    if (command == OpenWindow) {
        if (flag(fields, "private")) return respond(id, "B_NOT_ALLOWED", {}, "Extensions have no private windows on Windows.");
        const auto type = ExtensionField(fields, "type");
        const bool small = type == "popup" || type == "panel";
        const auto container = containerOf(fields);
        WindowSession session;
        session.tabs.push_back({});
        session.containers.push_back(container);
        auto* window = fApp.open(false, container ? &session : nullptr, false, small);
        if (!window) return respond(id, "B_ERROR", {}, "The window could not be opened.");
        std::vector<Tab*> made;
        for (const auto& url : all(fields, "url")) {
            const auto address = url.is_string() ? addressOf(url.get<std::string>()) : std::string();
            if (address.empty()) continue;
            if (made.empty()) {
                window->tab()->navigate(address);
                made.push_back(window->tab());
            } else if (!small) {
                made.push_back(window->open({ address }, false, nullptr, nullptr, container));
                if (!made.back()->page) made.back()->load();
            }
        }
        if (made.empty()) made.push_back(window->tab());
        setFrame(*window, fields);
        if (const auto state = ExtensionField(fields, "state"); !state.empty() && state != "normal") setState(*window, state);
        else SetForegroundWindow(window->hwnd);
        fSync();
        return respond(id, "B_OK", made);
    }
    auto* window = windowNamed(fields, "window");
    if (!window) return respond(id, "B_ENTRY_NOT_FOUND", {}, "No such window.");
    if (command == CloseWindow) {
        const auto handle = window->hwnd;
        SendMessageW(handle, WM_CLOSE, 0, 0);
        const bool stays = std::ranges::any_of(fApp.windows, [&](const auto& one) { return one->hwnd == handle && !one->closing; });
        return respond(id, stays ? "B_NOT_ALLOWED" : "B_OK", {}, stays ? "The window was not closed." : "");
    }
    if (command == FocusWindow) {
        if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
        SetForegroundWindow(window->hwnd);
    } else if (command == SetWindowState) setState(*window, ExtensionField(fields, "state"));
    else setFrame(*window, fields);
    fSync();
    respond(id, "B_OK");
}

void ExtensionCommands::data(int command, const json& fields)
{
    const auto id = ExtensionField(fields, "identifier");
    const auto method = ExtensionField(fields, "method");
    auto arguments = ExtensionField(fields, "arguments");
    if (arguments.empty()) arguments = "{}";
    switch (command) {
    case History: case BookmarksCommand: {
        Store store(fApp);
        const auto answer = command == History ? ExtensionHistoryCommand(store, method, arguments) : ExtensionBookmarksCommand(store, method, arguments);
        for (const auto& [kind, info] : answer.historyEvents) fCall({ { "op", "historyChanged" }, { "event", kind }, { "json", info } }, {});
        // Extensions hear of it before the answer, as in Chrome.
        if (answer.bookmarksChanged) bookmarksChanged();
        return respond(id, statusOf(answer.status), {}, answer.error, answer.data);
    }
    case Search: {
        const auto search = ExtensionSearchCommand(method, arguments);
        if (search.url.empty()) return respond(id, statusOf(search.answer.status), {}, search.answer.error, search.answer.data);
        auto* tab = tabNamed(identifier(fields, "page_identifier"));
        auto* window = search.disposition == "NEW_WINDOW" ? fApp.open(false) : tab ? &tab->window : current();
        if (!window) return respond(id, "B_ERROR", {}, "There is no browser window.");
        if (search.disposition == "NEW_TAB") window->open({ search.url });
        else (tab && &tab->window == window ? tab : window->tab())->navigate(search.url);
        fSync();
        return respond(id, "B_OK", {}, {}, "null");
    }
    case DetectLanguage: return respond(id, "B_OK", {}, {}, ExtensionDetectLanguageAnswer(ExtensionField(fields, "text")));
    case ExtensionUI:
        if (method == "openOptionsPage") {
            const auto settings = json::parse(arguments, nullptr, false);
            const auto url = settings.is_object() ? settings.value("url", std::string()) : std::string();
            auto* window = url.empty() ? nullptr : current();
            if (!window || !window->open({ url })) return respond(id, "B_NOT_ALLOWED", {}, "The extension options could not be opened.");
            fSync();
            return respond(id, "B_OK", {}, {}, "null");
        }
        if (method == "openShortcutSettings" || method.ends_with(".openShortcutSettings")) {
            showPreferences("shortcuts", "shortcuts-extensions");
            return respond(id, "B_OK", {}, {}, "null");
        }
        if (method.starts_with("omnibox.")) return respond(id, "B_OK", {}, {}, "null");
        break;
    case BrowsingData: {
        static const std::set<std::string> kinds { "appcache", "cache", "cacheStorage", "cookies", "indexedDB", "localStorage", "serviceWorkers" };
        if (method == "settings") {
            auto allowed = json::object(), selected = json::object();
            for (const char* kind : { "appcache", "cache", "cacheStorage", "cookies", "downloads", "fileSystems", "formData", "history",
                    "indexedDB", "localStorage", "passwords", "pluginData", "serviceWorkers", "webSQL" }) {
                allowed[kind] = kinds.contains(kind) || std::string_view(kind) == "history" || std::string_view(kind) == "formData";
                selected[kind] = false;
            }
            return respond(id, "B_OK", {}, {}, json { { "options", { { "since", 0 } } },
                { "dataToRemove", selected }, { "dataRemovalPermitted", allowed } }.dump());
        }
        if (method != "remove") break;
        const auto options = json::parse(arguments, nullptr, false);
        if (!options.is_object()) return respond(id, "B_BAD_VALUE", {}, "Invalid removal options.");
        auto list = adopt(WKMutableArrayCreate()), hosts = adopt(WKMutableArrayCreate()), excluded = adopt(WKMutableArrayCreate());
        bool history = false, forms = false;
        for (const auto& type : all(options, "types")) {
            if (type == "history") history = true;
            else if (type == "formData") forms = true;
            else if (type.is_string() && kinds.contains(type.get<std::string>()))
                WKArrayAppendItem(list.get(), wkString(wide(type.get<std::string>())).get());
            else return respond(id, "B_NOT_SUPPORTED", {}, "This kind of data cannot be cleared by an extension.");
        }
        for (const auto& [key, array] : { std::pair { "hosts", hosts.get() }, { "excludeHosts", excluded.get() } }) {
            for (const auto& host : all(options, key)) {
                if (!host.is_string() || host == "") return respond(id, "B_BAD_VALUE", {}, "Invalid host filter.");
                WKArrayAppendItem(array, wkString(wide(host.get<std::string>())).get());
            }
        }
        const double since = std::max(0., number(options, "since", 0)) / 1000;
        if (WKArrayGetSize(hosts.get()) || WKArrayGetSize(excluded.get())) {
            if (history || forms || since) return respond(id, "B_BAD_VALUE", {}, "Host filters require site data without a time range.");
        }
        if (since > double(std::time(nullptr)) + 1) return respond(id, "B_OK", {}, {}, "null");
        if (history) fApp.forgetHistory(int64_t(since));
        if (forms) fApp.forgetForms(int64_t(since));
        if (!WKArrayGetSize(list.get())) return respond(id, "B_OK", {}, {}, "null");
        fApp.clearBegins();
        // Of the containers too, as on the other desktops.
        const auto stores = fApp.storesForClearing();
        const auto each = afterAll(stores.size(), [id] {
            auto* app = Application::shared;
            if (!app) return;
            if (auto* commands = app->extensions ? app->extensions->commands() : nullptr)
                commands->respond(id, "B_OK", {}, {}, "null");
            app->clearEnds();
        });
        for (auto* store : stores)
            WKSummitRemoveExtensionBrowsingData(store, list.get(), hosts.get(), excluded.get(), since,
                new std::function<void()>(each), [](void* context) {
                    const std::unique_ptr<std::function<void()>> then(static_cast<std::function<void()>*>(context));
                    onMain([then = std::move(*then)] { then(); });
                });
        return;
    }
    case Sessions: {
        const auto options = json::parse(arguments, nullptr, false);
        if (!options.is_object()) return respond(id, "B_BAD_VALUE", {}, "Invalid session options.");
        if (method == "getRecentlyClosed") {
            const auto limit = size_t(std::clamp(number(options, "maxResults", 25), 0., 25.));
            auto list = json::array();
            const auto& closed = fApp.profile.closedSessions;
            for (auto it = closed.rbegin(); it != closed.rend() && list.size() < limit; ++it) list.push_back(ClosedSessionJSON(*it));
            return respond(id, "B_OK", {}, {}, list.dump());
        }
        if (method != "restore" && method != "forget") break;
        auto* window = current();
        if (method == "restore" && !window) return respond(id, "B_ERROR", {}, "There is no browser window.");
        if (options.contains("sessionId") && !options["sessionId"].is_string())
            return respond(id, "B_BAD_VALUE", {}, "Invalid session id.");
        auto closed = fApp.profile.TakeClosedSession(options.value("sessionId", ""));
        if (!closed) return respond(id, "B_BAD_VALUE", {}, "The closed session was not found.");
        fApp.schedule();
        fCall({ { "op", "sessionsChanged" } }, {});
        if (method == "forget") return respond(id, "B_OK", {}, {}, "null");
        closed->time = std::time(nullptr);
        const auto result = ClosedSessionJSON(*closed).dump();
        auto opened = window->reopenSession(std::move(*closed));
        if (opened.empty()) return respond(id, "B_ERROR", {}, "Could not reopen the session.");
        for (auto* tab : opened) tab->makePlaceholder();
        fSync();
        return respond(id, "B_OK", opened, {}, result);
    }
    case TabGroups: {
        const auto options = json::parse(arguments, nullptr, false);
        if (!options.is_object()) return respond(id, "B_BAD_VALUE", {}, "Invalid group options.");
        auto* window = windowNamed(fields, "window");
        std::vector<int64_t> tabs;
        for (const auto& page : all(fields, "page_identifier")) {
            auto* tab = tabNamed(identifier(page));
            if (!tab || (window && &tab->window != window)) return respond(id, "B_ENTRY_NOT_FOUND", {}, "The tab is not in this window.");
            window = &tab->window;
            tabs.push_back(tab->id);
        }
        if (!window) return respond(id, "B_ENTRY_NOT_FOUND", {}, "The window is not open.");
        auto& strip = window->strip;
        const auto group = int64_t(identifier(options, "groupId"));
        if (group && !strip.FindGroup(group)) return respond(id, "B_ENTRY_NOT_FOUND", {}, "The group does not exist.");
        std::string result = "null";
        if (method == "group" && !tabs.empty()) {
            window->changing("Group tabs");
            const auto made = strip.AddToGroup(tabs, group);
            if (!made) return respond(id, "B_ERROR", {}, "Could not group these tabs.");
            result = json { { "groupId", made } }.dump();
        } else if (method == "ungroup" && !tabs.empty()) {
            window->changing("Ungroup tabs");
            strip.Ungroup(tabs);
        } else if (group && method == "update") {
            window->changing("Edit group");
            if (options.contains("title") && options["title"].is_string()) strip.SetTitle(group, options["title"].get<std::string>());
            if (options.contains("color") && options["color"].is_string()) strip.SetColor(group, options["color"].get<std::string>());
            if (options.contains("collapsed") && options["collapsed"].is_boolean()) window->collapse(group, options["collapsed"].get<bool>());
        } else if (group && method == "move" && (!fields.contains("target_window") || windowNamed(fields, "target_window") == window)) {
            window->changing("Move group");
            const auto index = number(options, "index", -1);
            strip.MoveGroup(group, index < 0 ? strip.tabs.size() : size_t(std::min(index, double(strip.tabs.size()))));
        } else return respond(id, "B_BAD_VALUE", {}, "Unsupported group operation.");
        window->follow();
        fSync();
        return respond(id, "B_OK", {}, {}, result);
    }
    case Management: {
        // The list only; extensions are turned on, off and removed by hand.
        const auto wanted = json::parse(arguments, nullptr, false);
        const auto self = ExtensionField(fields, "extension_identifier");
        if (method == "getAll") return respond(id, "B_OK", {}, {}, fApp.extensions->management({}));
        if (method == "getSelf" || method == "get") {
            const auto name = method == "getSelf" ? self : wanted.is_object() && wanted.contains("id") && wanted["id"].is_string() ? wanted["id"].get<std::string>() : std::string();
            const auto info = name.empty() ? std::string() : fApp.extensions->management(name);
            if (info.empty()) return respond(id, "B_ENTRY_NOT_FOUND", {}, "Failed to find extension with id " + name + ".");
            return respond(id, "B_OK", {}, {}, info);
        }
        return respond(id, "B_NOT_SUPPORTED", {}, "management." + method + " is not supported on Windows.");
    }
    case Sidebar: {
        auto* window = windowNamed(fields, "window");
        if (!window) {
            const auto* tab = tabNamed(identifier(fields, "page_identifier"));
            window = tab ? &tab->window : current();
        }
        const auto answer = fApp.extensions->sidebars().command(window, ExtensionField(fields, "extension_identifier"), method, arguments);
        return respond(id, answer.status, {}, answer.error, answer.data);
    }
    case Namespace:
        if (ExtensionField(fields, "namespace") == "fontSettings" && method == "getFontList") return respond(id, "B_OK", {}, {}, ExtensionDesk::fonts());
        break;
    }
    respond(id, "B_NOT_SUPPORTED", {}, "This command is unavailable on Windows.");
}

void ExtensionCommands::historyVisited(const std::string& url)
{
    for (const auto& page : fApp.profile.history)
        if (page.url == url) {
            fCall({ { "op", "historyChanged" }, { "event", "visited" }, { "json", HistoryItemJSON(page).dump() } }, {});
            return;
        }
}

void ExtensionCommands::bookmarksChanged()
{
    for (const auto& event : fBookmarks.Changes(fApp.profile.bookmarks))
        fCall({ { "op", "bookmarksChanged" }, { "event", event.kind }, { "id", std::to_string(event.id) }, { "json", event.info.dump() } }, {});
}

json ExtensionCommands::menus()
{
    auto reply = fCall({ { "op", "contextMenuItems" } }, {});
    const auto it = reply.find("menus");
    return it != reply.end() && it->is_array() ? *it : json::array();
}

void ExtensionCommands::chooseMenuItem(uint64_t token)
{
    if (token) fCall({ { "op", "performContextMenuItem" }, { "token", token } }, {});
}

// The keys of extensions' commands.

std::optional<Keys> extensionKeys(const MSG& msg)
{
    if (msg.message != WM_KEYDOWN && msg.message != WM_SYSKEYDOWN) return std::nullopt;
    Keys keys;
    const bool alt = GetKeyState(VK_MENU) < 0, ctrl = GetKeyState(VK_CONTROL) < 0;
    if (typesCharacter(msg)) return std::nullopt;
    keys.modifiers = (ctrl ? unsigned(Keys::Command) : 0) | (alt ? unsigned(Keys::Control) : 0) | (GetKeyState(VK_SHIFT) < 0 ? unsigned(Keys::Shift) : 0);
    const auto key = unsigned(msg.wParam);
    if (key >= 'A' && key <= 'Z') keys.key = key + 32;
    else if (key >= '0' && key <= '9') keys.key = key;
    else if (key >= VK_F1 && key <= VK_F19) keys.key = Keys::F1 + (key - VK_F1);
    else switch (key) {
    case VK_OEM_COMMA: keys.key = ','; break;
    case VK_OEM_PERIOD: keys.key = '.'; break;
    case VK_SPACE: keys.key = ' '; break;
    case VK_INSERT: keys.key = Keys::Insert; break;
    case VK_DELETE: keys.key = Keys::Delete; break;
    case VK_HOME: keys.key = Keys::Home; break;
    case VK_END: keys.key = Keys::End; break;
    case VK_PRIOR: keys.key = Keys::PageUp; break;
    case VK_NEXT: keys.key = Keys::PageDown; break;
    case VK_UP: keys.key = Keys::Up; break;
    case VK_DOWN: keys.key = Keys::Down; break;
    case VK_LEFT: keys.key = Keys::Left; break;
    case VK_RIGHT: keys.key = Keys::Right; break;
    case VK_MEDIA_NEXT_TRACK: keys.key = Keys::MediaNextTrack; break;
    case VK_MEDIA_PLAY_PAUSE: keys.key = Keys::MediaPlayPause; break;
    case VK_MEDIA_PREV_TRACK: keys.key = Keys::MediaPrevTrack; break;
    case VK_MEDIA_STOP: keys.key = Keys::MediaStop; break;
    default: return std::nullopt;
    }
    return keys;
}

std::wstring extensionKeysText(const Keys& keys) { return wide(ExtensionShortcutLabel(keys, "Ctrl", "Alt")); }

std::string ExtensionCommands::usedBy(const Application& app, const Keys& keys)
{
    // The person's own keys for Summit's commands count (#642).
    if (keys.modifiers & Keys::Command) {
        auto name = ExtensionShortcutText(keys);
        name = name.substr(name.rfind('+') + 1);
        shortcuts::Keys own;
        own.shift = keys.modifiers & Keys::Shift;
        own.option = keys.modifiers & Keys::Control;
        own.key = name == "Comma" ? "," : name == "Period" ? "." : name;
        const auto text = shortcuts::Normalize(shortcuts::Format(own));
        if (const auto command = shortcuts::CommandKeptFromExtensions(app.profile.shortcuts, text); commandNumber(command))
            if (const auto* known = commands::Find(command)) return std::string(known->label);
        if (const auto kept = shortcuts::Protected(text); !kept.empty()) return std::string(kept);
    }
    // Those that no command of the registry has (Window::key), and editing.
    constexpr const char* fixed = "one of its own commands";
    const auto is = [&](unsigned modifiers, std::string_view list) { return keys.modifiers == modifiers && keys.key < 0x100 && list.find(char(keys.key)) != list.npos; };
    if (is(Keys::Command, "acvxzyltwnrfpg0123456789") || is(Keys::Command | Keys::Shift, "zv") || is(Keys::Control, "dfex123456789 ")) return fixed;
    if (keys.modifiers == Keys::Control && (keys.key == Keys::Left || keys.key == Keys::Right || keys.key == Keys::Home || keys.key == Keys::F1 + 3)) return fixed;
    return {};
}

void ExtensionCommands::refreshKeys(std::function<void()> done)
{
    fCall({ { "op", "commands" } }, [this, done = std::move(done)](const json& reply) {
        std::vector<ExtensionCommandBinding> list;
        if (const auto it = reply.find("command"); it != reply.end() && it->is_array())
            for (const auto& message : *it) {
                if (!message.is_object() || !message.contains("fields")) continue;
                const auto& one = message.at("fields");
                ExtensionCommandBinding binding;
                binding.extension = ExtensionField(one, "extension_identifier");
                binding.extensionName = ExtensionField(one, "extension_name");
                binding.command = ExtensionField(one, "name");
                binding.description = ExtensionField(one, "description");
                binding.shortcut = ExtensionField(one, "shortcut");
                binding.suggested = ExtensionField(one, "suggested_shortcut");
                list.push_back(std::move(binding));
            }
        ResolveExtensionShortcuts(list, [this](const auto& keys) { return usedBy(fApp, keys); });
        fKeys = std::move(list);
        if (done) done();
    });
}

bool ExtensionCommands::pressed(Window& window, const MSG& msg)
{
    if (fKeys.empty() || window.unrecorded()) return false;
    const auto keys = extensionKeys(msg);
    const auto* found = keys ? FindExtensionShortcut(fKeys, *keys) : nullptr;
    if (!found) return false;
    fCall({ { "op", "performCommand" }, { "extension", found->extension }, { "command", found->command },
        { "window", std::to_string(reinterpret_cast<uintptr_t>(window.hwnd)) } }, {});
    return true;
}

void ExtensionCommands::setKeys(const ExtensionCommandBinding& command, const std::optional<std::string>& keys, std::function<void(const std::wstring&)> done)
{
    json request { { "op", "setCommandShortcut" }, { "extension", command.extension }, { "command", command.command } };
    if (keys) request["shortcut"] = *keys;
    fCall(std::move(request), [this, done = std::move(done)](const json& reply) {
        const auto error = ExtensionReplySucceeded(reply) ? std::wstring() : L"The keys could not be changed: " + wide(DisplayText(ExtensionReplyError(reply), 300));
        refreshKeys([done, error] { done(error); });
    });
}
}
