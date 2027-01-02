// The debugging server's tools on Windows (docs/mcp.md, #738), named as on
// Linux. They run on the server's threads; mcpx::sync and onMainWait take the
// steps that need the browser to its main thread.
#include "Processes.h"
#include "Mcp.h"
#include "Containers.h"
#include "Extensions.h"
#include "Script.h"
#include "core/ContentBlockerService.h"
#include "core/McpAgent.h"
#include "core/Tor.h"
#include "core/Zoom.h"
#include "core/SpaceLock.h"
#include <chrono>
#include <cmath>
#include <cwctype>
#include <map>
#include <thread>
#include <objbase.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <wincodec.h>
#include <WebKit/WKPagePrivate.h>

namespace summit::win {
namespace {
using namespace mcpx;
using mcp::Schema;
using mcp::ToolError;
using mcp::ToolResult;
using mcp::StringArgument;
using mcp::IntegerArgument;
using mcp::NumberArgument;
using mcp::BooleanArgument;

constexpr const char* kTab = "Tab id (empty: the front window's shown tab).";
constexpr const char* kNoPage = "The tab has no page (the start page, or not loaded): select it or navigate first.";
constexpr const wchar_t* kWorld = L"SummitMcp";

void pause(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

// ---- Tabs ----

Json describe(const Tab& tab)
{
    const auto& window = tab.window;
    const auto* entry = window.strip.Find(tab.id);
    Json info { { "id", tabName(tab) }, { "url", tab.record.url }, { "title", utf8(label(tab)) }, { "selected", window.tab() == &tab },
        { "loading", tab.loading }, { "pinned", entry && entry->pinned }, { "audio", tab.audible }, { "muted", tab.muted },
        { "zoom", tab.zoom }, { "reader", tab.readerActive }, { "has_page", tab.page != nullptr }, { "on_screen", window.onScreen(tab) && !window.minimized } };
    if (window.spacesOn()) {
        info["space"] = window.spaceOf(tab).id;
        info["in_strip"] = window.inStrip(tab);
    }
    if (window.app.containers) info["container"] = tab.container;
    if (tab.failed) info["error"] = utf8(tab.failureText());
    if (tab.page) info["web_process"] = WKPageGetProcessIdentifier(tab.page);
    if (tab.loading) info["progress"] = tab.progress;
    if (entry && entry->pinned) info["pin_target"] = tab.pinTarget;
    if (entry && entry->group) info["group"] = entry->group;
    if (const auto* tiling = window.tilingOf(tab.id)) {
        Json lines = Json::array();
        for (const auto& line : tiling->lines) {
            Json tiles = Json::array();
            for (const auto id : line)
                if (const auto* tile = window.findTab(id)) tiles.push_back(tabName(*tile));
            lines.push_back(std::move(tiles));
        }
        info["tiling"] = { { "lines", lines }, { "columns", tiling->columns }, { "arrangement", TileArrangementName(tiling->arrangement) },
            { "shown", window.shownTiling() == tiling } };
    }
    return info;
}

// What a person's typed address or words lead to.
std::string addressFor(const Window& window, const std::string& text)
{
    const auto typed = Trim(text);
    if (typed.empty()) throw ToolError("Give an address.");
    if (const auto onion = tor::OnionAddress(typed)) {
        if (!window.tor) throw ToolError("Onion sites open only in a Tor window.");
        return *onion;
    }
    const auto address = window.resolve(typed);
    if (address.url.empty()) throw ToolError(address.error.empty() ? "That is no address." : address.error);
    if (address.url.starts_with("javascript:")) throw ToolError("Use evaluate for scripts.");
    std::string ignored;
    return window.typedAddress(address, ignored);
}

void load(Tab& tab, const std::string& url)
{
    if (tab.window.tab() == &tab) tab.window.navigate(url);
    else tab.navigate(url);
}

Window* windowWith(int64_t id)
{
    for (const auto& window : Application::shared->windows)
        if (window->id == id && !window->closing) {
            if (!reachable(*window)) throw ToolError("That window is private (Settings > Developer).");
            return window.get();
        }
    throw ToolError("There is no window " + std::to_string(id) + " (tabs lists them).");
}

void addTabTools(mcp::Server& server)
{
    server.Add({ "summit_info", "Summit's version, profile and process, and this server's settings.", Schema(), [](const Json&) {
        return ToolResult::Data(sync([] {
            const auto& app = *Application::shared;
            size_t windows = 0, tabs = 0;
            for (const auto& window : app.windows)
                if (reachable(*window)) ++windows, tabs += size_t(std::ranges::count_if(window->tabs, [](const auto& tab) { return !tab->lockedAway(); }));
            return Json { { "version", utf8(SUMMIT_WVERSION) }, { "commit", SUMMIT_COMMIT }, { "platform", "windows" }, { "pid", GetCurrentProcessId() },
                { "profile", utf8(app.path.parent_path().wstring()) }, { "windows", windows }, { "tabs", tabs },
                // Older engines run the tools' scripts in the page's own world.
                { "isolated_world", ownWorlds() },
                { "mcp", { { "port", app.profile.mcpPort }, { "local_only", app.profile.mcpLocalOnly }, { "private_windows", app.profile.mcpPrivateWindows } } } };
        }));
    } });

    server.Add({ "tabs", "The windows and their tabs: ids (\"WINDOW.TAB\" for the other tools), addresses, titles, loading, the shown tab. "
                         "Private windows only when Settings > Developer allows them.", Schema(), [](const Json&) {
        return ToolResult::Data(sync([] {
            const auto* front = frontWindow();
            Json windows = Json::array();
            for (const auto& window : Application::shared->windows) {
                if (!reachable(*window)) continue;
                Json tabs = Json::array();
                for (const auto& tab : window->tabs) if (!tab->lockedAway()) tabs.push_back(reachable(*tab) ? describe(*tab) : Json { { "id", tabName(*tab) }, { "offTheRecord", true } });
                // Pinned tabs that this window has not used yet: a tool that names one makes its tab.
                if (window->pinsOn())
                    for (const auto& place : window->app.placedPins())
                        if (const auto item = window->listed(window->pinKey(place.id)); item.key && !item.tab && !item.url.empty() && spacelock::MayShow(window->app.profile, place))
                            tabs.push_back({ { "id", std::to_string(window->id) + "." + std::to_string(item.key) }, { "url", item.url }, { "title", utf8(item.title) },
                                { "selected", false }, { "loading", false }, { "pinned", true }, { "pin_target", item.url }, { "has_page", false }, { "on_screen", false } });
                Json entry { { "id", window->id }, { "private", window->privateMode }, { "tor", window->tor }, { "active", window.get() == front }, { "tabs", std::move(tabs) } };
                if (window->preview.tab && reachable(*window->preview.tab)) entry["preview"] = { { "url", window->preview.tab->record.url }, { "title", window->preview.tab->record.title } };
                if (window->spacesOn()) {
                    Json spaces = Json::array();
                    for (const auto& each : Application::shared->spaces())
                        spaces.push_back({ { "id", each.id }, { "name", each.space.name }, { "icon", each.space.icon }, { "color", each.space.color },
                            { "active", each.id == window->activeSpace().id } });
                    entry["spaces"] = std::move(spaces);
                }
                windows.push_back(std::move(entry));
            }
            return windows;
        }));
    } });

    server.Add({ "open_tab", "Opens an address in a new tab (of the window given, else the front one). agent: the tab is this MCP session's "
                             "(in the background unless background is false) and closes when the session ends or the person stops it.",
        Schema().String("url", "The address (or words to search for).", true).Integer("window", "A window id from tabs.")
            .Boolean("background", "Leave the shown tab as it is.").Boolean("agent", "The session's own tab, closed with it.")
            .Integer("container", "A container's id (containers lists them), for a tab in it."),
        [](const Json& arguments) {
            const auto container = IntegerArgument(arguments, "container", 0, 0);
            const auto text = StringArgument(arguments, "url");
            const auto windowID = IntegerArgument(arguments, "window", 0, 0);
            const bool agent = BooleanArgument(arguments, "agent", false), background = BooleanArgument(arguments, "background", agent);
            const auto session = mcp::CurrentCaller().session;
            if (agent && session.empty()) throw ToolError("Agent tabs belong to an MCP session: the client sends Mcp-Session-Id.");
            return ToolResult::Data(sync([=] {
                auto* window = windowID ? windowWith(windowID) : frontWindow();
                if (!window) throw ToolError("There is no window; open_window opens one.");
                const auto* containers = window->app.containers.get();
                if (container && (window->privateMode || !containers || container > UINT32_MAX || !containers->find(uint32_t(container))))
                    throw ToolError(window->privateMode ? "Private windows have no containers." : "There is no such container.");
                const auto url = addressFor(*window, text);
                int64_t newest = 0;
                for (const auto& tab : window->tabs) newest = std::max(newest, tab->id);
                window->open({ url }, !background, nullptr, nullptr, uint32_t(container));
                Tab* added = nullptr;
                for (const auto& tab : window->tabs) if (tab->id > newest) added = tab.get();
                if (!added) throw ToolError("The tab could not be opened.");
                if (added->unloaded()) added->load();
                if (agent) mcp::Clients::Shared().AddAgentTab(session, tabName(*added), false);
                auto info = describe(*added);
                info["agent"] = agent;
                return info;
            }));
        }, false });

    if (Application::shared->containers)
        server.Add({ "containers", "The containers (tabs with cookies and site data of their own): id, name, colour, icon and whether it is temporary. "
                                   "open_tab's container opens a tab in one; tabs gives each tab's (0 for none).", Schema(), [](const Json&) {
            return ToolResult::Data(sync([] {
                Json list = Json::array();
                if (const auto* self = Application::shared->containers.get())
                    for (const auto& one : self->all())
                        list.push_back({ { "id", one.id }, { "name", one.name }, { "color", one.color }, { "icon", one.icon }, { "temporary", self->temporary(one.id) } });
                return list;
            }));
        } });

    server.Add({ "open_window", "Opens a new window, with an address.",
        Schema().String("url", "The address.").Boolean("private", "A private window (only when Settings > Developer allows them).")
            .Boolean("tor", "A private window with Tor (as private)."),
        [](const Json& arguments) {
            const auto text = StringArgument(arguments, "url");
            const bool tor = BooleanArgument(arguments, "tor", false), hidden = tor || BooleanArgument(arguments, "private", false);
            return ToolResult::Data(sync([=] {
                auto& app = *Application::shared;
                if (hidden && !app.profile.mcpPrivateWindows)
                    throw ToolError("Private windows are left to the person (Settings > Developer, Also in private and Tor windows).");
                auto* window = app.open(hidden, nullptr, tor);
                if (!window || !window->tab()) throw ToolError("The window could not be opened.");
                if (!text.empty()) load(*window->tab(), addressFor(*window, text));
                return describe(*window->tab());
            }));
        }, false });

    server.Add({ "navigate", "Loads an address in a tab, or goes back, forward, reloads or stops; waits for the load to finish (at most wait seconds).",
        Schema().String("tab", kTab).String("url", "The address to load.")
            .Enum("action", "Instead of url.", { "back", "forward", "reload", "reload_bypassing_cache", "stop" })
            .Integer("wait", "Seconds to wait for the load (0: do not wait; default 15)."),
        [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab"), text = StringArgument(arguments, "url"), action = StringArgument(arguments, "action");
            const auto wait = IntegerArgument(arguments, "wait", 15, 0, 120);
            if (text.empty() == action.empty()) throw ToolError("Give url or action.");
            const auto id = sync([=] {
                auto& tab = resolveTab(name);
                const auto page = tab.page;
                if (!text.empty()) load(tab, addressFor(tab.window, text));
                else if (!page && !tab.failed) throw ToolError(kNoPage);
                else if (action == "back" || action == "forward") {
                    const bool back = action == "back";
                    if (!page || !(back ? tab.canGoBack() : WKPageCanGoForward(page))) throw ToolError("There is no page to go " + action + " to.");
                    if (back && tab.coversPage()) tab.leaveWarning();
                    else if (back) WKPageGoBack(page);
                    else WKPageGoForward(page);
                } else if (action == "stop") {
                    tab.stop();
                } else if (tab.failed) load(tab, tab.record.url);
                else tab.reload(action != "reload", LoadStart::Page);
                return Json(tab.id);
            }).get<int64_t>();
            // The load starts on the main thread; then it is waited for.
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(wait);
            if (wait) pause(300);
            while (true) {
                const auto state = sync([id] {
                    const auto* tab = tabWithID(id);
                    if (!tab) throw ToolError("The tab went away.");
                    return describe(*tab);
                });
                if (!state.value("loading", false) || std::chrono::steady_clock::now() >= end) return ToolResult::Data(state);
                pause(200);
            }
        }, false });

    server.Add({ "tab_control", "Selects, closes, mutes, pins, zooms or unloads a tab, or puts it in a split view: tile it beside another tab "
                                "(with, side), untile it, end or arrange its split view, or turn follower mode on or off.",
        Schema().String("tab", kTab)
            .Enum("action", "What to do.", { "select", "close", "mute", "unmute", "pin", "unpin", "zoom", "discard", "tile", "untile", "end_tiling",
                "arrange", "follower_on", "follower_off" }, true)
            .Number("zoom", "For zoom: the level (1 is 100 %).").String("with", "For tile: the tab to put it beside.")
            .Enum("side", "For tile: which side of with (default right).", { "left", "right", "top", "bottom" })
            .Enum("arrangement", "For arrange.", { "side-by-side", "stacked", "grid" }),
        [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab"), action = StringArgument(arguments, "action"), with = StringArgument(arguments, "with"),
                side = StringArgument(arguments, "side"), arrangement = StringArgument(arguments, "arrangement");
            const auto zoom = NumberArgument(arguments, "zoom", 1);
            return ToolResult::Data(sync([=] {
                auto& tab = resolveTab(name);
                auto& window = tab.window;
                const auto tiled = [&] {
                    if (!window.tilingOf(tab.id)) throw ToolError("The tab is not in a split view.");
                };
                if (action == "select") {
                    window.selectTab(tab.id);
                    if (IsIconic(window.hwnd)) ShowWindow(window.hwnd, SW_RESTORE);
                    SetForegroundWindow(window.hwnd);
                } else if (action == "close") {
                    const Json answer { { "id", tabName(tab) }, { "closed", true } };
                    window.close(&tab);
                    return answer;
                } else if (action == "mute" || action == "unmute") window.mute(tab, action == "mute");
                else if (action == "pin" || action == "unpin") window.pin(tab, action == "pin");
                else if (action == "zoom") {
                    if (!tab.page) throw ToolError(kNoPage);
                    tab.setZoom(std::clamp(zoom, kMinimumZoom, kMaximumZoom));
                } else if (action == "discard") {
                    if (window.onScreen(tab)) throw ToolError("The tab is on screen: select another one first.");
                    tab.unload();
                    window.invalidate();
                } else if (action == "tile") {
                    auto& anchor = resolveTab(with);
                    if (&anchor.window != &window || &anchor == &tab) throw ToolError("Give another tab of the same window as with.");
                    window.tile(tab, anchor, side == "left" ? TileSide::Left : side == "top" ? TileSide::Top : side == "bottom" ? TileSide::Bottom : TileSide::Right);
                    if (!window.tilingOf(tab.id) || window.tilingOf(tab.id) != window.tilingOf(anchor.id)) throw ToolError("The tab does not fit there.");
                } else if (action == "untile") {
                    tiled();
                    window.untile(tab);
                } else if (action == "end_tiling") {
                    tiled();
                    window.endTiling(tab);
                } else if (action == "arrange") {
                    tiled();
                    const auto chosen = ParseTileArrangement(arrangement);
                    if (!chosen) throw ToolError("Give an arrangement.");
                    window.arrange(tab, *chosen);
                } else {
                    tiled();
                    window.setFollower(tab, action == "follower_on");
                }
                return describe(tab);
            }));
        }, false });
}

// ---- Scripts ----

// A script of Summit's in a tab's page: an expression whose value is text.
std::string runOwn(const std::string& name, const std::string& script)
{
    return onMainWait([=](auto reply, auto fail) {
        auto& tab = resolveTab(name);
        if (!tab.page) throw ToolError(kNoPage);
        askWorld(tab, kWorld, script, [=](Tab&, std::optional<std::string> answer) {
            if (answer) reply(*answer);
            else fail("The page did not run the script (it may be loading, or be no web page).");
        });
    }, 15000).get<std::string>();
}

Json parsed(const std::string& text)
{
    auto value = Json::parse(text, nullptr, false);
    if (!value.is_object()) throw ToolError("The page's answer was not understood: " + mcp::Truncate(text, 200));
    if (const auto error = value.find("error"); error != value.end()) throw ToolError(error->is_string() ? error->get<std::string>() : error->dump());
    return value;
}

constexpr const char* kLocate = R"JS((selector => {
let element = null;
try { element = document.querySelector(selector); } catch (e) { return JSON.stringify({ error: String(e) }); }
if (!element) return JSON.stringify({ error: 'No element matches ' + selector });
element.scrollIntoView({ block: 'center', inline: 'center', behavior: 'instant' });
const r = element.getBoundingClientRect();
return JSON.stringify({ x: r.left + r.width / 2, y: r.top + r.height / 2, width: r.width, height: r.height, tag: element.localName,
    text: (element.innerText || element.value || '').slice(0, 80) });
}))JS";

constexpr const char* kOutline = R"JS((() => {
const path = element => {
    const parts = [];
    for (let e = element; e && e.nodeType === 1 && parts.length < 5; e = e.parentElement) {
        if (e.id) { parts.unshift('#' + CSS.escape(e.id)); break; }
        const same = e.parentElement ? [...e.parentElement.children].filter(c => c.localName === e.localName) : [];
        parts.unshift(CSS.escape(e.localName) + (same.length > 1 ? ':nth-of-type(' + (same.indexOf(e) + 1) + ')' : ''));
    }
    return parts.join(' > ');
};
const elements = [];
for (const e of document.querySelectorAll('a[href], button, input, select, textarea, summary, [role=button], [onclick], [contenteditable=true]')) {
    const r = e.getBoundingClientRect(), style = getComputedStyle(e);
    if (!r.width || !r.height || style.visibility === 'hidden') continue;
    elements.push({ selector: path(e), tag: e.localName, type: e.type || undefined,
        text: (e.innerText || (e.type === 'password' ? '' : e.value) || e.getAttribute('aria-label') || e.title || e.placeholder || '').trim().slice(0, 80),
        href: typeof e.href === 'string' ? e.href : undefined, x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2),
        visible: r.bottom > 0 && r.top < innerHeight && r.right > 0 && r.left < innerWidth });
    if (elements.length === 400) break;
}
return JSON.stringify({ url: location.href, title: document.title, viewport: { width: innerWidth, height: innerHeight, scrollX, scrollY }, elements });
})())JS";

// ---- Input ----

struct Modifiers {
    bool control = false, shift = false, alt = false;
    bool take(const std::string& name)
    {
        if (name == "Ctrl" || name == "Control") control = true;
        else if (name == "Shift") shift = true;
        else if (name == "Alt") alt = true;
        else return false;
        return true;
    }
};

// The keys a message says are held are the thread's key state, for as long as
// the page's window takes the message.
class Held {
public:
    explicit Held(const Modifiers& keys)
    {
        GetKeyboardState(m_before);
        BYTE now[256];
        std::copy(std::begin(m_before), std::end(m_before), now);
        const auto set = [&](int either, int left, int right, bool down) {
            now[either] = now[left] = down ? 0x80 : 0;
            now[right] = 0;
        };
        set(VK_CONTROL, VK_LCONTROL, VK_RCONTROL, keys.control);
        set(VK_SHIFT, VK_LSHIFT, VK_RSHIFT, keys.shift);
        set(VK_MENU, VK_LMENU, VK_RMENU, keys.alt);
        SetKeyboardState(now);
    }
    ~Held() { SetKeyboardState(m_before); }
    Held(const Held&) = delete;

private:
    BYTE m_before[256] {};
};

HWND inputWindow(const Tab& tab)
{
    if (!tab.page || !tab.child) throw ToolError(kNoPage);
    if (!tab.window.onScreen(tab) || tab.window.minimized) throw ToolError("The tab is not on screen: select it first (tab_control), or name an element.");
    return tab.child;
}

// CSS pixels of the page to the pixels of its window.
POINT pagePoint(const Tab& tab, double x, double y)
{
    const double scale = (tab.window.app.profile.zoomTextOnly ? 1 : tab.zoom) * tab.window.dpi / 96.;
    const auto coordinate = [](double value) { return LONG(std::clamp(std::round(value), 0., 32000.)); };
    return { coordinate(x * scale), coordinate(y * scale) };
}

// button: 0 left, 1 middle, 2 right.
void click(Tab& tab, POINT at, int button, int count, const Modifiers& keys)
{
    static constexpr UINT kDown[] { WM_LBUTTONDOWN, WM_MBUTTONDOWN, WM_RBUTTONDOWN }, kUp[] { WM_LBUTTONUP, WM_MBUTTONUP, WM_RBUTTONUP },
        kDouble[] { WM_LBUTTONDBLCLK, WM_MBUTTONDBLCLK, WM_RBUTTONDBLCLK };
    static constexpr WPARAM kHeld[] { MK_LBUTTON, MK_MBUTTON, MK_RBUTTON };
    const auto window = inputWindow(tab);
    const Held held(keys);
    const WPARAM state = (keys.control ? MK_CONTROL : 0) | (keys.shift ? MK_SHIFT : 0);
    const LPARAM where = MAKELPARAM(at.x, at.y);
    SendMessageW(window, WM_MOUSEMOVE, state, where);
    for (int press = 1; press <= count; ++press) {
        SendMessageW(window, press == 2 ? kDouble[button] : kDown[button], state | kHeld[button], where);
        // As Window::handle() notes a person's click, for links that open
        // behind the page.
        if (button < 2) tab.window.lastClick = { GetTickCount64(), button == 1, keys.control, keys.shift, keys.alt };
        SendMessageW(window, kUp[button], state, where);
    }
}

void press(HWND window, WORD key, bool extended, wchar_t character, const Modifiers& keys)
{
    const Held held(keys);
    const LPARAM down = 1 | LPARAM(MapVirtualKeyW(key, MAPVK_VK_TO_VSC) & 0xff) << 16 | (extended ? LPARAM(1) << 24 : 0) | (keys.alt ? LPARAM(1) << 29 : 0);
    // The engine takes the characters of a key from the window's queue when
    // the key comes, where TranslateMessage puts them.
    if (character && !keys.control && !keys.alt) PostMessageW(window, WM_CHAR, character, down);
    SendMessageW(window, keys.alt ? WM_SYSKEYDOWN : WM_KEYDOWN, key, down);
    SendMessageW(window, keys.alt ? WM_SYSKEYUP : WM_KEYUP, key, down | LPARAM(3) << 30);
}

void pressCharacter(HWND window, wchar_t character, Modifiers keys)
{
    if (character == L'\n' || character == L'\r') return press(window, VK_RETURN, false, L'\r', keys);
    if (character == L'\t') return press(window, VK_TAB, false, L'\t', keys);
    const auto scan = VkKeyScanW(character);
    // What the keyboard cannot type, or only with AltGr, goes as a character.
    if (scan == -1 || (scan & 0x600)) return press(window, VK_PACKET, false, character, keys);
    keys.shift |= !!(scan & 0x100);
    press(window, WORD(scan & 0xff), false, character, keys);
}

// The engine hands a page its keys one by one, and a click or a script that
// comes later does not wait for them. So a script of the tools counts the keys
// that came up, and typing ends with the last. No more of them for a while: they
// went into a frame, or Enter opened another page.
void countKeys(const std::string& tab)
{
    if (ownWorlds())
        runOwn(tab, "(() => { if (!globalThis.summitKeys) { globalThis.summitKeys = { up: 0 }; addEventListener('keyup', () => ++summitKeys.up, true); }"
                    " summitKeys.up = 0; return '0'; })()");
}

void awaitKeys(const std::string& tab, size_t count)
{
    if (!ownWorlds()) return;
    const auto wanted = std::to_string(count);
    std::string last;
    for (int still = 0; still < 10; pause(40)) {
        std::string now;
        try {
            now = runOwn(tab, "String(Math.min(" + wanted + ", globalThis.summitKeys ? summitKeys.up : " + wanted + "))");
        } catch (const std::exception&) {
            return; // Another page is coming.
        }
        if (now == wanted) return;
        still = now == last ? still + 1 : 0;
        last = std::move(now);
    }
}

size_t type(const std::string& name, const std::string& text)
{
    const auto characters = wide(text);
    countKeys(name);
    size_t keys = 0;
    for (size_t i = 0; i < characters.size(); ++i) keys += characters[i] != L'\r' || i + 1 == characters.size() || characters[i + 1] != L'\n';
    // In parts, so that the window stays usable.
    for (size_t at = 0; at < characters.size(); at += 200)
        sync([=, part = characters.substr(at, 200)] {
            const auto window = inputWindow(resolveTab(name));
            for (size_t i = 0; i < part.size(); ++i)
                if (part[i] != L'\r' || i + 1 == part.size() || part[i + 1] != L'\n') pressCharacter(window, part[i], {});
            return Json();
        }, 30000);
    awaitKeys(name, keys);
    return characters.size();
}

// A click as the arguments have it: which button, how often, with which keys.
struct Click {
    int button = 0, count = 1;
    Modifiers keys;
    explicit Click(const Json& arguments)
    {
        const auto which = StringArgument(arguments, "button", "left");
        button = which == "right" ? 2 : which == "middle" ? 1 : 0;
        count = int(IntegerArgument(arguments, "count", 1, 1, 3));
        auto held = StringArgument(arguments, "modifiers");
        while (!held.empty()) {
            const auto plus = held.find('+');
            if (!keys.take(held.substr(0, plus))) throw ToolError("Unknown modifier " + held.substr(0, plus) + " (Shift, Ctrl or Alt).");
            held.erase(0, plus == held.npos ? held.size() : plus + 1);
        }
    }
    bool plain() const { return !button && count == 1 && !keys.control && !keys.shift && !keys.alt; }
};

struct NamedKey {
    const char* name;
    WORD key;
    bool extended;
    wchar_t character;
};
constexpr NamedKey kKeys[] {
    { "Enter", VK_RETURN, false, L'\r' }, { "Return", VK_RETURN, false, L'\r' }, { "Tab", VK_TAB, false, L'\t' }, { "Escape", VK_ESCAPE, false, 27 },
    { "Backspace", VK_BACK, false, L'\b' }, { "Delete", VK_DELETE, true, 0 }, { "Insert", VK_INSERT, true, 0 }, { "Space", VK_SPACE, false, L' ' },
    { "ArrowUp", VK_UP, true, 0 }, { "ArrowDown", VK_DOWN, true, 0 }, { "ArrowLeft", VK_LEFT, true, 0 }, { "ArrowRight", VK_RIGHT, true, 0 },
    { "Home", VK_HOME, true, 0 }, { "End", VK_END, true, 0 }, { "PageUp", VK_PRIOR, true, 0 }, { "PageDown", VK_NEXT, true, 0 },
    { "F1", VK_F1, false, 0 }, { "F2", VK_F2, false, 0 }, { "F3", VK_F3, false, 0 }, { "F4", VK_F4, false, 0 }, { "F5", VK_F5, false, 0 },
    { "F6", VK_F6, false, 0 }, { "F7", VK_F7, false, 0 }, { "F8", VK_F8, false, 0 }, { "F9", VK_F9, false, 0 }, { "F10", VK_F10, false, 0 },
    { "F11", VK_F11, false, 0 }, { "F12", VK_F12, false, 0 },
};

// Acts on the element the arguments name: on screen with real clicks and keys
// at it, else with the element's own click() and value.
Json act(const Json& arguments, const std::string& action)
{
    const auto name = StringArgument(arguments, "tab");
    auto named = arguments;
    if (action == "type") named.erase("text");
    const auto target = mcp::Target(named);
    // The same tab for every step, whichever is shown by then.
    const auto tab = sync([=] { return Json(tabName(resolveTab(name))); }).get<std::string>();
    const bool shown = sync([=] {
        const auto& found = resolveTab(tab);
        return Json(found.page && found.window.onScreen(found) && !found.window.minimized);
    }).get<bool>();
    Json result;
    if (action == "click") {
        const Click how(arguments);
        if (shown) result = parsed(runOwn(tab, mcp::ActScript(target, "locate")));
        const bool reachable = shown && !result.value("covered", false) && result.contains("x");
        // A script's click is a plain one.
        if (!reachable && !how.plain())
            throw ToolError(shown ? "Something covers the element: only a plain click reaches it." : "The tab is not on screen: only a plain click works in it (tab_control selects it).");
        if (!reachable) result = parsed(runOwn(tab, mcp::ActScript(target, "click")));
        else {
            pause(150); // Scrolled into view.
            const double x = result["x"].get<double>(), y = result["y"].get<double>();
            sync([=] {
                auto& found = resolveTab(tab);
                click(found, pagePoint(found, x, y), how.button, how.count, how.keys);
                return Json();
            });
            result["method"] = "input";
        }
    } else if (shown && action == "type") {
        result = parsed(runOwn(tab, mcp::ActScript(target, "focus", { { "clear", BooleanArgument(arguments, "clear", false) } })));
        if (!result.value("editable", false)) throw ToolError(result.value("role", "It") + " takes no text.");
        type(tab, StringArgument(arguments, "text") + (BooleanArgument(arguments, "submit", false) ? "\n" : ""));
        result["method"] = "input";
    } else {
        auto options = Json::object();
        if (action == "type")
            options = { { "text", StringArgument(arguments, "text") }, { "clear", BooleanArgument(arguments, "clear", false) }, { "submit", BooleanArgument(arguments, "submit", false) } };
        else if (action == "select") options["value"] = StringArgument(arguments, "value");
        result = parsed(runOwn(tab, mcp::ActScript(target, action, options)));
    }
    for (const char* key : { "x", "y", "viewportWidth", "viewportHeight" }) result.erase(key);
    result["tab"] = tab;
    return result;
}

void addPageTools(mcp::Server& server)
{
    server.Add({ "evaluate", "Runs JavaScript in a tab's page and answers its value (JSON). mode expression (default): the script is one "
                             "expression; body: a function body that returns, await allowed. It runs in the page's own world.",
        Schema().String("tab", kTab).String("script", "The JavaScript.", true).Enum("mode", "expression or body.", { "expression", "body" }),
        [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab"), script = StringArgument(arguments, "script");
            const auto body = StringArgument(arguments, "mode", "expression") == "body" ? script : "return (" + script + "\n);";
            const auto text = onMainWait([=](auto reply, auto fail) {
                auto& tab = resolveTab(name);
                if (!tab.page) throw ToolError(kNoPage);
                callPage(tab, "try { const value = await (async () => {" + body + "\n})(); return JSON.stringify({ value: value === undefined ? null : value }); }"
                    " catch (error) { return JSON.stringify({ error: String(error) }); }", {}, [=](Tab&, std::optional<std::string> answer) {
                        if (answer) reply(*answer);
                        else fail("The script did not run: it has a syntax error, or the page is no web page.");
                    });
            }, 30000).get<std::string>();
            const auto answer = parsed(text);
            return ToolResult::Data(Json { { "value", answer.contains("value") ? answer["value"] : Json() } });
        }, false });

    server.Add({ "dom", "A tab's page: outline (default; the visible links, buttons and fields with selectors and points for click), text (what "
                        "the page shows), or html (of the selector, else the document).",
        Schema().String("tab", kTab).Enum("what", "outline, text or html.", { "outline", "text", "html" }).String("selector", "For html: a CSS selector.")
            .Integer("limit", "Most characters of text or html (default 20000)."),
        [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab"), what = StringArgument(arguments, "what", "outline"), selector = StringArgument(arguments, "selector");
            const auto limit = size_t(IntegerArgument(arguments, "limit", 20000, 100, 2000000));
            if (what == "outline") return ToolResult::Data(parsed(runOwn(name, kOutline)));
            const auto expression = what == "text" ? std::string("document.body ? document.body.innerText : document.documentElement.textContent")
                : selector.empty() ? std::string("document.documentElement.outerHTML") : "document.querySelector(" + Json(selector).dump() + ").outerHTML";
            const auto answer = parsed(runOwn(name, "(() => { try { return JSON.stringify({ text: " + expression
                + " }); } catch (e) { return JSON.stringify({ error: 'Nothing matches the selector.' }); } })()"));
            return ToolResult::Text(mcp::Truncate(answer.value("text", ""), limit));
        } });

    server.Add({ "snapshot", "The page's interactive elements and headings as short lines: role, accessible name, state and a ref (- button "
                             "\"Save\" [ref=e30]). Act on them with click, type_text and select_option by ref (or by role and name, text or label). "
                             "Refs last for one page: after a navigation take a new snapshot. Much smaller than dom or a screenshot.",
        Schema().String("tab", kTab).Integer("limit", "Most elements listed (default 400)."), [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab");
            const auto tab = sync([=] { return Json(tabName(resolveTab(name))); }).get<std::string>();
            const auto text = runOwn(tab, mcp::SnapshotScript(int(IntegerArgument(arguments, "limit", 400, 1, 5000))));
            return ToolResult::Text(text + "\n(tab " + tab + ", " + std::to_string(text.size()) + " bytes)");
        } });

    server.Add({ "select_option", "Chooses an option of a list (a select element) named by ref, role and name, or label: by the option's value or its text.",
        Schema().String("tab", kTab).String("ref", "The list's ref from snapshot.").String("role", "Its role (combobox, listbox), with name.")
            .String("name", "Its accessible name.").String("label", "Its label.").String("value", "The option's value or text.", true),
        [](const Json& arguments) {
            if (!mcp::HasTarget(arguments)) throw ToolError("Name the list: ref, role and name, or label.");
            return ToolResult::Data(act(arguments, "select"));
        }, false });

    server.Add({ "click", "Clicks in a tab's page as a person would (real mouse messages): an element named by ref, role and name, text, label or a "
                          "CSS selector, scrolled into view, or a point (x, y; dom outline gives both). A named element of a tab that is not on "
                          "screen is clicked by script.",
        Schema().String("tab", kTab).String("selector", "A CSS selector.").String("ref", "An element's ref from snapshot (e12).")
            .String("role", "Its role (button, link, textbox...), with name.").String("name", "Its accessible name.").String("text", "Its visible text.")
            .String("label", "A field's label or placeholder.").Number("x", "CSS pixels from the page view's left.").Number("y", "CSS pixels from its top.")
            .Enum("button", "left (default), middle or right.", { "left", "middle", "right" }).Integer("count", "2 for a double click.")
            .String("modifiers", "Keys held during the click: Shift, Ctrl or Alt, joined with + (\"Ctrl+Shift\")."),
        [](const Json& arguments) {
            if (mcp::HasTarget(arguments)) return ToolResult::Data(act(arguments, "click"));
            const auto name = StringArgument(arguments, "tab"), selector = StringArgument(arguments, "selector");
            const Click how(arguments);
            const auto tab = sync([=] { return Json(tabName(resolveTab(name))); }).get<std::string>();
            Json target { { "x", NumberArgument(arguments, "x", -1) }, { "y", NumberArgument(arguments, "y", -1) } };
            if (!selector.empty()) {
                target = parsed(runOwn(tab, std::string(kLocate) + "(" + Json(selector).dump() + ")"));
                pause(150); // Scrolled into view.
            }
            const double x = target.value("x", -1.), y = target.value("y", -1.);
            if (x < 0 || y < 0) throw ToolError(selector.empty() ? "Name an element, or give x and y." : "The element cannot be scrolled into view.");
            sync([=] {
                auto& found = resolveTab(tab);
                click(found, pagePoint(found, x, y), how.button, how.count, how.keys);
                return Json();
            });
            target["clicked"] = true;
            return ToolResult::Data(target);
        }, false });

    server.Add({ "type_text", "Types text into a tab's page with real key messages, into the focused field; selector clicks a field first. A field named "
                              "by ref (from snapshot), role and name, or label is focused first (clear replaces its text, submit presses Enter after); in "
                              "a tab that is not on screen its value is set by script.",
        Schema().String("tab", kTab).String("text", "What to type (\\n is Enter).", true).String("selector", "A field to click into first.")
            .String("ref", "A field's ref from snapshot (e12).").String("role", "Its role, with name.").String("name", "Its accessible name.")
            .String("label", "Its label or placeholder.").Boolean("clear", "Replace the field's text.").Boolean("submit", "Submit its form after (Enter)."),
        [&server](const Json& arguments) {
            auto named = arguments;
            named.erase("text");
            if (mcp::HasTarget(named)) return ToolResult::Data(act(arguments, "type"));
            const auto name = StringArgument(arguments, "tab"), selector = StringArgument(arguments, "selector");
            const auto tab = sync([=] { return Json(tabName(resolveTab(name))); }).get<std::string>();
            if (!selector.empty()) {
                if (const auto clicked = server.Call("click", { { "tab", tab }, { "selector", selector } }); clicked.isError) return clicked;
                pause(200); // The field takes the focus before the first key.
            }
            if (BooleanArgument(arguments, "clear", false)) {
                // Everything in the focused field, for the text to replace.
                sync([=] {
                    const auto window = inputWindow(resolveTab(tab));
                    Modifiers keys;
                    keys.control = true;
                    pressCharacter(window, L'a', keys);
                    if (StringArgument(arguments, "text").empty()) press(window, VK_DELETE, true, 0, {});
                    return Json();
                });
            }
            const auto count = type(tab, StringArgument(arguments, "text") + (BooleanArgument(arguments, "submit", false) ? "\n" : ""));
            return ToolResult::Text("Typed " + std::to_string(count) + " characters.");
        }, false });

    server.Add({ "press_key", "Presses a key in a tab's page (real key messages): Enter, Tab, Escape, Backspace, Delete, Insert, arrows (ArrowUp ...), "
                              "Home, End, PageUp, PageDown, Space, F1-F12 or one character, with modifiers as \"Ctrl+A\", \"Shift+Tab\", \"Alt+ArrowLeft\". "
                              "The browser's own shortcuts are not run.",
        Schema().String("tab", kTab).String("key", "The key.", true), [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab"), given = StringArgument(arguments, "key");
            auto key = given;
            Modifiers keys;
            for (size_t plus; (plus = key.find('+')) != key.npos && plus && plus + 1 < key.size(); key.erase(0, plus + 1))
                if (!keys.take(key.substr(0, plus))) throw ToolError("Unknown modifier " + key.substr(0, plus) + ".");
            const auto known = std::ranges::find_if(kKeys, [&](const auto& item) { return key == item.name; });
            const auto character = wide(key);
            if (known == std::end(kKeys) && character.size() != 1) throw ToolError("Unknown key " + key + ".");
            const auto tab = sync([=] { return Json(tabName(resolveTab(name))); }).get<std::string>();
            countKeys(tab);
            sync([=] {
                const auto window = inputWindow(resolveTab(tab));
                if (known != std::end(kKeys)) press(window, known->key, known->extended, known->character, keys);
                // Ctrl+A is the key without Shift.
                else pressCharacter(window, keys.control && !keys.shift ? wchar_t(towlower(character[0])) : character[0], keys);
                return Json();
            });
            awaitKeys(tab, 1);
            return ToolResult::Text("Pressed " + given + ".");
        }, false });

    server.Add({ "scroll", "Scrolls a tab's page with real mouse wheel messages (about dy and dx pixels; positive goes down and right), at a point (default: "
                           "the middle of the page).",
        Schema().String("tab", kTab).Number("dy", "Pixels down (negative: up; default 400).").Number("dx", "Pixels right.")
            .Number("x", "Where, in CSS pixels from the page view's left.").Number("y", "Where, from its top."),
        [](const Json& arguments) {
            const auto name = StringArgument(arguments, "tab");
            const double dx = NumberArgument(arguments, "dx", 0), dy = NumberArgument(arguments, "dy", dx ? 0 : 400);
            const double x = NumberArgument(arguments, "x", -1), y = NumberArgument(arguments, "y", -1);
            sync([=] {
                auto& tab = resolveTab(name);
                const auto window = inputWindow(tab);
                RECT area {};
                GetClientRect(window, &area);
                POINT at { area.right / 2, area.bottom / 2 };
                if (x >= 0 && y >= 0) at = pagePoint(tab, x, y);
                ClientToScreen(window, &at);
                const Held held(Modifiers {});
                const auto turn = [&](UINT message, UINT setting, double distance) {
                    // How the engine makes pixels of a notch.
                    UINT lines = 3;
                    SystemParametersInfoW(setting, 0, &lines, 0);
                    if (!lines) throw ToolError("Scrolling with the wheel is turned off in Windows' settings.");
                    const double notch = lines == WHEEL_PAGESCROLL ? std::max(100., area.bottom * 96. / tab.window.dpi) : lines * 100 / 3.;
                    for (double left = std::clamp(distance / notch * WHEEL_DELTA, -1e6, 1e6); std::abs(left) >= 1;) {
                        const double step = std::clamp(left, -12000., 12000.);
                        SendMessageW(window, message, MAKEWPARAM(0, WORD(short(std::lround(step)))), MAKELPARAM(at.x, at.y));
                        left -= step;
                    }
                };
                if (dy) turn(WM_MOUSEWHEEL, SPI_GETWHEELSCROLLLINES, -dy);
                if (dx) turn(WM_MOUSEHWHEEL, SPI_GETWHEELSCROLLCHARS, dx);
                return Json();
            });
            return ToolResult::Text("Scrolled.");
        }, false });
}

// ---- Pictures ----

// A COM object, released when it goes.
template<typename T> struct Com {
    T* object = nullptr;
    ~Com() { if (object) object->Release(); }
    T** operator&() { return &object; }
    T* operator->() const { return object; }
    operator T*() const { return object; }
};

struct Picture {
    int width = 0, height = 0;
    std::vector<uint8_t> pixels; // BGRA, premultiplied, without gaps
};

// A PNG of it, at most maximum pixels wide. On a server thread.
std::string png(Picture& picture, UINT maximum)
{
    struct Apartment {
        HRESULT entered = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~Apartment() { if (SUCCEEDED(entered)) CoUninitialize(); }
    } apartment;
    const auto check = [](HRESULT result) {
        if (FAILED(result)) throw ToolError("Windows could not make the PNG.");
    };
    const UINT width = UINT(picture.width), height = UINT(picture.height), shown = std::min(width, maximum);
    Com<IWICImagingFactory> factory;
    Com<IWICBitmap> bitmap;
    Com<IWICBitmapScaler> scaler;
    Com<IWICFormatConverter> opaque;
    Com<IStream> stream;
    Com<IWICBitmapEncoder> encoder;
    Com<IWICBitmapFrameEncode> frame;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory.object)));
    check(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppPBGRA, width * 4, UINT(picture.pixels.size()), picture.pixels.data(), &bitmap));
    check(factory->CreateBitmapScaler(&scaler));
    check(scaler->Initialize(bitmap, shown, std::max(1u, UINT(uint64_t(height) * shown / width)), WICBitmapInterpolationModeFant));
    check(factory->CreateFormatConverter(&opaque));
    check(opaque->Initialize(scaler, GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    check(CreateStreamOnHGlobal(nullptr, TRUE, &stream));
    check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder));
    check(encoder->Initialize(stream, WICBitmapEncoderNoCache));
    check(encoder->CreateNewFrame(&frame, nullptr));
    check(frame->Initialize(nullptr));
    check(frame->WriteSource(opaque, nullptr));
    check(frame->Commit());
    check(encoder->Commit());
    STATSTG size {};
    check(stream->Stat(&size, STATFLAG_NONAME));
    std::string data(size_t(size.cbSize.QuadPart), '\0');
    check(stream->Seek({}, STREAM_SEEK_SET, nullptr));
    ULONG read = 0;
    check(stream->Read(data.data(), ULONG(data.size()), &read));
    data.resize(read);
    return data;
}

void addPictureTools(mcp::Server& server)
{
    server.Add({ "screenshot", "A PNG of a tab's page as it shows (or the whole document), as the engine paints it.",
        Schema().String("tab", kTab).Boolean("full_page", "The whole document, not only what shows.")
            .Integer("max_width", "Scale down to at most this width (default 1600)."),
        [](const Json& arguments) {
            using Snapshot = void (*)(WKPageRef, int, int, int, int, void*, void (*)(const uint8_t*, int, int, int, void*));
            static const auto snapshot = [] {
                HMODULE engine = nullptr;
                GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
                return engine ? reinterpret_cast<Snapshot>(GetProcAddress(engine, "WKSummitTakeSnapshot")) : nullptr;
            }();
            if (!snapshot) throw ToolError("This version of the engine takes no pictures of pages.");
            const auto name = StringArgument(arguments, "tab");
            const bool full = BooleanArgument(arguments, "full_page", false);
            const auto maximum = UINT(IntegerArgument(arguments, "max_width", 1600, 64, 8192));
            const auto tab = sync([=] { return Json(tabName(resolveTab(name))); }).get<std::string>();
            const auto area = parsed(runOwn(tab, full
                ? "(() => { const e = document.documentElement; return JSON.stringify({ x: 0, y: 0, width: Math.max(e.scrollWidth, innerWidth), height: Math.max(e.scrollHeight, innerHeight) }); })()"
                : "JSON.stringify({ x: scrollX, y: scrollY, width: innerWidth, height: innerHeight })"));
            const auto side = [&](const char* key) { return area.contains(key) && area[key].is_number() ? std::clamp(area[key].get<double>(), 0., 1e6) : 0.; };
            const double x = side("x"), y = side("y"), width = side("width"), height = side("height");
            auto picture = std::make_shared<Picture>();
            onMainWait([=](auto reply, auto fail) {
                auto& found = resolveTab(tab);
                if (!found.page) throw ToolError(kNoPage);
                const double zoom = found.window.app.profile.zoomTextOnly ? 1 : found.zoom, density = zoom * found.window.dpi / 96.;
                // A page can be as long as it likes: 200 MB of pixels at most.
                const double tallest = std::min(height, 50e6 / std::max(1., width * density) / density);
                struct Request {
                    std::shared_ptr<Picture> picture;
                    std::function<void(Json)> reply;
                    std::function<void(std::string)> fail;
                };
                snapshot(found.page, int(x * zoom), int(y * zoom), int(std::ceil(width * zoom)), int(tallest * zoom), new Request { picture, reply, fail },
                    [](const uint8_t* pixels, int width, int height, int stride, void* context) {
                        const std::unique_ptr<Request> request(static_cast<Request*>(context));
                        if (!pixels || width <= 0 || height <= 0) return request->fail("The engine made no picture.");
                        auto& picture = *request->picture;
                        picture.width = width;
                        picture.height = height;
                        picture.pixels.resize(size_t(width) * size_t(height) * 4);
                        for (int row = 0; row < height; ++row)
                            std::copy_n(pixels + size_t(row) * size_t(stride), size_t(width) * 4, picture.pixels.data() + size_t(row) * size_t(width) * 4);
                        request->reply({});
                    });
            }, 20000);
            const auto data = png(*picture, maximum);
            return ToolResult::Image(mcp::Base64(data.data(), data.size()), "image/png", "Tab " + tab + ", " + std::to_string(picture->width) + "×"
                + std::to_string(picture->height) + " pixels" + (UINT(picture->width) > maximum ? ", scaled to " + std::to_string(maximum) + " wide" : ""));
        } });
}

// ---- The browser and its processes ----

Json memoryOf(HANDLE process)
{
    PROCESS_MEMORY_COUNTERS_EX counters { sizeof(counters) };
    if (!process || !K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters))) return Json::object();
    return { { "working_set_kib", counters.WorkingSetSize / 1024 }, { "private_kib", counters.PrivateUsage / 1024 },
        { "peak_working_set_kib", counters.PeakWorkingSetSize / 1024 }, { "page_faults", counters.PageFaultCount } };
}

Process ownProcess(const Json& arguments)
{
    const auto id = DWORD(IntegerArgument(arguments, "pid", GetCurrentProcessId(), 1, UINT32_MAX));
    for (auto& process : processes()) if (process.id == id) return process;
    throw ToolError("Process " + std::to_string(id) + " is not one of Summit's (processes lists them).");
}

struct Thread {
    uint64_t time = 0;
    std::string name;
};

std::map<DWORD, Thread> threadsOf(DWORD id)
{
    std::map<DWORD, Thread> threads;
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0));
    THREADENTRY32 entry { sizeof(entry) };
    if (snapshot.get() == INVALID_HANDLE_VALUE) return threads;
    for (auto more = Thread32First(snapshot.get(), &entry); more; more = Thread32Next(snapshot.get(), &entry)) {
        if (entry.th32OwnerProcessID != id) continue;
        auto& thread = threads[entry.th32ThreadID];
        const Handle handle(OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ThreadID));
        if (!handle) continue;
        FILETIME start {}, end {}, kernel {}, user {};
        if (GetThreadTimes(handle.get(), &start, &end, &kernel, &user)) thread.time = ticks(kernel) + ticks(user);
        if (PWSTR name = nullptr; SUCCEEDED(GetThreadDescription(handle.get(), &name))) {
            thread.name = utf8(name);
            LocalFree(name);
        }
    }
    return threads;
}

void addSystemTools(mcp::Server& server)
{
    server.Add({ "content_blocker", "The content blocker: its level and My filters.", Schema(), [](const Json&) {
        auto& service = ContentBlockerService::Shared();
        return ToolResult::Data(Json { { "level", contentblocker::LevelName(service.CurrentLevel()) }, { "my_filters", mcp::Truncate(service.MyFilters(), 20000) } });
    } });

    server.Add({ "extensions", "The installed extensions: name, version, whether on and running, and what went wrong.", Schema(), [](const Json&) {
        return ToolResult::Data(sync([] {
            const auto& extensions = Application::shared->extensions;
            return extensions ? Json::parse(extensions->describe()) : Json::array();
        }));
    } });

    server.Add({ "processes", "Summit's processes and the engine's (web, network, gpu): pid, role, threads, memory, CPU time.", Schema(), [](const Json&) {
        Json list = Json::array();
        for (const auto& process : processes()) {
            const auto handle = openProcess(process.id);
            Json entry { { "pid", process.id }, { "parent", process.parent }, { "name", process.name }, { "role", role(process) }, { "threads", process.threads },
                { "cpu_seconds", double(processTime(handle.get())) / 1e7 } };
            entry.update(memoryOf(handle.get()));
            list.push_back(std::move(entry));
        }
        return ToolResult::Data(list);
    } });

    server.Add({ "threads", "A process's threads (default: Summit's own): names and CPU time.", Schema().Integer("pid", "A pid from processes."), [](const Json& arguments) {
        const auto process = ownProcess(arguments);
        Json list = Json::array();
        for (const auto& [id, thread] : threadsOf(process.id)) list.push_back({ { "tid", id }, { "name", thread.name }, { "cpu_seconds", double(thread.time) / 1e7 } });
        return ToolResult::Data(Json { { "pid", process.id }, { "threads", std::move(list) } });
    } });

    server.Add({ "cpu", "CPU use over an interval: each of Summit's processes, and the busiest threads (100 % is one core).",
        Schema().Number("seconds", "How long to measure (default 2, at most 30).").Integer("top", "Threads to list (default 15)."),
        [](const Json& arguments) {
            const double seconds = std::clamp(NumberArgument(arguments, "seconds", 2), .2, 30.);
            const auto top = size_t(IntegerArgument(arguments, "top", 15, 1, 200));
            const auto measured = processes();
            std::map<DWORD, uint64_t> before;
            std::map<DWORD, std::map<DWORD, Thread>> threadsBefore;
            for (const auto& process : measured) {
                before[process.id] = processTime(openProcess(process.id).get());
                threadsBefore[process.id] = threadsOf(process.id);
            }
            const auto start = std::chrono::steady_clock::now();
            pause(int(seconds * 1000));
            const double units = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() * 1e7 / 100;
            Json list = Json::array();
            std::vector<std::pair<double, Json>> busiest;
            for (const auto& process : measured) {
                const auto now = processTime(openProcess(process.id).get());
                if (now < before[process.id]) continue; // It ended.
                list.push_back({ { "pid", process.id }, { "role", role(process) }, { "name", process.name }, { "cpu_percent", double(now - before[process.id]) / units } });
                for (const auto& [id, thread] : threadsOf(process.id)) {
                    const auto old = threadsBefore[process.id].find(id);
                    const auto from = old == threadsBefore[process.id].end() ? 0 : old->second.time;
                    if (thread.time > from) busiest.push_back({ double(thread.time - from) / units, { { "pid", process.id }, { "tid", id }, { "name", thread.name } } });
                }
            }
            std::ranges::sort(busiest, [](const auto& a, const auto& b) { return a.first > b.first; });
            Json threads = Json::array();
            for (size_t i = 0; i < std::min(top, busiest.size()); ++i) {
                busiest[i].second["cpu_percent"] = busiest[i].first;
                threads.push_back(std::move(busiest[i].second));
            }
            return ToolResult::Data(Json { { "seconds", seconds }, { "processes", std::move(list) }, { "threads", std::move(threads) } });
        } });

    server.Add({ "memory", "The memory of each of Summit's processes (working set, private) and of the system.", Schema(), [](const Json&) {
        Json list = Json::array();
        for (const auto& process : processes()) {
            Json entry { { "pid", process.id }, { "role", role(process) } };
            entry.update(memoryOf(openProcess(process.id).get()));
            list.push_back(std::move(entry));
        }
        MEMORYSTATUSEX system { sizeof(system) };
        GlobalMemoryStatusEx(&system);
        return ToolResult::Data(Json { { "processes", std::move(list) }, { "system", { { "total_kib", system.ullTotalPhys / 1024 },
            { "available_kib", system.ullAvailPhys / 1024 }, { "commit_available_kib", system.ullAvailPageFile / 1024 } } } });
    } });
}
}

void addTools(mcp::Server& server)
{
    addTabTools(server);
    addPageTools(server);
    addPictureTools(server);
    addSystemTools(server);
}
}
