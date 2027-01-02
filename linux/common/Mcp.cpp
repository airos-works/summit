// Summit for Linux: the built-in MCP server (Mcp.h).
#include "Mcp.h"

#include "Browser.h"
#include "FrameStats.h"
#include "McpTools.h"
#include "Protections.h"
#include "WorldScripts.h"
#include "core/ContentBlockerService.h"
#include "core/LogText.h"
#include "core/Mcp.h"
#include "core/McpHttp.h"
#include "core/McpAgent.h"
#include "core/McpClients.h"

#include <glib.h>
#include <nlohmann/json.hpp>
#include <openssl/rand.h>
#include <zlib.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <unistd.h>
#include <utility>

extern char** environ;

namespace summit::desktop {

using summit::mcp::Json;
using summit::mcp::Schema;
using summit::mcp::Tool;
using summit::mcp::ToolError;
using summit::mcp::ToolResult;
namespace mcp = summit::mcp;

namespace {

// ---------------------------------------------------------------- the log

// Standard error since the server first started: Summit's and that of the
// engine processes started after it (they inherit the pipe). Lines still go
// where they went.
namespace mcplog {

struct Line {
    uint64_t sequence = 0;
    int64_t when = 0; // seconds since the epoch, with fractions in ms
    std::string text;
};

std::mutex gLock;
std::deque<Line> gLines;
uint64_t gSequence = 0;
int gOriginal = -1;
int64_t gSince = 0;
constexpr size_t kLimit = 20000;

int64_t NowMs()
{
    return g_get_real_time() / 1000;
}

void Store(const std::string& text)
{
    std::lock_guard lock(gLock);
    gLines.push_back({ ++gSequence, NowMs(), text });
    while (gLines.size() > kLimit)
        gLines.pop_front();
}

void Start()
{
    if (gOriginal >= 0)
        return;
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return;
    gOriginal = fcntl(STDERR_FILENO, F_DUPFD_CLOEXEC, 3);
    if (gOriginal < 0) {
        close(fds[0]);
        close(fds[1]);
        return;
    }
    // Not close-on-exec: the processes Summit starts write here too.
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    gSince = NowMs();
    const int reader = fds[0];
    std::thread([reader] {
        std::string pending;
        char buffer[8192];
        while (true) {
            const ssize_t count = read(reader, buffer, sizeof(buffer));
            if (count <= 0) {
                if (count < 0 && errno == EINTR)
                    continue;
                break;
            }
            // Through to where it went before.
            for (ssize_t written = 0; written < count;) {
                const ssize_t now = write(gOriginal, buffer + written, count - written);
                if (now <= 0)
                    break;
                written += now;
            }
            pending.append(buffer, count);
            for (size_t newline; (newline = pending.find('\n')) != std::string::npos;) {
                Store(pending.substr(0, newline));
                pending.erase(0, newline + 1);
            }
            if (pending.size() > 65536) {
                Store(pending);
                pending.clear();
            }
        }
    }).detach();
}

} // namespace mcplog

} // namespace

namespace mcpx {

// ---------------------------------------------------------------- the main loop

// Runs start on the main loop and waits for its answer (start may answer
// later, from a callback), at most timeoutMs.
Json OnMain(std::function<void(std::function<void(Json)> reply, std::function<void(std::string)> fail)> start, int timeoutMs)
{
    struct Call {
        std::mutex lock;
        std::condition_variable done;
        bool finished = false;
        Json result;
        std::string error;
        std::function<void(std::function<void(Json)>, std::function<void(std::string)>)> start;
        // The MCP session asking (#648): ResolveTab records its activity.
        summit::mcp::Caller caller;
    };
    auto call = std::make_shared<Call>();
    call->start = std::move(start);
    call->caller = summit::mcp::CurrentCaller();
    g_main_context_invoke_full(nullptr, G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        auto call = *static_cast<std::shared_ptr<Call>*>(data);
        auto reply = [call](Json value) {
            std::lock_guard lock(call->lock);
            if (call->finished)
                return;
            call->result = std::move(value);
            call->finished = true;
            call->done.notify_all();
        };
        auto fail = [call](std::string error) {
            std::lock_guard lock(call->lock);
            if (call->finished)
                return;
            call->error = error.empty() ? "failed" : std::move(error);
            call->finished = true;
            call->done.notify_all();
        };
        // Covered windows draw while MCP tools work (#619).
        Browser::shared().noteMcpRequest();
        summit::mcp::SetCurrentCaller(call->caller);
        try {
            call->start(reply, fail);
        } catch (const std::exception& exception) {
            fail(exception.what());
        }
        summit::mcp::SetCurrentCaller({});
        return G_SOURCE_REMOVE;
    }, new std::shared_ptr<Call>(call), [](gpointer data) { delete static_cast<std::shared_ptr<Call>*>(data); });
    std::unique_lock lock(call->lock);
    if (!call->done.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return call->finished; }))
        throw ToolError("Summit's main thread did not answer within " + std::to_string(timeoutMs / 1000)
            + " s: it is busy or hung (the processes and stacks of the system still tell what it does).");
    if (!call->error.empty())
        throw ToolError(call->error);
    return call->result;
}

// A synchronous step on the main loop.
Json Sync(std::function<Json()> fn, int timeoutMs)
{
    return OnMain([fn](auto reply, auto) { reply(fn()); }, timeoutMs);
}

// ---------------------------------------------------------------- windows and tabs

bool gPrivateAllowed = false;

std::string TabId(const Window& window, const Tab& tab)
{
    return std::to_string(window.id()) + "." + std::to_string(tab.id());
}

Window* FrontWindow(Browser& browser)
{
    Window* front = nullptr;
    for (const auto& window : browser.windows()) {
        if (window->isPrivate() && !gPrivateAllowed)
            continue;
        if (window->delegate() && window->delegate()->windowIsActive())
            return window.get();
        front = window.get();
    }
    return front;
}

// "2.5" (window 2, tab 5), "5" (tab 5 in any window), "" (the front window's
// shown tab). Main loop only.
namespace {
// A client acted in the tab (#648): the in-control indicator.
Tab& Acted(Tab& tab)
{
    if (const auto& caller = summit::mcp::CurrentCaller(); !caller.session.empty())
        summit::mcp::Clients::Shared().Acted(caller.session, TabId(tab.window(), tab), summit::mcp::SteadySeconds());
    return tab;
}
}

Tab& ResolveTab(Browser& browser, const std::string& id)
{
    if (id.empty()) {
        Window* window = FrontWindow(browser);
        if (!window || !window->selected())
            throw ToolError("There is no window with a tab open.");
        return Acted(*window->selected());
    }
    const auto dot = id.find('.');
    const std::string tabPart = dot == std::string::npos ? id : id.substr(dot + 1);
    uint64_t windowId = 0, tabId = 0;
    try {
        tabId = std::stoull(tabPart);
        if (dot != std::string::npos)
            windowId = std::stoull(id.substr(0, dot));
    } catch (...) {
        throw ToolError("A tab id is \"WINDOW.TAB\" as tabs lists them (or TAB alone), not \"" + id + "\".");
    }
    for (const auto& window : browser.windows()) {
        if (windowId && window->id() != windowId)
            continue;
        // (A pin without a tab in the window gets it, #1030.)
        if (Tab* tab = windowId || window.get() == FrontWindow(browser) ? window->listedTab(tabId) : window->find(tabId)) {
            if (tab->mirror() || !browser.mayShow(*tab)) continue;
            if (window->isPrivate() && !gPrivateAllowed)
                throw ToolError("That tab is in a private window, which the tools do not reach (Preferences › Developer).");
            return Acted(*tab);
        }
    }
    throw ToolError("No tab " + id + " (tabs lists them).");
}

std::string CurrentURL(const Tab& tab)
{
    return tab.url();
}

Json TabJson(const Window& window, const Tab& tab)
{
    Json entry = { { "id", TabId(window, tab) }, { "url", CurrentURL(tab) }, { "title", tab.title() },
        { "selected", window.selected() == &tab }, { "loading", tab.loading() }, { "pinned", tab.pinned() },
        { "container", tab.container() },
        { "crashed", tab.crashed() }, { "audio", tab.playingAudio() }, { "muted", tab.muted() }, { "zoom", tab.zoom() },
        { "reader", tab.readerActive() }, { "has_page", tab.view() != nullptr } };
    // Pinned tabs (#632): the title the strip shows (a pin title, or the
    // page's without its unread count), the pinned address and the count.
    if (tab.pinned()) {
        entry["display_title"] = tab.displayTitle();
        entry["pin_target"] = tab.pinTarget();
        entry["pin_title"] = tab.pinTitle();
        const auto unread = tab.unread();
        if (unread.count)
            entry["unread"] = unread.count;
    }
    // Its space, and whether the strip shows it (#685).
    if (window.spacesOn()) {
        entry["space"] = window.spaceOf(tab).id;
        entry["in_strip"] = window.inStrip(tab);
    }
    if (tab.view())
        entry["progress"] = webkit_web_view_get_estimated_load_progress(tab.view());
    // Tab tiling (#336): its tiling's lines of tiles (tab ids), and this
    // tile's frame in the page area while the tiling shows.
    if (const auto* tiling = window.tilingOf(tab)) {
        auto idOf = [&window](int64_t id) {
            const Tab* other = window.find(static_cast<uint64_t>(id));
            return other ? TabId(window, *other) : std::string();
        };
        Json lines = Json::array();
        for (const auto& line : tiling->lines) {
            Json tiles = Json::array();
            for (int64_t id : line)
                tiles.push_back(idOf(id));
            lines.push_back(tiles);
        }
        Json info = { { "lines", lines }, { "columns", tiling->columns }, { "arrangement", summit::TileArrangementName(tiling->arrangement) },
            { "shown", window.shownTiling() == tiling } };
        if (tiling->leader)
            info["follower_mode"] = { { "leader", idOf(tiling->leader) }, { "follower", idOf(tiling->follower) } };
        if (window.shownTiling() == tiling && window.delegate()) {
            const auto area = window.delegate()->tileAreaRect();
            const auto frames = summit::TileFrames(*tiling, area, summit::kTileGap);
            const auto tabs = tiling->Tabs();
            for (size_t i = 0; i < tabs.size() && i < frames.size(); ++i)
                if (static_cast<uint64_t>(tabs[i]) == tab.id())
                    info["frame"] = { frames[i].left, frames[i].top, frames[i].Width(), frames[i].Height() };
            info["splitters"] = summit::TileSplitters(*tiling, area, summit::kTileGap).size();
        }
        entry["tiling"] = info;
    }
    return entry;
}

// ---------------------------------------------------------------- /proc

std::string ReadFile(const std::string& path, size_t limit)
{
    std::ifstream file(path, std::ios::binary);
    std::string text;
    if (!file)
        return text;
    text.resize(limit);
    file.read(text.data(), limit);
    text.resize(file.gcount());
    return text;
}

bool ReadStat(const std::string& path, ProcStat& stat)
{
    const auto text = ReadFile(path, 4096);
    const auto open = text.find('('), close = text.rfind(')');
    if (open == std::string::npos || close == std::string::npos || close < open)
        return false;
    stat.pid = atoi(text.c_str());
    stat.comm = text.substr(open + 1, close - open - 1);
    std::istringstream rest(text.substr(close + 2));
    std::vector<std::string> fields;
    for (std::string field; rest >> field;)
        fields.push_back(field);
    // state(3) ppid(4) ... utime(14) stime(15), counted from 3.
    if (fields.size() < 13)
        return false;
    stat.state = fields[0].empty() ? '?' : fields[0][0];
    stat.parent = atoi(fields[1].c_str());
    stat.ticks = std::stoull(fields[11]) + std::stoull(fields[12]);
    return true;
}

std::string StatusField(const std::string& status, const char* name)
{
    const std::string key = std::string(name) + ":";
    const auto at = status.find(key);
    if (at == std::string::npos)
        return {};
    auto start = status.find_first_not_of(" \t", at + key.size());
    auto end = status.find('\n', start);
    return status.substr(start, end - start);
}

int64_t KiB(const std::string& value)
{
    return value.empty() ? 0 : atoll(value.c_str());
}

// Summit and every process it started (the engine's, through bwrap).
std::vector<ProcStat> SummitProcesses()
{
    std::map<int, ProcStat> all;
    if (DIR* dir = opendir("/proc")) {
        while (auto* entry = readdir(dir)) {
            if (!isdigit(static_cast<unsigned char>(entry->d_name[0])))
                continue;
            ProcStat stat;
            if (ReadStat(std::string("/proc/") + entry->d_name + "/stat", stat))
                all[stat.pid] = stat;
        }
        closedir(dir);
    }
    std::vector<ProcStat> result;
    const int self = getpid();
    for (const auto& [pid, stat] : all) {
        int at = pid;
        for (int depth = 0; depth < 16 && at > 1; ++depth) {
            if (at == self) {
                result.push_back(stat);
                break;
            }
            auto found = all.find(at);
            if (found == all.end())
                break;
            at = found->second.parent;
        }
    }
    return result;
}

std::string Role(const ProcStat& stat)
{
    if (stat.pid == getpid())
        return "browser";
    if (stat.comm == "bwrap" || stat.comm == "xdg-dbus-proxy")
        return "sandbox";
    const auto cmdline = ReadFile("/proc/" + std::to_string(stat.pid) + "/cmdline", 4096);
    if (cmdline.find("WPEWebProcess") != std::string::npos)
        return "web";
    if (cmdline.find("WPENetworkProcess") != std::string::npos)
        return "network";
    if (cmdline.find("WPEGPUProcess") != std::string::npos)
        return "gpu";
    return "other";
}

Json ProcessJson(const ProcStat& stat)
{
    const std::string base = "/proc/" + std::to_string(stat.pid);
    const auto status = ReadFile(base + "/status", 65536);
    return { { "pid", stat.pid }, { "parent", stat.parent }, { "name", stat.comm }, { "role", Role(stat) },
        { "state", std::string(1, stat.state) }, { "threads", atoi(StatusField(status, "Threads").c_str()) },
        { "rss_kib", KiB(StatusField(status, "VmRSS")) }, { "swap_kib", KiB(StatusField(status, "VmSwap")) },
        { "cpu_seconds", static_cast<double>(stat.ticks) / sysconf(_SC_CLK_TCK) } };
}

int ProcessArgument(const Json& arguments)
{
    const auto pid = mcp::IntegerArgument(arguments, "pid", getpid(), 1);
    const auto processes = SummitProcesses();
    if (std::none_of(processes.begin(), processes.end(), [&](const ProcStat& stat) { return stat.pid == pid; }))
        throw ToolError("Process " + std::to_string(pid) + " is not Summit's (processes lists them).");
    return static_cast<int>(pid);
}

std::map<int, ProcStat> Threads(int pid)
{
    std::map<int, ProcStat> threads;
    const std::string base = "/proc/" + std::to_string(pid) + "/task";
    if (DIR* dir = opendir(base.c_str())) {
        while (auto* entry = readdir(dir)) {
            if (!isdigit(static_cast<unsigned char>(entry->d_name[0])))
                continue;
            ProcStat stat;
            if (ReadStat(base + "/" + entry->d_name + "/stat", stat))
                threads[stat.pid] = stat;
        }
        closedir(dir);
    }
    return threads;
}

} // namespace mcpx

using namespace mcpx;

namespace {

// ---------------------------------------------------------------- pictures

std::string EncodePng(int width, int height, const std::vector<uint8_t>& rgba)
{
    auto chunk = [](std::string& out, const char* type, const std::string& data) {
        const uint32_t length = data.size();
        const unsigned char size[4] = { static_cast<unsigned char>(length >> 24), static_cast<unsigned char>(length >> 16),
            static_cast<unsigned char>(length >> 8), static_cast<unsigned char>(length) };
        out.append(reinterpret_cast<const char*>(size), 4);
        std::string body = std::string(type, 4) + data;
        out += body;
        const uint32_t crc = crc32(0, reinterpret_cast<const Bytef*>(body.data()), body.size());
        const unsigned char sum[4] = { static_cast<unsigned char>(crc >> 24), static_cast<unsigned char>(crc >> 16),
            static_cast<unsigned char>(crc >> 8), static_cast<unsigned char>(crc) };
        out.append(reinterpret_cast<const char*>(sum), 4);
    };
    std::string raw;
    raw.reserve((width * 4 + 1) * height);
    for (int y = 0; y < height; ++y) {
        raw += '\0';
        raw.append(reinterpret_cast<const char*>(rgba.data()) + y * width * 4, width * 4);
    }
    uLongf size = compressBound(raw.size());
    std::string compressed(size, '\0');
    if (compress2(reinterpret_cast<Bytef*>(compressed.data()), &size, reinterpret_cast<const Bytef*>(raw.data()), raw.size(), 6) != Z_OK)
        return {};
    compressed.resize(size);
    std::string header;
    for (uint32_t value : { static_cast<uint32_t>(width), static_cast<uint32_t>(height) })
        for (int shift : { 24, 16, 8, 0 })
            header += static_cast<char>(value >> shift);
    header += std::string("\x08\x06\x00\x00\x00", 5);
    std::string png = "\x89PNG\r\n\x1a\n";
    chunk(png, "IHDR", header);
    chunk(png, "IDAT", compressed);
    chunk(png, "IEND", {});
    return png;
}

// BGRA premultiplied pixels (rows of stride bytes) to a PNG, scaled down by
// a whole step to at most maxWidth (0: full size); step says which.
std::string PngFromBgra(int width, int height, int stride, const uint8_t* pixels, int maxWidth, int& step)
{
    step = maxWidth > 0 ? std::max(1, (width + maxWidth - 1) / maxWidth) : 1;
    const int outWidth = width / step, outHeight = height / step;
    std::vector<uint8_t> rgba(static_cast<size_t>(outWidth) * outHeight * 4);
    for (int y = 0; y < outHeight; ++y) {
        for (int x = 0; x < outWidth; ++x) {
            const uint8_t* in = pixels + static_cast<size_t>(y * step) * stride + static_cast<size_t>(x * step) * 4;
            uint8_t* out = rgba.data() + (static_cast<size_t>(y) * outWidth + x) * 4;
            const int alpha = in[3];
            auto unpremultiply = [alpha](int value) { return alpha ? std::min(255, value * 255 / alpha) : 0; };
            out[0] = unpremultiply(in[2]);
            out[1] = unpremultiply(in[1]);
            out[2] = unpremultiply(in[0]);
            out[3] = alpha;
        }
    }
    return EncodePng(outWidth, outHeight, rgba);
}

// ---------------------------------------------------------------- input

constexpr WPEModifiers kNoModifiers = static_cast<WPEModifiers>(0);

uint32_t NowTime()
{
    return static_cast<uint32_t>(g_get_monotonic_time() / 1000);
}

void Send(WPEView* view, WPEEvent* event)
{
    if (auto type = wpe_event_get_event_type(event); type == WPE_EVENT_POINTER_DOWN || type == WPE_EVENT_KEYBOARD_KEY_DOWN)
        Browser::shared().noteUserGesture(view);
    wpe_view_event(view, event);
    wpe_event_unref(event);
}

struct NamedKey {
    const char* name;
    guint keyval, keycode; // X keysym, XKB keycode (evdev + 8)
};
const NamedKey kKeys[] = {
    { "Enter", 0xff0d, 36 }, { "Return", 0xff0d, 36 }, { "Tab", 0xff09, 23 }, { "Escape", 0xff1b, 9 }, { "Backspace", 0xff08, 22 },
    { "Delete", 0xffff, 119 }, { "ArrowLeft", 0xff51, 113 }, { "ArrowUp", 0xff52, 111 }, { "ArrowRight", 0xff53, 114 },
    { "ArrowDown", 0xff54, 116 }, { "Home", 0xff50, 110 }, { "End", 0xff57, 115 }, { "PageUp", 0xff55, 112 },
    { "PageDown", 0xff56, 117 }, { "Space", 0x20, 65 }, { "Insert", 0xff63, 118 }, { "F1", 0xffbe, 67 }, { "F2", 0xffbf, 68 },
    { "F3", 0xffc0, 69 }, { "F4", 0xffc1, 70 }, { "F5", 0xffc2, 71 }, { "F6", 0xffc3, 72 }, { "F7", 0xffc4, 73 },
    { "F8", 0xffc5, 74 }, { "F9", 0xffc6, 75 }, { "F10", 0xffc7, 76 }, { "F11", 0xffc8, 95 }, { "F12", 0xffc9, 96 },
};

guint KeyvalFor(gunichar character)
{
    if ((character >= 0x20 && character <= 0x7e) || (character >= 0xa0 && character <= 0xff))
        return character;
    if (character == '\n')
        return 0xff0d;
    if (character == '\t')
        return 0xff09;
    return 0x01000000 | character;
}

void PressKey(WPEView* view, guint keyval, guint keycode, WPEModifiers modifiers)
{
    // The physical key, from the display's keymap (pages read event.code).
    if (!keycode) {
        if (WPEKeymap* keymap = wpe_display_get_keymap(wpe_view_get_display(view))) {
            WPEKeymapEntry* entries = nullptr;
            guint count = 0;
            // Only a key of the first layout, plain or with Shift: another
            // layout's or AltGr's would not give this character, and a dead
            // key would start composing. The rest go without a key, as an
            // input method gives them.
            if (wpe_keymap_get_entries_for_keyval(keymap, keyval, &entries, &count)) {
                for (guint i = 0; i < count; ++i) {
                    if (entries[i].group != 0 || entries[i].level > 1)
                        continue;
                    keycode = entries[i].keycode;
                    if (entries[i].level == 1)
                        modifiers = static_cast<WPEModifiers>(modifiers | WPE_MODIFIER_KEYBOARD_SHIFT);
                    break;
                }
            }
            g_free(entries);
        }
    }
    Send(view, wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_DOWN, view, WPE_INPUT_SOURCE_KEYBOARD, NowTime(), modifiers, keycode, keyval));
    Send(view, wpe_event_keyboard_new(WPE_EVENT_KEYBOARD_KEY_UP, view, WPE_INPUT_SOURCE_KEYBOARD, NowTime(), modifiers, keycode, keyval));
}

WPEView* ViewOf(Tab& tab)
{
    if (!tab.view())
        throw ToolError("The tab has no page (not shown since Summit started, or discarded): select it first.");
    auto* view = webkit_web_view_get_wpe_view(tab.view());
    if (!view)
        throw ToolError("The tab's page has no view.");
    return view;
}

} // namespace

void mcpx::WheelStep(Tab& tab, double dy, bool end)
{
    WPEView* view = ViewOf(tab);
    const double px = wpe_view_get_width(view) / 2.0, py = wpe_view_get_height(view) / 2.0;
    Send(view, wpe_event_scroll_new(view, WPE_INPUT_SOURCE_TOUCHPAD, NowTime(), kNoModifiers, 0, end ? 0 : -dy / 2.5, TRUE, end, px, py));
}

namespace {

// ---------------------------------------------------------------- scripts

// Runs a function body in the tab's page ("page": its own world; "isolated":
// a world of Summit's) and answers its value as JSON.
void RunScript(Tab& tab, const std::string& body, const std::string& world, std::function<void(Json)> reply,
    std::function<void(std::string)> fail)
{
    if (!tab.view())
        throw ToolError("The tab has no page (not shown since Summit started, or discarded): select it first.");
    struct Context {
        std::function<void(Json)> reply;
        std::function<void(std::string)> fail;
    };
    // Snapshot's refs (#648) stay in the world for the next call.
    const char* name = world == "isolated" ? "summit-mcp" : nullptr;
    webkit_web_view_call_async_javascript_function(tab.view(), body.c_str(), body.size(), nullptr,
        HeldWorld(name), nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer data) {
            std::unique_ptr<Context> context(static_cast<Context*>(data));
            g_autoptr(GError) error = nullptr;
            g_autoptr(JSCValue) value = webkit_web_view_call_async_javascript_function_finish(WEBKIT_WEB_VIEW(object), result, &error);
            if (error) {
                context->fail(std::string("The script failed: ") + error->message);
                return;
            }
            if (!value || jsc_value_is_undefined(value)) {
                context->reply(nullptr);
                return;
            }
            g_autofree char* text = jsc_value_to_json(value, 0);
            const auto parsed = text ? Json::parse(text, nullptr, false) : Json();
            if (parsed.is_discarded()) {
                g_autofree char* string = jsc_value_to_string(value);
                context->reply(string ? string : "");
            } else
                context->reply(parsed);
        }, new Context { std::move(reply), std::move(fail) });
}

// Where an element is, in the view's pixels, for real input (isolated world).
constexpr const char* kLocate = R"JS(
const element = document.querySelector(selector);
if (!element) return {error: 'No element matches ' + selector};
element.scrollIntoView({block: 'center', inline: 'center'});
const r = element.getBoundingClientRect();
return {x: r.left + r.width / 2, y: r.top + r.height / 2, width: r.width, height: r.height,
    tag: element.tagName.toLowerCase(), text: (element.innerText || element.value || '').slice(0, 80)};
)JS";

constexpr const char* kOutline = R"JS(
const limit = 400;
const items = [];
const path = el => {
    if (el.id) return '#' + CSS.escape(el.id);
    const parts = [];
    for (let e = el; e && e.nodeType === 1 && parts.length < 5; e = e.parentElement) {
        if (e.id) { parts.unshift('#' + CSS.escape(e.id)); break; }
        let part = e.tagName.toLowerCase();
        const parent = e.parentElement;
        if (parent) {
            const same = [...parent.children].filter(c => c.tagName === e.tagName);
            if (same.length > 1) part += ':nth-of-type(' + (same.indexOf(e) + 1) + ')';
        }
        parts.unshift(part);
    }
    return parts.join(' > ');
};
for (const el of document.querySelectorAll('a[href], button, input, select, textarea, [role=button], [onclick], [contenteditable=true], summary')) {
    const r = el.getBoundingClientRect();
    if (!r.width || !r.height) continue;
    const style = getComputedStyle(el);
    if (style.visibility === 'hidden' || style.display === 'none') continue;
    items.push({selector: path(el), tag: el.tagName.toLowerCase(), type: el.type || undefined,
        text: (el.innerText || el.value || el.getAttribute('aria-label') || el.title || el.placeholder || '').trim().slice(0, 80),
        href: el.href || undefined, x: Math.round(r.left + r.width / 2), y: Math.round(r.top + r.height / 2),
        visible: r.bottom > 0 && r.top < innerHeight && r.right > 0 && r.left < innerWidth});
    if (items.length >= limit) break;
}
return {url: location.href, title: document.title, viewport: {width: innerWidth, height: innerHeight, scrollX, scrollY},
    elements: items};
)JS";

// Agent browsing (#648, core/McpAgent.h): McpAgent's scripts in the tab's
// isolated world ("summit-mcp", kept for the document, so refs last until
// it changes). ActScript answers JSON text.
std::string RunIsolated(Browser& browser, const std::string& id, const std::string& script)
{
    const Json value = OnMain([&browser, id, script](auto reply, auto fail) {
        RunScript(ResolveTab(browser, id), "return " + script + ";", "isolated", reply, fail);
    }, 15000);
    return value.is_string() ? value.get<std::string>() : value.dump();
}

Json Answer(const std::string& text)
{
    Json value = Json::parse(text, nullptr, false);
    if (!value.is_object())
        throw ToolError("The page's answer was not understood: " + mcp::Truncate(text, 200));
    if (value.contains("error"))
        throw ToolError(value["error"].get<std::string>());
    return value;
}

// Acts on the element arguments name: in the tab on screen with real
// pointer and key events at it (the page sees trusted input); in a
// background tab, or when something covers the element, with the element's
// own click() and value with input events.
summit::mcp::ClickKind ClickArguments(const Json& arguments)
{
    std::string error;
    const auto click = summit::mcp::ClickFrom(arguments, error);
    if (!error.empty())
        throw ToolError(error);
    return click;
}

// Moves to the point (CSS pixels of the view) and clicks there.
void Click(Tab& tab, double x, double y, const summit::mcp::ClickKind& click)
{
    WPEView* view = ViewOf(tab);
    const double zoom = std::max(0.1, tab.zoom());
    const double px = x * zoom, py = y * zoom;
    const guint button = click.button == click.Right ? 3 : click.button == click.Middle ? 2 : 1;
    const auto held = static_cast<WPEModifiers>((click.control ? WPE_MODIFIER_KEYBOARD_CONTROL : 0) | (click.shift ? WPE_MODIFIER_KEYBOARD_SHIFT : 0)
        | (click.alt ? WPE_MODIFIER_KEYBOARD_ALT : 0) | (click.meta ? WPE_MODIFIER_KEYBOARD_META : 0));
    Send(view, wpe_event_pointer_move_new(WPE_EVENT_POINTER_MOVE, view, WPE_INPUT_SOURCE_MOUSE, NowTime(), held, px, py, 0, 0));
    for (int press = 1; press <= click.count; ++press) {
        Send(view, wpe_event_pointer_button_new(WPE_EVENT_POINTER_DOWN, view, WPE_INPUT_SOURCE_MOUSE, NowTime(), held, button, px, py, press));
        Send(view, wpe_event_pointer_button_new(WPE_EVENT_POINTER_UP, view, WPE_INPUT_SOURCE_MOUSE, NowTime(), held, button, px, py, press));
    }
}

Json AgentAct(Browser& browser, const Json& arguments, const std::string& action)
{
    const auto id = mcp::StringArgument(arguments, "tab");
    Json targetArguments = arguments;
    if (action == "type")
        targetArguments.erase("text");
    const Json target = summit::mcp::Target(targetArguments);
    const bool onScreen = Sync([&browser, id] {
        Tab& tab = ResolveTab(browser, id);
        return Json(tab.window().onScreen(tab) && tab.view());
    }).get<bool>();
    Json result;
    const auto how = action == "click" ? ClickArguments(arguments) : summit::mcp::ClickKind { };
    if (onScreen && action == "click")
        result = Answer(RunIsolated(browser, id, summit::mcp::ActScript(target, "locate")));
    const bool reachable = onScreen && !result.value("covered", false);
    // The element's own click() cannot be a right or a double one.
    if (!reachable && !how.Plain()) {
        throw ToolError(onScreen ? "Something covers the element: only a plain click reaches it."
                                 : "The tab is not on screen: only a plain click works in it.");
    }
    if (reachable && action == "click") {
        // After scrolling into view.
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        const double x = result.value("x", 0.0), y = result.value("y", 0.0);
        Sync([&browser, id, x, y, how] {
            Click(ResolveTab(browser, id), x, y, how);
            return Json();
        });
        result["method"] = "input";
    } else if (onScreen && action == "type") {
        result = Answer(RunIsolated(browser, id, summit::mcp::ActScript(target, "focus", { { "clear", mcp::BooleanArgument(arguments, "clear", false) } })));
        if (!result.value("editable", false))
            throw ToolError(result.value("role", std::string("It")) + " " + Json(result.value("name", std::string())).dump() + " takes no text");
        std::string text = mcp::StringArgument(arguments, "text");
        if (mcp::BooleanArgument(arguments, "submit", false))
            text += '\n';
        Sync([&browser, id, text] {
            Tab& tab = ResolveTab(browser, id);
            WPEView* view = ViewOf(tab);
            for (const char* at = text.c_str(); *at; at = g_utf8_next_char(at)) {
                const gunichar character = g_utf8_get_char(at);
                PressKey(view, KeyvalFor(character), character == '\n' ? 36 : character == '\t' ? 23 : 0, kNoModifiers);
            }
            return Json();
        }, 30000);
        result["method"] = "input";
    } else {
        Json options = Json::object();
        if (action == "type") {
            options["text"] = mcp::StringArgument(arguments, "text");
            options["clear"] = mcp::BooleanArgument(arguments, "clear", false);
            options["submit"] = mcp::BooleanArgument(arguments, "submit", false);
        }
        if (action == "select")
            options["value"] = mcp::StringArgument(arguments, "value");
        result = Answer(RunIsolated(browser, id, summit::mcp::ActScript(target, action, options)));
    }
    for (const char* key : { "x", "y", "viewportWidth", "viewportHeight" })
        result.erase(key);
    result["tab"] = Sync([&browser, id] {
        Tab& tab = ResolveTab(browser, id);
        return Json(TabId(tab.window(), tab));
    });
    return result;
}

std::string Hex(const unsigned char* bytes, size_t size)
{
    std::string hex;
    for (size_t i = 0; i < size; ++i) {
        hex += "0123456789abcdef"[bytes[i] >> 4];
        hex += "0123456789abcdef"[bytes[i] & 15];
    }
    return hex;
}


// ---------------------------------------------------------------- the question about a new client

struct ClientQuestion {
    mcp::Caller caller;
    std::function<void(Json)> reply;
    std::function<void()> close;
    int64_t until = 0;
    bool done = false;

    bool gone() const { return caller.gone && caller.gone(); }

    // An answer that comes after the client has gone allows nothing, and
    // nothing remembers it. None is no answer: nobody refused.
    void answer(mcp::Approval approval)
    {
        if (std::exchange(done, true))
            return;
        if (gone())
            approval = mcp::Approval::None;
        if (approval != mcp::Approval::None)
            mcp::Clients::Shared().Approve(caller.session, approval, mcp::SteadySeconds());
        if (approval == mcp::Approval::Always) {
            auto& browser = Browser::shared();
            browser.profile().mcpApprovedClients.insert(mcp::Clients::ClientKey(caller));
            browser.saveSoon();
        }
        reply(approval != mcp::Approval::Denied && approval != mcp::Approval::None);
    }
};

// Asks in the front window; the calling thread waits for the answer. The
// question closes when its client goes (#838), and before OnMain gives up
// after two minutes.
bool AskAboutClient(const mcp::Caller& caller)
{
    try {
        const Json answer = OnMain([caller](auto reply, auto fail) {
            if (caller.gone && caller.gone())
                return fail("the client is gone");
            Window* window = FrontWindow(Browser::shared());
            if (!window || !window->delegate())
                return fail("no window to ask in");
            auto question = std::make_shared<ClientQuestion>();
            question->caller = caller;
            question->reply = reply;
            question->until = mcp::SteadySeconds() + 115;
            question->close = window->delegate()->askMcpClient(caller.client.empty() ? "An MCP client" : caller.client, caller.address,
                [question](mcp::Approval approval) { question->answer(approval); });
            g_timeout_add_full(G_PRIORITY_DEFAULT, 250, [](gpointer data) -> gboolean {
                auto question = *static_cast<std::shared_ptr<ClientQuestion>*>(data);
                if (!question->done && (question->gone() || mcp::SteadySeconds() >= question->until)) {
                    question->answer(mcp::Approval::None);
                    if (question->close)
                        question->close();
                }
                return question->done ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
            }, new std::shared_ptr<ClientQuestion>(question), [](gpointer data) { delete static_cast<std::shared_ptr<ClientQuestion>*>(data); });
        }, 120000);
        return answer.is_boolean() && answer.get<bool>();
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

// ---------------------------------------------------------------- the service

McpService::McpService(Browser& browser)
    : fBrowser(browser)
{
    // Sessions (#648, core/McpClients.h): who is in control changed, or a
    // session ended with agent tabs (Stop, DELETE, idle). Any thread; the
    // windows hear it on the main loop.
    summit::mcp::Clients::Shared().SetListeners([] {
        g_idle_add_once([](gpointer) {
            if (auto* browser = &Browser::shared())
                browser->mcp().controlChanged();
        }, nullptr);
    }, [](const std::vector<std::string>& tabs) {
        auto* list = new std::vector<std::string>(tabs);
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::vector<std::string>> tabs(static_cast<std::vector<std::string>*>(data));
            auto& browser = Browser::shared();
            std::vector<Tab*> closing;
            for (const auto& window : browser.windows())
                for (const auto& tab : window->tabs())
                    if (std::find(tabs->begin(), tabs->end(), TabId(*window, *tab)) != tabs->end())
                        closing.push_back(tab.get());
            for (Tab* tab : closing)
                tab->window().close(*tab);
        }, list);
    });
}

void McpService::controlChanged()
{
    for (const auto& window : fBrowser.windows())
        if (window->delegate())
            window->delegate()->remoteControlChanged();
    // The indicator and the driven tabs lapse kDrivingSeconds after a client's
    // last action: look again then.
    if (fControlSource)
        g_source_remove(fControlSource);
    fControlSource = 0;
    const auto now = summit::mcp::SteadySeconds();
    int64_t lapse = summit::mcp::Clients::Shared().Active(now).seconds;
    for (const auto& driven : summit::mcp::Clients::Shared().DrivenTabs(now)) {
        const int64_t left = driven.when + summit::mcp::Clients::kDrivingSeconds - now;
        lapse = lapse ? std::min(lapse, left) : left;
    }
    if (lapse > 0)
        fControlSource = g_timeout_add_seconds_once(static_cast<guint>(lapse), [](gpointer data) {
            auto* self = static_cast<McpService*>(data);
            self->fControlSource = 0;
            self->controlChanged();
        }, this);
}

std::optional<McpService::Control> McpService::control(const Window& window, const Tab& tab) const
{
    auto& clients = summit::mcp::Clients::Shared();
    const std::string id = TabId(window, tab);
    Control control;
    if (std::string session; clients.AgentTab(id, &session, &control.lean)) {
        control.session = session;
        control.agentTab = true;
        if (const auto caller = clients.Find(session))
            control.client = caller->client;
    }
    for (const auto& driven : clients.DrivenTabs(summit::mcp::SteadySeconds()))
        if (driven.tab == id) {
            control.session = driven.session;
            control.client = driven.client;
        }
    if (control.session.empty())
        return std::nullopt;
    if (control.client.empty())
        control.client = "An MCP client";
    return control;
}

void McpService::stop(const std::string& session)
{
    summit::mcp::Clients::Shared().End(session, true);
    controlChanged();
}

McpService::~McpService()
{
    if (fHttp)
        fHttp->Stop();
}

bool McpService::fromEnvironment() const
{
    for (const char* name : { "SUMMIT_MCP", "SUMMIT_MCP_PORT", "SUMMIT_MCP_TOKEN", "SUMMIT_MCP_LOCAL", "SUMMIT_MCP_PRIVATE", "SUMMIT_MCP_ASK" })
        if (g_getenv(name))
            return true;
    return false;
}

bool McpService::enabled() const
{
    if (const char* value = g_getenv("SUMMIT_MCP"))
        return strcmp(value, "0") != 0;
    return fBrowser.profile().mcpEnabled;
}

uint16_t McpService::port() const
{
    if (const char* value = g_getenv("SUMMIT_MCP_PORT"); value && atoi(value) > 0 && atoi(value) < 65536)
        return static_cast<uint16_t>(atoi(value));
    const int port = fBrowser.profile().mcpPort;
    return port > 0 && port < 65536 ? static_cast<uint16_t>(port) : 7790;
}

bool McpService::localOnly() const
{
    if (const char* value = g_getenv("SUMMIT_MCP_LOCAL"))
        return strcmp(value, "0") != 0;
    return fBrowser.profile().mcpLocalOnly;
}

bool McpService::privateWindows() const
{
    if (const char* value = g_getenv("SUMMIT_MCP_PRIVATE"))
        return strcmp(value, "0") != 0;
    return fBrowser.profile().mcpPrivateWindows;
}

std::string McpService::token() const
{
    if (const char* value = g_getenv("SUMMIT_MCP_TOKEN"); value && *value)
        return value;
    return fBrowser.profile().mcpToken;
}

std::string McpService::ensureToken()
{
    if (!token().empty())
        return token();
    newToken();
    return token();
}

void McpService::newToken()
{
    unsigned char bytes[32];
    if (RAND_bytes(bytes, sizeof(bytes)) != 1)
        return;
    fBrowser.profile().mcpToken = Hex(bytes, sizeof(bytes));
    fBrowser.saveSoon();
    if (running())
        apply();
}

bool McpService::running() const
{
    return fHttp && fHttp->IsRunning();
}

void McpService::apply()
{
    gPrivateAllowed = privateWindows();
    const bool wasRunning = running();
    if (fHttp) {
        fHttp->Stop();
        fHttp.reset();
    }
    fListening.clear();
    fError.clear();
    if (enabled()) {
        mcplog::Start();
        if (!fServer)
            registerTools();
        mcp::HttpOptions options;
        options.address = localOnly() ? "127.0.0.1" : "0.0.0.0";
        options.port = port();
        options.token = ensureToken();
        // Client approval (#648): Preferences › Developer's "Ask before new
        // MCP clients act" (new profiles; not test profiles saved before
        // it); clients from other computers are asked too, unless allowed
        // always. The front window asks.
        summit::mcp::Clients::Shared().SetAlwaysApproved(fBrowser.profile().mcpApprovedClients);
        options.askLocalClients = true;
        // A copy started by a script with its own token is driven by that
        // script, and nobody is there to answer: it is not asked.
        // SUMMIT_MCP_ASK=1 asks anyway (testing the question), =0 never.
        bool ask = fBrowser.profile().mcpAskClients;
        if (const char* value = g_getenv("SUMMIT_MCP_TOKEN"); value && *value) ask = false;
        if (const char* value = g_getenv("SUMMIT_MCP_ASK"); value && *value) ask = strcmp(value, "0") != 0;
        if (ask)
            options.approve = AskAboutClient;
        fHttp = std::make_unique<mcp::HttpServer>(fServer, options);
        fError = fHttp->Start();
        if (!fError.empty()) {
            g_warning("Summit: the MCP server could not start: %s", log::Plain(fError));
            fHttp.reset();
        } else {
            fListening = "http://" + std::string(localOnly() ? "127.0.0.1" : "0.0.0.0") + ":" + std::to_string(fHttp->BoundPort()) + "/mcp";
            g_message("Summit: MCP server listening on %s (%zu tools)", log::Plain(fListening), fServer->ToolCount());
        }
    }
    if (wasRunning != running())
        for (const auto& window : fBrowser.windows())
            if (window->delegate())
                window->delegate()->remoteControlChanged();
}

std::string McpService::status() const
{
    if (!enabled())
        return "Off";
    if (!running())
        return fError.empty() ? "Not running" : "Could not start: " + fError;
    std::string text = "Listening on " + fListening + " · " + std::to_string(fServer->ToolCount()) + " tools · "
        + std::to_string(fHttp->RequestCount()) + " requests";
    if (!fHttp->LastPeer().empty())
        text += ", the last from " + fHttp->LastPeer();
    return text;
}

std::string McpService::clientConfiguration() const
{
    const std::string host = localOnly() ? "127.0.0.1" : g_get_host_name();
    const std::string url = "http://" + host + ":" + std::to_string(port()) + "/mcp";
    Json entry = { { "mcpServers", { { "summit", { { "type", "http" }, { "url", url },
                                                   { "headers", { { "Authorization", "Bearer " + token() } } } } } } } };
    return entry.dump(2) + "\n\nclaude mcp add --transport http summit " + url + " --header \"Authorization: Bearer " + token() + "\"\n";
}

std::string McpService::remoteControlDescription(const Window& window) const
{
    if (!running() || (window.isPrivate() && !gPrivateAllowed))
        return {};
    const auto activity = summit::mcp::Clients::Shared().Active(summit::mcp::SteadySeconds());
    if (!activity)
        return {};
    return (activity.client.empty() ? std::string("An MCP client") : activity.client) + " is using Summit (MCP server on " + fListening + (localOnly() ? ", this computer only" : ", every network interface")
        + "). Preferences › Developer turns it off.";
}

// ---------------------------------------------------------------- the tools

void McpService::registerTools()
{
    fServer = std::make_shared<mcp::Server>("summit-linux", SUMMIT_VERSION,
        "Summit (Linux) from the inside: tabs list windows and tabs (ids \"WINDOW.TAB\"); dom outline lists a page's "
        "elements with selectors and points for click; evaluate runs JavaScript; screenshot shows a tab; processes, "
        "threads, cpu and memory cover Summit's and the engine's processes; logs reads standard error.");
    Browser& browser = fBrowser;
    auto* self = this;

    fServer->Add({ "summit_info", "Summit's version, profile, process, engine, display and graphics, and this server's settings.",
        Schema(), [&browser, self](const Json&) {
            Json info = Sync([&browser, self] {
                size_t tabs = 0;
                for (const auto& window : browser.windows())
                    tabs += std::count_if(window->tabs().begin(), window->tabs().end(), [](auto& tab) { return !tab->mirror(); });
                return Json { { "version", SUMMIT_VERSION }, { "pid", getpid() },
                    { "engine", std::to_string(webkit_get_major_version()) + "." + std::to_string(webkit_get_minor_version()) + "."
                            + std::to_string(webkit_get_micro_version()) },
                    { "profile", browser.dataDirectory().string() }, { "windows", browser.windows().size() }, { "tabs", tabs },
                    { "inspector", browser.inspectorAddress() }, { "mcp", { { "port", self->port() }, { "local_only", self->localOnly() },
                                                                              { "private_windows", self->privateWindows() } } } };
            });
            for (const char* name : { "XDG_CURRENT_DESKTOP", "XDG_SESSION_TYPE", "WAYLAND_DISPLAY", "DISPLAY", "LIBVA_DRIVER_NAME",
                     "GST_PLUGIN_FEATURE_RANK", "WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS" })
                if (const char* value = g_getenv(name))
                    info["environment"][name] = value;
            info["kernel"] = mcp::Truncate(ReadFile("/proc/version", 512), 300);
            return ToolResult::Data(info);
        } });

    fServer->Add({ "tabs", "The windows and their tabs: ids (\"WINDOW.TAB\" for the other tools), addresses, titles, loading, "
                           "the shown tab. Private windows only when Preferences › Developer allows them.",
        Schema(), [&browser](const Json&) {
            return ToolResult::Data(Sync([&browser] {
                Json windows = Json::array();
                for (const auto& window : browser.windows()) {
                    if (window->isPrivate() && !gPrivateAllowed)
                        continue;
                    Json tabs = Json::array();
                    for (const auto& listed : window->listedTabs(false)) {
                        if (listed.tab) {
                            if (listed.tab->mirror()) continue;
                            tabs.push_back(TabJson(*window, *listed.tab));
                            continue;
                        }
                        // A pinned tab not used in this window yet: the tools
                        // take its id as any other.
                        tabs.push_back({ { "id", std::to_string(window->id()) + "." + std::to_string(listed.id) }, { "url", listed.url },
                            { "title", listed.title }, { "display_title", listed.title }, { "selected", false }, { "loading", false },
                            { "pinned", true }, { "container", listed.container }, { "has_page", false }, { "space", listed.space } });
                    }
                    Json entry = { { "id", window->id() }, { "private", window->isPrivate() }, { "web_app", window->webApp() },
                        { "active", window->delegate() && window->delegate()->windowIsActive() }, { "tabs", tabs },
                        { "can_undo_close", window->canUndoClose() } };
                    // A link preview (#645): its page and the tab it is over.
                    if (const Tab* preview = window->preview()) {
                        const Tab* source = window->find(window->previewSource());
                        entry["preview"] = { { "id", preview->id() }, { "url", CurrentURL(*preview) }, { "title", preview->title() },
                            { "source", source ? TabId(*window, *source) : std::string() } };
                    }
                    // Spaces (#685): the window's list, the one it shows marked.
                    if (window->spacesOn()) {
                        Json spaces = Json::array();
                        for (const auto& space : browser.spaces())
                            spaces.push_back({ { "id", space.id }, { "name", space.space.name }, { "icon", space.space.icon },
                                { "color", space.space.color }, { "container", space.container },
                                { "active", space.id == window->activeSpace().id }, { "locked", !browser.mayShowSpace(space.id) } });
                        entry["spaces"] = std::move(spaces);
                    }
                    // A private window with Tor (#556), and how tor is doing.
                    if (window->isTor()) {
                        const auto& tor = browser.torState();
                        entry["tor"] = { { "phase", tor.phase }, { "progress", tor.progress }, { "error", tor.error } };
                    }
                    windows.push_back(std::move(entry));
                }
                return windows;
            }));
        } });

    fServer->Add({ "containers", "The containers (#528, Firefox's contextualIdentities): id, name, color and icon. "
                                 "open_tab's container opens a tab in one; tabs gives each tab's (0 for none).",
        Schema(), [&browser](const Json&) {
            return ToolResult::Data(Sync([&browser] {
                Json list = Json::array();
                for (const auto& container : browser.containers())
                    list.push_back({ { "id", container.id }, { "name", container.name }, { "color", container.color },
                        { "colorCode", Browser::containerColorCode(container.color) }, { "icon", container.icon } });
                return list;
            }));
        } });

    fServer->Add({ "open_tab", "Opens an address in a new tab (of the window given, else the front one). agent: the tab is "
                               "this MCP session's (in the background unless background is false) and closes when the session "
                               "ends or the person stops it; lean: its pages load no images and play nothing by themselves.",
        Schema().String("url", "The address (or words to search for).", true).Integer("window", "A window id from tabs.")
            .Boolean("background", "Leave the shown tab as it is.")
            .Integer("container", "A container's id (containers lists them), for a tab in it.")
            .Boolean("agent", "The session's own tab (#648), closed with it.").Boolean("lean", "No images or autoplay in it."),
        [&browser](const Json& arguments) {
            const auto url = mcp::StringArgument(arguments, "url");
            const auto windowId = mcp::IntegerArgument(arguments, "window", 0, 0);
            const bool agent = mcp::BooleanArgument(arguments, "agent", false);
            const bool lean = mcp::BooleanArgument(arguments, "lean", false);
            const bool background = mcp::BooleanArgument(arguments, "background", agent);
            const auto container = mcp::IntegerArgument(arguments, "container", 0, 0);
            const std::string session = summit::mcp::CurrentCaller().session;
            if (agent && session.empty())
                throw ToolError("Agent tabs belong to an MCP session: the client sends Mcp-Session-Id.");
            return ToolResult::Data(Sync([&browser, url, windowId, background, container, agent, lean, session] {
                Window* window = nullptr;
                for (const auto& candidate : browser.windows())
                    if (windowId && candidate->id() == static_cast<uint64_t>(windowId))
                        window = candidate.get();
                if (!window)
                    window = FrontWindow(browser);
                if (!window)
                    throw ToolError("There is no window; open_window opens one.");
                if (window->isPrivate() && !gPrivateAllowed)
                    throw ToolError("That window is private.");
                if (container && (window->isPrivate() || !browser.findContainer(static_cast<uint32_t>(container))))
                    throw ToolError(window->isPrivate() ? "Private windows have no containers." : "There is no such container.");
                Tab& tab = window->newTab({}, !background, nullptr, 0, static_cast<uint32_t>(container));
                if (lean)
                    browser.setLean(tab, true);
                if (agent)
                    summit::mcp::Clients::Shared().AddAgentTab(session, TabId(*window, tab), lean);
                window->go(url, &tab);
                Json entry = TabJson(*window, tab);
                entry["agent"] = agent;
                entry["lean"] = lean;
                return entry;
            }));
        }, false });

    fServer->Add({ "open_window", "Opens a new window, with an address.",
        Schema().String("url", "The address.").Boolean("private", "A private window (only when Preferences › Developer allows them).")
            .Boolean("tor", "A private window with Tor (as private)."),
        [&browser](const Json& arguments) {
            const auto url = mcp::StringArgument(arguments, "url");
            const bool tor = mcp::BooleanArgument(arguments, "tor", false);
            const bool isPrivate = mcp::BooleanArgument(arguments, "private", false) || tor;
            if (isPrivate && !gPrivateAllowed)
                throw ToolError("Private windows are left to the person (Preferences › Developer › also in private windows).");
            return ToolResult::Data(Sync([&browser, url, isPrivate, tor] {
                Window* window = tor ? (browser.torWindowFactory ? browser.torWindowFactory() : nullptr)
                                     : !isPrivate ? browser.newNormalWindow() : browser.windowFactory ? browser.windowFactory(true) : nullptr;
                if (!window)
                    throw ToolError("Could not open a window.");
                const bool shared = !window->isPrivate() && browser.profile().tabPreferences.shareAcrossWindows;
                Tab& tab = shared ? window->newTab(url)
                    : window->tabs().empty() ? window->newTab({}) : *window->tabs().front();
                if (!shared && !url.empty())
                    window->go(url, &tab);
                if (window->delegate())
                    window->delegate()->presentWindow();
                return TabJson(*window, tab);
            }));
        }, false });

    fServer->Add({ "navigate", "Loads an address in a tab, or goes back, forward, reloads or stops; waits for the load to finish "
                               "(at most wait seconds).",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("url", "The address to load.")
            .Enum("action", "Instead of url.", { "back", "forward", "reload", "reload_bypassing_cache", "stop" })
            .Integer("wait", "Seconds to wait for the load (0: do not wait; default 15)."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto url = mcp::StringArgument(arguments, "url");
            const auto action = mcp::StringArgument(arguments, "action");
            const int wait = static_cast<int>(mcp::IntegerArgument(arguments, "wait", 15, 0, 120));
            if (url.empty() && action.empty())
                throw ToolError("Give url or action.");
            const uint64_t tabId = Sync([&browser, id, url, action] {
                Tab& tab = ResolveTab(browser, id);
                if (!url.empty())
                    tab.window().go(url, &tab);
                else if (action == "back")
                    browser.goBack(tab, summit::LoadStart::Page);
                else if (action == "forward")
                    browser.goForward(tab, summit::LoadStart::Page);
                else if (action == "reload" || action == "reload_bypassing_cache")
                    browser.reload(tab, action == "reload_bypassing_cache", summit::LoadStart::Page);
                else if (action == "stop")
                    browser.stop(tab);
                return Json(tab.id());
            }).get<uint64_t>();
            // The load starts on the main loop; then it is waited for.
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(wait);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            Json state;
            do {
                state = Sync([&browser, tabId] {
                    for (const auto& window : browser.windows())
                        if (Tab* tab = window->find(tabId))
                            return TabJson(*window, *tab);
                    throw ToolError("The tab went away.");
                });
                if (!state.value("loading", false))
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            } while (std::chrono::steady_clock::now() < deadline);
            return ToolResult::Data(state);
        }, false });

    fServer->Add({ "tab_control", "Selects, closes, mutes, pins or zooms a tab, or reloads it; tiles it (#336): tile it beside "
                                  "another tab (with, side), untile it, end its tiling, arrange the tiling, move a splitter, or "
                                  "turn follower mode on or off.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).")
            .Enum("action", "What to do.", { "select", "close", "mute", "unmute", "pin", "unpin", "zoom", "discard", "tile", "untile",
                "end_tiling", "arrange", "splitter", "follower_on", "follower_off", "new_tor_connection" }, true)
            .Number("zoom", "For zoom: the level (1 is 100 %).")
            .String("with", "For tile: the tab to tile beside (its tiling is joined).")
            .Enum("side", "For tile: which side of with (default right).", { "left", "right", "top", "bottom" })
            .Enum("arrangement", "For arrange.", { "side-by-side", "stacked", "grid" })
            .Integer("index", "For splitter: which one (tabs gives the count).")
            .Number("position", "For splitter: where its gap starts, in page-area pixels."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto action = mcp::StringArgument(arguments, "action");
            const double zoom = mcp::NumberArgument(arguments, "zoom", 1);
            const auto with = mcp::StringArgument(arguments, "with");
            const auto side = mcp::StringArgument(arguments, "side");
            const auto arrangement = mcp::StringArgument(arguments, "arrangement");
            const auto index = mcp::IntegerArgument(arguments, "index", 0, 0, 16);
            const double position = mcp::NumberArgument(arguments, "position", 0);
            return ToolResult::Data(Sync([&browser, id, action, zoom, with, side, arrangement, index, position] {
                Tab& tab = ResolveTab(browser, id);
                Window& window = tab.window();
                const std::string tabId = TabId(window, tab);
                if (action == "tile") {
                    Tab& anchor = ResolveTab(browser, with);
                    auto where = side == "left" ? summit::TileSide::Left : side == "top" ? summit::TileSide::Top
                        : side == "bottom" ? summit::TileSide::Bottom : summit::TileSide::Right;
                    if (auto error = window.tile(tab, anchor, where); !error.empty())
                        throw ToolError(error);
                } else if (action == "untile" || action == "end_tiling") {
                    if (!(action == "untile" ? window.untile(tab) : window.endTiling(tab)))
                        throw ToolError("The tab is not tiled.");
                } else if (action == "arrange") {
                    auto chosen = summit::ParseTileArrangement(arrangement);
                    if (!chosen || !window.arrangeTiling(tab, *chosen))
                        throw ToolError("Give an arrangement, for a tiled tab.");
                } else if (action == "splitter") {
                    if (window.shownTiling() != window.tilingOf(tab) || !window.delegate()
                        || !window.moveTileSplitter(tab, static_cast<size_t>(index), static_cast<float>(position), window.delegate()->tileAreaRect()))
                        throw ToolError("No such splitter (the tab's tiling must be on screen), or it cannot move there.");
                } else if (action == "new_tor_connection") {
                    if (!tab.isTor())
                        throw ToolError("Not a Tor window's tab.");
                    browser.newTorConnection(tab);
                } else if (action == "follower_on" || action == "follower_off") {
                    if (!window.setFollower(tab, action == "follower_on"))
                        throw ToolError("The tab is not tiled.");
                } else if (action == "select") {
                    window.select(tab);
                    if (window.delegate())
                        window.delegate()->presentWindow();
                } else if (action == "close") {
                    window.close(tab);
                    return Json { { "id", tabId }, { "closed", true } };
                } else if (action == "mute" || action == "unmute")
                    browser.setMuted(tab, action == "mute");
                else if (action == "pin" || action == "unpin")
                    browser.setPinned(tab, action == "pin");
                else if (action == "zoom")
                    browser.setZoom(tab, std::clamp(zoom, 0.25, 5.0));
                else if (action == "discard")
                    browser.discard(tab);
                return TabJson(window, tab);
            }));
        }, false });

    fServer->Add({ "screenshot", "A PNG of a tab's page as it shows (or the whole document), from the engine.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").Boolean("full_page", "The whole document, not only what shows.")
            .Integer("max_width", "Scale down to at most this width (default 1600)."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const bool full = mcp::BooleanArgument(arguments, "full_page", false);
            const int maxWidth = static_cast<int>(mcp::IntegerArgument(arguments, "max_width", 1600, 64, 8192));
            Json shot = OnMain([&browser, id, full](auto reply, auto fail) {
                Tab& tab = ResolveTab(browser, id);
                if (!tab.view())
                    throw ToolError("The tab has no page (not shown since Summit started, or discarded): select it first.");
                struct Context {
                    std::function<void(Json)> reply;
                    std::function<void(std::string)> fail;
                };
                webkit_web_view_get_snapshot(tab.view(), full ? WEBKIT_SNAPSHOT_REGION_FULL_DOCUMENT : WEBKIT_SNAPSHOT_REGION_VISIBLE,
                    WEBKIT_SNAPSHOT_OPTIONS_NONE, nullptr, [](GObject* object, GAsyncResult* result, gpointer data) {
                        std::unique_ptr<Context> context(static_cast<Context*>(data));
                        g_autoptr(GError) error = nullptr;
                        g_autoptr(WebKitImage) image = webkit_web_view_get_snapshot_finish(WEBKIT_WEB_VIEW(object), result, &error);
                        if (!image) {
                            context->fail(std::string("The engine made no picture: ") + (error ? error->message : "unknown"));
                            return;
                        }
                        GBytes* bytes = webkit_image_as_bytes(image); // The image's (transfer none).
                        gsize size = 0;
                        auto* data8 = static_cast<const uint8_t*>(g_bytes_get_data(bytes, &size));
                        context->reply({ { "width", webkit_image_get_width(image) }, { "height", webkit_image_get_height(image) },
                            { "stride", webkit_image_get_stride(image) }, { "pixels", mcp::Base64(data8, size) } });
                    }, new Context { reply, fail });
            }, 20000);
            // Off the main loop: BGRA premultiplied to RGBA, scaled, PNG.
            const int width = shot["width"], height = shot["height"], stride = shot["stride"];
            gsize decoded = 0;
            g_autofree guchar* pixels = g_base64_decode(shot["pixels"].get<std::string>().c_str(), &decoded);
            if (width <= 0 || height <= 0 || decoded < static_cast<gsize>(stride) * height)
                throw ToolError("The engine's picture is incomplete.");
            int step = 1;
            const auto png = PngFromBgra(width, height, stride, pixels, maxWidth, step);
            return ToolResult::Image(mcp::Base64(png.data(), png.size()), "image/png",
                std::to_string(width) + "×" + std::to_string(height) + " view pixels" + (step > 1 ? ", shown at 1/" + std::to_string(step) : ""));
        } });

    fServer->Add({ "page_frame", "The last frame the engine presented to a tab's view, as it reached the browser (device pixels, "
                                 "before the window draws it): compare with screenshot (what the engine snapshots) and page_render "
                                 "(what WebCore paints).",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).")
            .Integer("max_width", "Scale down to at most this width (default 1600, 0: full size)."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const int maxWidth = static_cast<int>(mcp::IntegerArgument(arguments, "max_width", 1600, 0, 16384));
            auto picture = std::make_shared<frames::Picture>();
            const Json answer = Sync([&browser, id, picture] {
                Tab& tab = ResolveTab(browser, id);
                if (!tab.view())
                    throw ToolError("The tab has no page (not shown since Summit started, or discarded): select it first.");
                if (!frames::Grab(webkit_web_view_get_wpe_view(tab.view()), *picture))
                    throw ToolError("The view has no frame (nothing presented yet).");
                return Json(TabId(tab.window(), tab));
            }, 10000);
            int step = 1;
            const auto png = PngFromBgra(picture->width, picture->height, picture->stride, picture->pixels.data(), maxWidth, step);
            return ToolResult::Image(mcp::Base64(png.data(), png.size()), "image/png",
                "Last frame presented to tab " + answer.get<std::string>() + ", " + std::to_string(picture->width) + "×"
                    + std::to_string(picture->height) + " device px" + (step > 1 ? ", shown at 1/" + std::to_string(step) : ""));
        } });

    fServer->Add({ "frame_stats", "Frames the engine delivered to a tab's view over the last seconds (default 5): frames per second, "
                                  "gaps between frames (median, 95th percentile, longest, counts over 33/50/100 ms), the longest wait "
                                  "before a frame reached the screen. Use while scrolling, playing video or animating; an idle page "
                                  "delivers no frames. With scroll=true a wheel burst of 60 notches at 60 per second is sent first and "
                                  "measured.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").Number("seconds", "Window to report (0.1-60, default 5).")
            .Boolean("scroll", "Scroll the page first (a burst; then the report covers it).")
            .Number("delta", "For scroll: notches per event (positive down, default 3)."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            double seconds = mcp::NumberArgument(arguments, "seconds", 5);
            if (mcp::BooleanArgument(arguments, "scroll", false)) {
                const double delta = mcp::NumberArgument(arguments, "delta", 3);
                // Wheel notches, as a fast mouse wheel sends them.
                for (int i = 0; i < 60; ++i) {
                    Sync([&browser, id, delta] {
                        Tab& tab = ResolveTab(browser, id);
                        WPEView* view = ViewOf(tab);
                        const double x = wpe_view_get_width(view) / 2.0, y = wpe_view_get_height(view) / 2.0;
                        Send(view, wpe_event_scroll_new(view, WPE_INPUT_SOURCE_MOUSE, NowTime(), kNoModifiers, 0, -delta, FALSE, FALSE, x, y));
                        return Json();
                    }, 3000);
                    std::this_thread::sleep_for(std::chrono::milliseconds(16));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(400));
                if (!mcp::HasArgument(arguments, "seconds"))
                    seconds = 1.5;
            }
            seconds = std::clamp(seconds, 0.1, 60.0);
            return ToolResult::Data(Sync([&browser, id, seconds] {
                Tab& tab = ResolveTab(browser, id);
                Json report = Json::object();
                report["tab"] = TabId(tab.window(), tab);
                report["frames"] = frames::Report(tab.view() ? webkit_web_view_get_wpe_view(tab.view()) : nullptr, seconds);
                return report;
            }));
        } });

    fServer->Add({ "evaluate", "Runs JavaScript in a tab's page and answers its value (JSON). mode expression (default): the "
                               "script is one expression; body: a function body that returns, await allowed. world page (default): "
                               "the page's own scripts' world; isolated: a world of Summit's the page cannot see.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("script", "The JavaScript.", true)
            .Enum("mode", "expression or body.", { "expression", "body" }).Enum("world", "page or isolated.", { "page", "isolated" }),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto script = mcp::StringArgument(arguments, "script");
            const auto world = mcp::StringArgument(arguments, "world", "page");
            const auto body = mcp::StringArgument(arguments, "mode", "expression") == "body" ? script : "return (" + script + "\n);";
            const Json value = OnMain([&browser, id, body, world](auto reply, auto fail) {
                RunScript(ResolveTab(browser, id), body, world, reply, fail);
            }, 30000);
            return ToolResult::Data(Json { { "value", value } });
        }, false });

    fServer->Add({ "dom", "A tab's page: outline (default; the visible links, buttons and fields with selectors and points for "
                          "click), text (what the page shows), or html (of the selector, else the document).",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").Enum("what", "outline, text or html.", { "outline", "text", "html" })
            .String("selector", "For html: a CSS selector.").Integer("limit", "Most characters of text or html (default 20000)."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto what = mcp::StringArgument(arguments, "what", "outline");
            const auto selector = mcp::StringArgument(arguments, "selector");
            const auto limit = static_cast<size_t>(mcp::IntegerArgument(arguments, "limit", 20000, 100, 2000000));
            std::string body;
            if (what == "outline")
                body = kOutline;
            else if (what == "text")
                body = "return document.body ? document.body.innerText : document.documentElement.textContent;";
            else
                body = "const e = " + (selector.empty() ? std::string("document.documentElement") : "document.querySelector(" + Json(selector).dump() + ")")
                    + "; return e ? e.outerHTML : null;";
            const Json value = OnMain([&browser, id, body](auto reply, auto fail) {
                RunScript(ResolveTab(browser, id), body, "isolated", reply, fail);
            }, 30000);
            if (value.is_string())
                return ToolResult::Text(mcp::Truncate(value.get<std::string>(), limit));
            if (value.is_null())
                throw ToolError("Nothing matches " + selector + ".");
            return ToolResult::Data(value);
        } });

    // Agent browsing (#648, docs/mcp.md): the page's interactive elements
    // with refs, and actions by ref.
    fServer->Add({ "snapshot", "The page's interactive elements and headings as short lines: role, accessible name, state and a "
                               "ref (- button \"Save\" [ref=e30]). Act on them with click, type_text and select_option by ref "
                               "(or by role and name, text or label). Refs last for one page: after a navigation take a new "
                               "snapshot. Much smaller than dom or a screenshot; runs in Summit's own isolated world.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").Integer("limit", "Most elements listed (default 400)."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const std::string text = RunIsolated(browser, id,
                summit::mcp::SnapshotScript(static_cast<int>(mcp::IntegerArgument(arguments, "limit", 400, 1, 5000))));
            const std::string tab = Sync([&browser, id] {
                Tab& tab = ResolveTab(browser, id);
                return Json(TabId(tab.window(), tab));
            });
            return ToolResult::Text(text + "\n(tab " + tab + ", " + std::to_string(text.size()) + " bytes)");
        } });
    fServer->Add({ "select_option", "Chooses an option of a list (a select element) named by ref, role and name, or label: by the "
                                    "option's value or its text.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("ref", "The list's ref from snapshot.")
            .String("role", "Its role (combobox, listbox), with name.").String("name", "Its accessible name.")
            .String("label", "Its label.").String("value", "The option's value or text.", true),
        [&browser](const Json& arguments) {
            if (!summit::mcp::HasTarget(arguments))
                throw ToolError("Name the list: ref, role and name, or label.");
            return ToolResult::Data(AgentAct(browser, arguments, "select"));
        }, false });

    // Real input, as the person's: the page sees trusted events (and a user
    // gesture), at a point of the view or an element's centre.
    fServer->Add({ "click", "Clicks in a tab's page like the person would (real pointer events): at an element (a CSS selector, "
                            "scrolled into view) or a point in the view (x, y; dom outline gives both).",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("selector", "A CSS selector.")
            .String("ref", "An element's ref from snapshot (e12).").String("role", "Its role (button, link, textbox...), with name.")
            .String("name", "Its accessible name.").String("text", "Its visible text.").String("label", "A field's label or placeholder.")
            .Number("x", "View pixels from the left.").Number("y", "View pixels from the top.")
            .Enum("button", "left (default), middle or right.", { "left", "middle", "right" }).Integer("count", "2 for a double click.")
            .String("modifiers", "Keys held during the click: Shift, Ctrl, Alt or Meta, joined with + (\"Ctrl+Shift\")."),
        [&browser](const Json& arguments) {
            // An element by ref, role and name, text or label (#648).
            if (summit::mcp::HasTarget(arguments))
                return ToolResult::Data(AgentAct(browser, arguments, "click"));
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto selector = mcp::StringArgument(arguments, "selector");
            double x = mcp::NumberArgument(arguments, "x", -1), y = mcp::NumberArgument(arguments, "y", -1);
            const auto how = ClickArguments(arguments);
            Json target = { { "x", x }, { "y", y } };
            if (!selector.empty()) {
                target = OnMain([&browser, id, selector](auto reply, auto fail) {
                    RunScript(ResolveTab(browser, id), "const selector = " + Json(selector).dump() + ";\n" + kLocate, "isolated", reply, fail);
                }, 15000);
                if (target.contains("error"))
                    throw ToolError(target["error"].get<std::string>());
                // After scrolling into view.
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
            }
            if (target.value("x", -1.0) < 0 || target.value("y", -1.0) < 0)
                throw ToolError("Give selector, or x and y.");
            Sync([&browser, id, target, how] {
                Click(ResolveTab(browser, id), target["x"].get<double>(), target["y"].get<double>(), how);
                return Json();
            });
            target["clicked"] = true;
            return ToolResult::Data(target);
        }, false });

    fServer->Add({ "type_text", "Types text into a tab's page with real key events (into the focused field; selector clicks a field "
                                "first). A field named by ref (from snapshot), role and name, or label is focused first (clear "
                                "replaces its text, submit presses Enter after); in a background tab its value is set with input events.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("text", "What to type (\\n is Enter).", true)
            .String("selector", "A field to click into first.").String("ref", "A field's ref from snapshot (e12).")
            .String("role", "Its role, with name.").String("name", "Its accessible name.").String("label", "Its label or placeholder.")
            .Boolean("clear", "Replace the field's text.").Boolean("submit", "Submit its form after (Enter)."),
        [&browser, self](const Json& arguments) {
            Json targetArguments = arguments;
            targetArguments.erase("text");
            if (summit::mcp::HasTarget(targetArguments))
                return ToolResult::Data(AgentAct(browser, arguments, "type"));
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto text = mcp::StringArgument(arguments, "text");
            const auto selector = mcp::StringArgument(arguments, "selector");
            if (!selector.empty()) {
                self->fServer->Call("click", { { "tab", id }, { "selector", selector } });
                // The engine queues pointer and key events apart: the field
                // takes the focus before the first key.
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
            }
            Sync([&browser, id, text] {
                Tab& tab = ResolveTab(browser, id);
                WPEView* view = ViewOf(tab);
                for (const char* at = text.c_str(); *at; at = g_utf8_next_char(at)) {
                    const gunichar character = g_utf8_get_char(at);
                    PressKey(view, KeyvalFor(character), character == '\n' ? 36 : character == '\t' ? 23 : 0, kNoModifiers);
                }
                return Json();
            }, 30000);
            return ToolResult::Text("Typed " + std::to_string(g_utf8_strlen(text.c_str(), -1)) + " characters.");
        }, false });

    fServer->Add({ "press_key", "Presses a key in a tab's page (real key events): Enter, Tab, Escape, Backspace, Delete, arrows "
                                "(ArrowUp ...), Home, End, PageUp, PageDown, Space, F1-F12 or one character, with modifiers "
                                "as \"Ctrl+A\", \"Shift+Tab\", \"Alt+ArrowLeft\".",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("key", "The key.", true),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            std::string key = mcp::StringArgument(arguments, "key");
            unsigned modifiers = 0;
            for (size_t plus; key.size() > 1 && (plus = key.find('+')) != std::string::npos && plus + 1 < key.size();) {
                const std::string name = key.substr(0, plus);
                if (name == "Ctrl" || name == "Control")
                    modifiers |= WPE_MODIFIER_KEYBOARD_CONTROL;
                else if (name == "Shift")
                    modifiers |= WPE_MODIFIER_KEYBOARD_SHIFT;
                else if (name == "Alt")
                    modifiers |= WPE_MODIFIER_KEYBOARD_ALT;
                else if (name == "Meta" || name == "Super")
                    modifiers |= WPE_MODIFIER_KEYBOARD_META;
                else
                    throw ToolError("Unknown modifier " + name + ".");
                key.erase(0, plus + 1);
            }
            guint keyval = 0, keycode = 0;
            for (const auto& named : kKeys)
                if (key == named.name)
                    keyval = named.keyval, keycode = named.keycode;
            if (!keyval) {
                if (g_utf8_strlen(key.c_str(), -1) != 1)
                    throw ToolError("Unknown key " + key + ".");
                keyval = KeyvalFor(g_utf8_get_char(key.c_str()));
                // Letters with Ctrl: the lower-case keysym, as a keyboard gives.
                if ((modifiers & WPE_MODIFIER_KEYBOARD_CONTROL) && keyval >= 'A' && keyval <= 'Z' && !(modifiers & WPE_MODIFIER_KEYBOARD_SHIFT))
                    keyval += 'a' - 'A';
            }
            Sync([&browser, id, keyval, keycode, modifiers] {
                Tab& tab = ResolveTab(browser, id);
                PressKey(ViewOf(tab), keyval, keycode, static_cast<WPEModifiers>(modifiers));
                return Json();
            });
            return ToolResult::Text("Pressed " + mcp::StringArgument(arguments, "key") + ".");
        }, false });

    fServer->Add({ "scroll", "Scrolls a tab's page with real wheel events (delta in view pixels; positive y goes down), at a point "
                             "(default: the middle of the view).",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").Number("dy", "Pixels down (negative: up).")
            .Number("dx", "Pixels right.").Number("x", "Where, from the left.").Number("y", "Where, from the top."),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const double dy = mcp::NumberArgument(arguments, "dy", 400), dx = mcp::NumberArgument(arguments, "dx", 0);
            const double x = mcp::NumberArgument(arguments, "x", -1), y = mcp::NumberArgument(arguments, "y", -1);
            Sync([&browser, id, dx, dy, x, y] {
                Tab& tab = ResolveTab(browser, id);
                WPEView* view = ViewOf(tab);
                const double px = x >= 0 ? x : wpe_view_get_width(view) / 2.0, py = y >= 0 ? y : wpe_view_get_height(view) / 2.0;
                // The engine scales a touchpad's deltas by 2.5.
                Send(view, wpe_event_scroll_new(view, WPE_INPUT_SOURCE_TOUCHPAD, NowTime(), kNoModifiers, -dx / 2.5, -dy / 2.5, TRUE, FALSE, px, py));
                return Json(Json::array({ px, py }));
            });
            // The gesture ends after a pause, so no momentum carries it past
            // the distance asked for.
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            Sync([&browser, id, x, y] {
                Tab& tab = ResolveTab(browser, id);
                WPEView* view = ViewOf(tab);
                const double px = x >= 0 ? x : wpe_view_get_width(view) / 2.0, py = y >= 0 ? y : wpe_view_get_height(view) / 2.0;
                Send(view, wpe_event_scroll_new(view, WPE_INPUT_SOURCE_TOUCHPAD, NowTime(), kNoModifiers, 0, 0, TRUE, TRUE, px, py));
                return Json();
            });
            return ToolResult::Text("Scrolled.");
        }, false });

    fServer->Add({ "page_protections", "What the protections did on a tab's page: trackers and ads blocked, by site and list, "
                                       "cookies, HTTPS upgrades, hidden elements, tracking parameters, fingerprinting reads.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab)."), [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            return ToolResult::Data(Sync([&browser, id] {
                Tab& tab = ResolveTab(browser, id);
                const auto& protections = tab.protections();
                Json sites = Json::array();
                for (const auto& site : protections.sites) {
                    Json reasons = Json::array();
                    for (const auto& reason : site.reasons)
                        reasons.push_back({ { "kind", reason.kind }, { "list", reason.list }, { "count", reason.count }, { "sample", reason.sampleURL } });
                    sites.push_back({ { "site", site.site }, { "count", site.count }, { "reasons", reasons } });
                }
                Json readers = Json::array();
                for (const auto& reader : protections.readers)
                    readers.push_back({ { "site", reader.site }, { "surfaces", reader.surfaces } });
                return Json { { "url", CurrentURL(tab) }, { "blocked", protections.blocked }, { "redirected", protections.redirected },
                    { "cloaked", protections.cloaked }, { "cookies", protections.cookies }, { "https", protections.https },
                    { "hidden", protections.hidden }, { "parameters", protections.parameters }, { "cookie_notice_hidden", protections.cookieNoticeHidden },
                    { "sites", sites }, { "fingerprint_readers", readers } };
            }));
        } });

    fServer->Add({ "site_shield", "Changes a choice of the shield panel for a tab's site, as the panel does: permission "
                                  "\"content-blocker\" (0 off, 1 Standard, 2 Aggressive, -1 the default level), \"shields\" (0 down, -1 up), "
                                  "\"fingerprinting\" (0 off, -1 on), \"javascript\", \"https-only\", \"hardened\", \"forget\" "
                                  "(core ApplyShieldChange). Not in private windows. Pages of the site load again.",
        Schema().String("tab", "Tab id (empty: the front window's shown tab).").String("permission", "The choice.", true)
            .Integer("state", "Its new state.", true),
        [&browser](const Json& arguments) {
            const auto id = mcp::StringArgument(arguments, "tab");
            const auto permission = mcp::StringArgument(arguments, "permission");
            const auto state = static_cast<int32_t>(mcp::IntegerArgument(arguments, "state", -1, -1, 2));
            return ToolResult::Data(Sync([&browser, id, permission, state] {
                Tab& tab = ResolveTab(browser, id);
                if (!browser.shieldEditable(tab))
                    throw ToolError("This tab's site has no shield choices (a private window, or no site).");
                browser.changeShield(tab, permission, state);
                return Json { { "site", browser.shieldSite(tab) } };
            }));
        }, false });

    fServer->Add({ "content_blocker", "The content blocker: its level, lists and My filters.", Schema(), [](const Json&) {
        auto& service = summit::ContentBlockerService::Shared();
        return ToolResult::Data(Json { { "level", summit::contentblocker::LevelName(service.CurrentLevel()) },
            { "my_filters", mcp::Truncate(service.MyFilters(), 20000) } });
    } });

    fServer->Add({ "downloads", "The downloads list: file, address, state, bytes.", Schema(), [&browser](const Json&) {
        return ToolResult::Data(Sync([&browser] {
            static const char* states[] = { "active", "paused", "succeeded", "failed", "cancelled" };
            Json list = Json::array();
            for (const auto& item : browser.downloads().items()) {
                if (item->isPrivate && !gPrivateAllowed)
                    continue;
                const auto& record = item->record;
                list.push_back({ { "id", item->id }, { "file", record.filename }, { "path", record.path }, { "url", record.url },
                    { "state", states[static_cast<int>(record.state)] }, { "received", record.received }, { "expected", record.expected },
                    { "rate", item->rate }, { "error", record.error } });
            }
            return list;
        }));
    } });

    fServer->Add({ "extensions", "The installed extensions: name, version, loaded or why not, their pages' address.", Schema(),
        [&browser](const Json&) {
            return ToolResult::Data(Sync([&browser] {
                Json list = Json::array();
                for (const auto& extension : browser.extensions().installed())
                    list.push_back({ { "id", extension.identifier }, { "name", extension.name }, { "version", extension.version },
                        { "loaded", extension.loaded }, { "error", extension.error }, { "base_url", extension.baseURL }, { "path", extension.path } });
                return list;
            }));
        } });

    fServer->Add({ "processes", "Summit's processes and the engine's (web, network, sandbox): pid, role, threads, memory, CPU time.",
        Schema(), [](const Json&) {
            Json list = Json::array();
            for (const auto& stat : SummitProcesses())
                list.push_back(ProcessJson(stat));
            return ToolResult::Data(list);
        } });

    fServer->Add({ "threads", "A process's threads (default: Summit's own): names, states, CPU time.",
        Schema().Integer("pid", "A pid from processes."), [](const Json& arguments) {
            const int pid = ProcessArgument(arguments);
            Json list = Json::array();
            for (const auto& [tid, stat] : Threads(pid))
                list.push_back({ { "tid", tid }, { "name", stat.comm }, { "state", std::string(1, stat.state) },
                    { "cpu_seconds", static_cast<double>(stat.ticks) / sysconf(_SC_CLK_TCK) } });
            return ToolResult::Data(Json { { "pid", pid }, { "threads", list } });
        } });

    fServer->Add({ "cpu", "CPU use over an interval: each of Summit's processes, and the busiest threads.",
        Schema().Number("seconds", "How long to measure (default 2, at most 30).").Integer("top", "Threads to list (default 15)."),
        [](const Json& arguments) {
            const double seconds = std::clamp(mcp::NumberArgument(arguments, "seconds", 2), 0.2, 30.0);
            const auto top = static_cast<size_t>(mcp::IntegerArgument(arguments, "top", 15, 1, 200));
            auto sample = [] {
                std::map<std::pair<int, int>, ProcStat> threads;
                for (const auto& process : SummitProcesses())
                    for (const auto& [tid, stat] : Threads(process.pid))
                        threads[{ process.pid, tid }] = stat;
                return threads;
            };
            const auto before = sample();
            std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<int>(seconds * 1000)));
            const auto after = sample();
            const double ticks = sysconf(_SC_CLK_TCK) * seconds;
            std::map<int, double> byProcess;
            std::vector<std::tuple<double, int, int, std::string>> busiest;
            for (const auto& [key, stat] : after) {
                auto found = before.find(key);
                const double percent = found == before.end() ? 0 : (stat.ticks - found->second.ticks) * 100.0 / ticks;
                byProcess[key.first] += percent;
                busiest.emplace_back(percent, key.first, key.second, stat.comm);
            }
            std::sort(busiest.begin(), busiest.end(), [](const auto& a, const auto& b) { return std::get<0>(a) > std::get<0>(b); });
            Json processes = Json::array();
            for (const auto& stat : SummitProcesses())
                processes.push_back({ { "pid", stat.pid }, { "role", Role(stat) }, { "name", stat.comm }, { "cpu_percent", byProcess[stat.pid] } });
            Json threads = Json::array();
            for (size_t i = 0; i < busiest.size() && i < top; ++i)
                threads.push_back({ { "pid", std::get<1>(busiest[i]) }, { "tid", std::get<2>(busiest[i]) }, { "name", std::get<3>(busiest[i]) },
                    { "cpu_percent", std::get<0>(busiest[i]) } });
            return ToolResult::Data(Json { { "seconds", seconds }, { "processes", processes }, { "threads", threads } });
        } });

    fServer->Add({ "memory", "A process's memory (default: each of Summit's): resident, proportional, swap, by kind "
                             "(smaps_rollup), and the system's.",
        Schema().Integer("pid", "A pid from processes (default: all of Summit's)."), [](const Json& arguments) {
            std::vector<int> pids;
            if (mcp::HasArgument(arguments, "pid"))
                pids.push_back(ProcessArgument(arguments));
            else
                for (const auto& stat : SummitProcesses())
                    pids.push_back(stat.pid);
            Json list = Json::array();
            for (int pid : pids) {
                const auto rollup = ReadFile("/proc/" + std::to_string(pid) + "/smaps_rollup", 8192);
                Json entry = { { "pid", pid } };
                for (const char* name : { "Rss", "Pss", "Pss_Anon", "Pss_File", "Pss_Shmem", "Shared_Clean", "Private_Dirty", "Swap" })
                    entry[std::string(name) + "_kib"] = KiB(StatusField(rollup, name));
                ProcStat stat;
                if (ReadStat("/proc/" + std::to_string(pid) + "/stat", stat))
                    entry["role"] = Role(stat);
                list.push_back(entry);
            }
            const auto meminfo = ReadFile("/proc/meminfo", 8192);
            return ToolResult::Data(Json { { "processes", list },
                { "system", { { "total_kib", KiB(StatusField(meminfo, "MemTotal")) }, { "available_kib", KiB(StatusField(meminfo, "MemAvailable")) },
                                { "swap_free_kib", KiB(StatusField(meminfo, "SwapFree")) } } } });
        } });

    fServer->Add({ "logs", "Standard error of Summit and of the engine processes started after the server: the last lines, "
                           "matching a pattern (* and ?), after a sequence number (to follow).",
        Schema().String("pattern", "Only lines matching this (* and ?, case ignored; implied * at both ends).")
            .Integer("after", "Only lines after this sequence number.").Integer("limit", "Most lines (default 200)."),
        [](const Json& arguments) {
            const auto pattern = mcp::StringArgument(arguments, "pattern");
            const auto after = static_cast<uint64_t>(mcp::IntegerArgument(arguments, "after", 0, 0));
            const auto limit = static_cast<size_t>(mcp::IntegerArgument(arguments, "limit", 200, 1, 5000));
            std::vector<mcplog::Line> lines;
            uint64_t last = 0;
            {
                std::lock_guard lock(mcplog::gLock);
                last = mcplog::gSequence;
                for (const auto& line : mcplog::gLines)
                    if (line.sequence > after && (pattern.empty() || mcp::Matches("*" + pattern + "*", line.text)))
                        lines.push_back(line);
            }
            if (lines.size() > limit)
                lines.erase(lines.begin(), lines.end() - limit);
            std::string text;
            for (const auto& line : lines) {
                char when[32];
                const time_t seconds = line.when / 1000;
                struct tm local;
                localtime_r(&seconds, &local);
                strftime(when, sizeof(when), "%H:%M:%S", &local);
                text += std::to_string(line.sequence) + " " + when + "." + std::to_string(line.when % 1000 + 1000).substr(1) + " " + line.text + "\n";
            }
            return ToolResult::Text(mcp::Truncate(text, 200000) + "(last sequence " + std::to_string(last) + ")");
        } });

    fServer->Add({ "environment", "Summit's environment (values of names that look secret are left out) and command line.", Schema(),
        [](const Json&) {
            Json variables = Json::object();
            for (char** entry = environ; entry && *entry; ++entry) {
                std::string text = *entry;
                const auto equals = text.find('=');
                if (equals == std::string::npos)
                    continue;
                std::string name = text.substr(0, equals), upper = name;
                std::transform(upper.begin(), upper.end(), upper.begin(), ::toupper);
                const bool secret = upper.find("TOKEN") != std::string::npos || upper.find("SECRET") != std::string::npos
                    || upper.find("PASSWORD") != std::string::npos || upper.find("KEY") != std::string::npos || upper.find("COOKIE") != std::string::npos;
                variables[name] = secret ? "(left out)" : text.substr(equals + 1);
            }
            std::string cmdline = ReadFile("/proc/self/cmdline", 8192);
            std::replace(cmdline.begin(), cmdline.end(), '\0', ' ');
            return ToolResult::Data(Json { { "command_line", cmdline }, { "variables", variables } });
        } });

    fServer->Add({ "graphics", "The graphics stack: GPUs and their drivers (DRM), render nodes, the video decoding settings and "
                               "whether the engine's processes have the GPU open.",
        Schema(), [](const Json&) {
            Json cards = Json::array();
            std::error_code error;
            for (const auto& entry : std::filesystem::directory_iterator("/sys/class/drm", error)) {
                const std::string name = entry.path().filename();
                if (name.rfind("card", 0) != 0 || name.find('-') != std::string::npos)
                    continue;
                const auto device = entry.path() / "device";
                std::string driver;
                std::error_code linkError;
                if (auto target = std::filesystem::read_symlink(device / "driver", linkError); !linkError)
                    driver = target.filename();
                auto trim = [](std::string text) {
                    while (!text.empty() && isspace(static_cast<unsigned char>(text.back())))
                        text.pop_back();
                    return text;
                };
                cards.push_back({ { "card", name }, { "driver", driver }, { "vendor", trim(ReadFile(device / "vendor", 64)) },
                    { "device", trim(ReadFile(device / "device", 64)) }, { "boot_vga", trim(ReadFile(device / "boot_vga", 8)) == "1" } });
            }
            // Which of Summit's processes have a GPU device open.
            Json users = Json::array();
            for (const auto& stat : SummitProcesses()) {
                std::set<std::string> devices;
                const std::string fdDir = "/proc/" + std::to_string(stat.pid) + "/fd";
                for (const auto& fd : std::filesystem::directory_iterator(fdDir, error)) {
                    std::error_code linkError;
                    const auto target = std::filesystem::read_symlink(fd.path(), linkError).string();
                    if (!linkError && (target.rfind("/dev/dri/", 0) == 0 || target.rfind("/dev/nvidia", 0) == 0))
                        devices.insert(target);
                }
                if (!devices.empty())
                    users.push_back({ { "pid", stat.pid }, { "role", Role(stat) }, { "devices", devices } });
            }
            Json environment = Json::object();
            for (const char* name : { "LIBVA_DRIVER_NAME", "LIBVA_DRIVERS_PATH", "GST_PLUGIN_FEATURE_RANK", "GST_REGISTRY", "MESA_LOADER_DRIVER_OVERRIDE",
                     "__GLX_VENDOR_LIBRARY_NAME", "__EGL_VENDOR_LIBRARY_FILENAMES", "NVD_BACKEND", "SUMMIT_NOUVEAU_VIDEO", "WEBKIT_GST_DMABUF_SINK_DISABLED" })
                if (const char* value = g_getenv(name))
                    environment[name] = value;
            return ToolResult::Data(Json { { "cards", cards }, { "gpu_users", users }, { "environment", environment } });
        } });

    mcp_tools::RegisterPageTools(*fServer, browser);
    mcp_tools::RegisterBrowserTools(*fServer, browser);
}

} // namespace summit::desktop
