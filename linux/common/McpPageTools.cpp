// Summit for Linux: MCP tools that look into a tab's page through the Web
// Inspector protocol, as air/OS's (src/ui/McpPageTools.cpp): console,
// network, page metrics and media, the timeline, resource usage, compositing
// layers, the JavaScript heap, WebCore's own rendering and any protocol
// command. One inspector session per tab is made on first use and kept, so
// console and network are collected from then on (core/McpInspector.h). The
// engine's side is webkit_summit_web_view_inspector_connect()
// (UIProcess/API/wpe/SummitInspectorSessionWPE.cpp): the page's messages
// reach OnMessage on the main loop.
#include "Browser.h"
#include "McpTools.h"
#include "core/DevTools.h"
#include "core/McpInspector.h"
#include <glib-object.h>
#include <wpe/webkit.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

extern "C" {
typedef struct _WebKitSummitInspectorSession WebKitSummitInspectorSession;
typedef void (*WebKitSummitInspectorMessageFunc)(const char* message, gsize length, gpointer userData);
WebKitSummitInspectorSession* webkit_summit_web_view_inspector_connect(WebKitWebView*, WebKitSummitInspectorMessageFunc, gpointer userData);
WebKitSummitInspectorSession* webkit_summit_extensions_inspector_connect(const char* extension, WebKitSummitInspectorMessageFunc, gpointer userData);
gboolean webkit_summit_inspector_session_is_connected(WebKitSummitInspectorSession*);
void webkit_summit_inspector_session_send(WebKitSummitInspectorSession*, const char* message);
void webkit_summit_inspector_session_close(WebKitSummitInspectorSession*);
}

namespace summit::desktop::mcp_tools {

namespace {

using namespace summit::desktop::mcpx;
using summit::mcp::InspectorChannel;
using summit::mcp::Schema;
using summit::mcp::ToolError;
using summit::mcp::ToolResult;
namespace mcp = summit::mcp;
namespace devtools = summit::devtools;

const char* kTabArgument = "Tab as the tabs tool names it (\"WINDOW.TAB\", or TAB in any window); "
    "omitted: the front window's selected tab";
const char* kExtensionArgument = "Instead of tab: an extension's background page, by the identifier or baseURL the "
    "extensions tool gives (its background is started when it is not running)";

int64_t Now()
{
    return g_get_monotonic_time();
}

struct PageConnection {
    ~PageConnection() { g_weak_ref_clear(&view); }
    std::weak_ptr<PageConnection> self;
    std::string id;
    uint64_t tab = 0;
    // The tab's view when the session was made: a tab whose view was
    // replaced needs a new session. Weak: the tab may close.
    GWeakRef view {};
    // Main loop only.
    WebKitSummitInspectorSession* session = nullptr;
    InspectorChannel channel; // Under sLock.
    int64_t attachedAt = 0;
};

std::mutex sLock;
std::condition_variable sChanged;
std::map<std::string, std::shared_ptr<PageConnection>> sByTab;
std::set<std::string> sResourceRecordings; // Under sLock.

// Hands messages to the page from the main loop, after the current
// dispatch (never from inside the engine's own sending).
void Flush(const std::shared_ptr<PageConnection>& connection, std::vector<std::string> outgoing)
{
    if (outgoing.empty())
        return;
    struct Pending {
        std::shared_ptr<PageConnection> connection;
        std::vector<std::string> messages;
    };
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        auto* pending = static_cast<Pending*>(data);
        if (pending->connection->session)
            for (const auto& message : pending->messages)
                webkit_summit_inspector_session_send(pending->connection->session, message.c_str());
        return G_SOURCE_REMOVE;
    }, new Pending { connection, std::move(outgoing) }, [](gpointer data) { delete static_cast<Pending*>(data); });
}

// The page's messages, on the main loop. The connection outlives its
// session: Retire() closes the session first.
void OnMessage(const char* message, gsize length, gpointer data)
{
    auto* connection = static_cast<PageConnection*>(data);
    std::vector<std::string> outgoing;
    {
        std::lock_guard lock(sLock);
        connection->channel.Receive(std::string_view(message, length));
        outgoing = connection->channel.TakeOutgoing();
    }
    if (auto owner = connection->self.lock())
        Flush(owner, std::move(outgoing));
    sChanged.notify_all();
}

// Ends a connection's session on the main loop.
void Retire(std::shared_ptr<PageConnection> connection)
{
    if (!connection)
        return;
    g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
        auto& connection = *static_cast<std::shared_ptr<PageConnection>*>(data);
        if (connection->session)
            webkit_summit_inspector_session_close(std::exchange(connection->session, nullptr));
        return G_SOURCE_REMOVE;
    }, new std::shared_ptr<PageConnection>(std::move(connection)), [](gpointer data) { delete static_cast<std::shared_ptr<PageConnection>*>(data); });
}

std::shared_ptr<PageConnection> ConnectExtension(const std::string& extension)
{
    const std::string id = "extension:" + extension;
    {
        std::lock_guard lock(sLock);
        if (auto found = sByTab.find(id); found != sByTab.end())
            return found->second;
    }
    auto connection = std::make_shared<PageConnection>();
    connection->self = connection;
    connection->id = id;
    connection->attachedAt = Now();
    Sync([&] {
        {
            std::lock_guard lock(sLock);
            if (auto found = sByTab.find(id); found != sByTab.end()) {
                connection = found->second;
                return Json();
            }
            sByTab[id] = connection;
            connection->channel.Start();
        }
        connection->session = webkit_summit_extensions_inspector_connect(extension.c_str(), OnMessage, connection.get());
        std::vector<std::string> outgoing;
        {
            std::lock_guard lock(sLock);
            outgoing = connection->channel.TakeOutgoing();
        }
        Flush(connection, std::move(outgoing));
        return Json();
    });
    return connection;
}

std::shared_ptr<PageConnection> Connect(Browser& browser, const Json& arguments)
{
    if (const std::string extension = mcp::StringArgument(arguments, "extension", ""); !extension.empty())
        return ConnectExtension(extension);
    const std::string requested = mcp::StringArgument(arguments, "tab");
    std::shared_ptr<PageConnection> connection, retired;
    Sync([&] {
        Tab& tab = ResolveTab(browser, requested);
        const std::string id = TabId(tab.window(), tab);
        WebKitWebView* view = tab.view();
        // An unloaded tab (restored and not yet shown, or unloaded to save
        // memory) has no page to inspect.
        if (!view)
            throw ToolError("tab " + id + " is unloaded (it has no page): navigate or select it to load it first");
        if (tab.crashed())
            throw ToolError("tab " + id + "'s web process ended: reload it first");
        {
            std::lock_guard lock(sLock);
            if (auto found = sByTab.find(id); found != sByTab.end()) {
                GObject* known = static_cast<GObject*>(g_weak_ref_get(&found->second->view));
                const bool same = known == G_OBJECT(view);
                if (known)
                    g_object_unref(known);
                if (same && found->second->session) {
                    connection = found->second;
                    return Json();
                }
                retired = found->second;
                sByTab.erase(found);
            }
            connection = std::make_shared<PageConnection>();
            connection->self = connection;
            connection->id = id;
            connection->tab = tab.id();
            connection->attachedAt = Now();
            g_weak_ref_init(&connection->view, view);
            sByTab[id] = connection;
            // The engine announces the page's target to its first frontend
            // (Linux has no Web Inspector window that would come first).
            connection->channel.Start();
        }
        connection->session = webkit_summit_web_view_inspector_connect(view, OnMessage, connection.get());
        if (!connection->session) {
            std::lock_guard lock(sLock);
            sByTab.erase(id);
            throw ToolError("the engine made no inspector session for tab " + id);
        }
        std::vector<std::string> outgoing;
        {
            std::lock_guard lock(sLock);
            outgoing = connection->channel.TakeOutgoing();
        }
        Flush(connection, std::move(outgoing));
        return Json();
    });
    Retire(std::move(retired));
    return connection;
}

// Sends a command to the page and waits for its answer's result.
Json Command(const std::shared_ptr<PageConnection>& connection, const std::string& method, const Json& parameters, int64_t timeout = 10000000)
{
    uint64_t id;
    std::vector<std::string> outgoing;
    {
        std::lock_guard lock(sLock);
        id = connection->channel.Command(method, parameters);
        outgoing = connection->channel.TakeOutgoing();
    }
    Flush(connection, std::move(outgoing));
    std::unique_lock lock(sLock);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(timeout);
    while (!connection->channel.Answered(id)) {
        if (sChanged.wait_until(lock, deadline) == std::cv_status::timeout && !connection->channel.Answered(id)) {
            const bool target = !connection->channel.PageTarget().empty();
            const bool extension = connection->id.starts_with("extension:");
            // A background page that was reloaded (an update, a disable and
            // enable) leaves this session behind: the next call starts anew.
            std::shared_ptr<PageConnection> retired;
            if (extension) {
                if (auto found = sByTab.find(connection->id); found != sByTab.end() && found->second == connection) {
                    retired = found->second;
                    sByTab.erase(found);
                }
            }
            lock.unlock();
            Retire(std::move(retired));
            throw ToolError(method + ": the page did not answer within " + std::to_string(timeout / 1000) + " ms"
                + (target ? " (its web process may be busy or hung: see threads and processes)"
                    : extension ? " (no background page: check the extensions tool for the identifier, that the extension is enabled and that it has a background)"
                    : " (no page target yet: the page may be loading in a new process)"));
        }
    }
    Json answer = *connection->channel.TakeAnswer(id);
    if (answer.contains("error")) {
        const Json& error = answer["error"];
        throw ToolError(method + " failed: " + (error.is_object() ? error.value("message", error.dump()) : error.dump()));
    }
    return answer["result"];
}

// Queues a command without waiting for its answer (which is dropped).
void Send(const std::shared_ptr<PageConnection>& connection, const std::string& method, const Json& parameters)
{
    std::vector<std::string> outgoing;
    {
        std::lock_guard lock(sLock);
        connection->channel.Command(method, parameters);
        outgoing = connection->channel.TakeOutgoing();
    }
    Flush(connection, std::move(outgoing));
}

// The value of an expression: by value where it serializes, awaited when a
// promise, else the engine's description.
Json Evaluate(const std::shared_ptr<PageConnection>& connection, const std::string& expression, int64_t timeout, bool userGesture = false)
{
    const Json evaluated = Command(connection, "Runtime.evaluate", { { "expression", expression }, { "objectGroup", "summit-mcp" },
        { "includeCommandLineAPI", true }, { "returnByValue", false }, { "generatePreview", true }, { "emulateUserGesture", userGesture } }, timeout);
    const Json& object = evaluated.value("result", Json::object());
    Json answer = { { "type", object.value("type", "undefined") } };
    if (object.contains("subtype"))
        answer["subtype"] = object["subtype"];
    if (evaluated.value("wasThrown", false)) {
        answer["exception"] = object.value("description", object.dump());
        Send(connection, "Runtime.releaseObjectGroup", { { "objectGroup", "summit-mcp" } });
        return answer;
    }
    if (object.contains("value"))
        answer["value"] = object["value"];
    else if (object.contains("objectId")) {
        try {
            const Json value = Command(connection, "Runtime.callFunctionOn", { { "objectId", object["objectId"] },
                { "functionDeclaration", "function() { return this; }" }, { "returnByValue", true }, { "awaitPromise", true } }, timeout);
            const Json& result = value.value("result", Json::object());
            if (value.value("wasThrown", false))
                answer["exception"] = result.value("description", result.dump());
            else if (result.contains("value"))
                answer["value"] = result["value"];
            if (object.value("subtype", "") == "promise" && result.contains("type"))
                answer["resolvedType"] = result["type"];
        } catch (const ToolError&) {
        }
        if (!answer.contains("value") && !answer.contains("exception")) {
            answer["description"] = object.value("description", "");
            if (object.contains("preview"))
                answer["preview"] = object["preview"];
        }
    }
    // A DOM node or another object that does not serialize comes back as {}:
    // the engine's description says what it is.
    const bool empty = answer.contains("value") && (answer["value"].is_object() || answer["value"].is_array()) && answer["value"].empty();
    if ((!answer.contains("value") || empty) && object.contains("description") && !answer.contains("description"))
        answer["description"] = object["description"];
    if (empty && object.contains("preview"))
        answer["preview"] = object["preview"];
    Send(connection, "Runtime.releaseObjectGroup", { { "objectGroup", "summit-mcp" } });
    return answer;
}

// A script's value, or a tool error with its exception.
Json Script(const std::shared_ptr<PageConnection>& connection, const std::string& expression, int64_t timeout = 15000000)
{
    const Json answer = Evaluate(connection, expression, timeout);
    if (answer.contains("exception"))
        throw ToolError("the page's script failed: " + answer["exception"].get<std::string>());
    return answer.value("value", Json());
}

const char* LevelName(devtools::Level level)
{
    switch (level) {
    case devtools::Level::Debug:
        return "debug";
    case devtools::Level::Log:
        return "log";
    case devtools::Level::Info:
        return "info";
    case devtools::Level::Warning:
        return "warning";
    case devtools::Level::Error:
        return "error";
    }
    return "log";
}

void Pause(int64_t micros)
{
    if (micros > 0)
        std::this_thread::sleep_for(std::chrono::microseconds(micros));
}

const char* kMetricsScript = R"JS((async () => {
  const round = (v) => v === undefined || v === null ? null : Math.round(v * 10) / 10;
  const nav = performance.getEntriesByType('navigation')[0];
  const timing = nav ? {
    type: nav.type, redirectMs: round(nav.redirectEnd - nav.redirectStart), dnsMs: round(nav.domainLookupEnd - nav.domainLookupStart),
    connectMs: round(nav.connectEnd - nav.connectStart), tlsMs: nav.secureConnectionStart ? round(nav.connectEnd - nav.secureConnectionStart) : 0,
    firstByteMs: round(nav.responseStart), responseEndMs: round(nav.responseEnd), domInteractiveMs: round(nav.domInteractive),
    domContentLoadedMs: round(nav.domContentLoadedEventEnd), loadEventEndMs: round(nav.loadEventEnd),
    transferBytes: nav.transferSize, protocol: nav.nextHopProtocol } : null;
  const paints = {};
  for (const p of performance.getEntriesByType('paint')) paints[p.name] = round(p.startTime);
  let lcp = null;
  try {
    lcp = await new Promise((resolve) => {
      let last = null;
      const observer = new PerformanceObserver((list) => { for (const e of list.getEntries()) last = e; });
      observer.observe({ type: 'largest-contentful-paint', buffered: true });
      setTimeout(() => { observer.disconnect(); resolve(last ? { ms: round(last.startTime), size: last.size,
        element: last.element ? last.element.tagName + (last.element.id ? '#' + last.element.id : '') : null, url: last.url || null } : null); }, 250);
    });
  } catch (e) { lcp = 'unsupported'; }
  const resources = performance.getEntriesByType('resource');
  const byType = {};
  let bytes = 0;
  for (const r of resources) {
    const t = byType[r.initiatorType] || (byType[r.initiatorType] = { count: 0, transferBytes: 0, totalMs: 0 });
    t.count++; t.transferBytes += r.transferSize || 0; t.totalMs = round(t.totalMs + r.duration); bytes += r.transferSize || 0;
  }
  const slowest = [...resources].sort((a, b) => b.duration - a.duration).slice(0, 8)
    .map(r => ({ url: r.name.slice(0, 200), ms: round(r.duration), startMs: round(r.startTime), type: r.initiatorType, bytes: r.transferSize }));
  const frames = await new Promise((resolve) => {
    let count = 0; const start = performance.now();
    const tick = () => { count++; if (performance.now() - start < 500) requestAnimationFrame(tick); else resolve(count / ((performance.now() - start) / 1000)); };
    requestAnimationFrame(tick);
    setTimeout(() => resolve(count ? count / ((performance.now() - start) / 1000) : 0), 1500);
  });
  const all = document.getElementsByTagName('*').length;
  return {
    url: location.href, title: document.title, readyState: document.readyState, visibility: document.visibilityState,
    navigation: timing, paint: paints, largestContentfulPaint: lcp,
    resources: { count: resources.length, transferBytes: bytes, byType, slowest },
    dom: { elements: all, iframes: document.querySelectorAll('iframe').length, images: document.images.length,
      scripts: document.scripts.length, styleSheets: document.styleSheets.length, canvases: document.querySelectorAll('canvas').length,
      videos: document.querySelectorAll('video').length, audios: document.querySelectorAll('audio').length,
      shadowRoots: [...document.querySelectorAll('*')].filter(e => e.shadowRoot).length },
    viewport: { width: innerWidth, height: innerHeight, devicePixelRatio, scrollX, scrollY,
      documentWidth: document.documentElement.scrollWidth, documentHeight: document.documentElement.scrollHeight },
    animationFramesPerSecond: round(frames),
    serviceWorker: navigator.serviceWorker ? !!navigator.serviceWorker.controller : null
  };
})())JS";

const char* kMediaScript = R"JS((() => {
  const ranges = (r) => { const out = []; for (let i = 0; i < r.length; i++) out.push([Math.round(r.start(i) * 100) / 100, Math.round(r.end(i) * 100) / 100]); return out; };
  return [...document.querySelectorAll('video, audio')].map((m, index) => {
    const q = m.getVideoPlaybackQuality ? m.getVideoPlaybackQuality() : null;
    const box = m.getBoundingClientRect();
    return {
      index, tag: m.tagName.toLowerCase(), id: m.id || undefined, src: (m.currentSrc || m.src || '').slice(0, 300),
      mediaSource: (m.currentSrc || '').startsWith('blob:'), readyState: m.readyState, networkState: m.networkState,
      paused: m.paused, ended: m.ended, seeking: m.seeking, currentTime: Math.round(m.currentTime * 1000) / 1000,
      duration: m.duration, playbackRate: m.playbackRate, volume: m.volume, muted: m.muted, autoplay: m.autoplay, loop: m.loop,
      videoWidth: m.videoWidth, videoHeight: m.videoHeight, buffered: ranges(m.buffered), played: ranges(m.played),
      error: m.error ? { code: m.error.code, message: m.error.message } : null,
      quality: q ? { totalVideoFrames: q.totalVideoFrames, droppedVideoFrames: q.droppedVideoFrames, corruptedVideoFrames: q.corruptedVideoFrames } : null,
      webkitDecodedFrameCount: m.webkitDecodedFrameCount, webkitDroppedFrameCount: m.webkitDroppedFrameCount,
      audioDecodedByteCount: m.webkitAudioDecodedByteCount, videoDecodedByteCount: m.webkitVideoDecodedByteCount,
      box: { x: Math.round(box.x), y: Math.round(box.y), width: Math.round(box.width), height: Math.round(box.height) },
      pictureInPicture: document.pictureInPictureElement === m, fullscreen: document.fullscreenElement === m
    };
  });
})())JS";

// Scales a PNG (base64) to a width in the page itself: the bytes become an
// image bitmap (no address, so the page's content security policy does not
// apply) drawn on an offscreen canvas.
std::string ScaleScript(const std::string& base64, int width)
{
    return "(async () => { const s = atob(" + Json(base64).dump() + "); const b = new Uint8Array(s.length);"
        " for (let i = 0; i < s.length; i++) b[i] = s.charCodeAt(i);"
        " const image = await createImageBitmap(new Blob([b], { type: 'image/png' }));"
        " const w = " + std::to_string(width) + ", h = Math.max(1, Math.round(image.height * w / image.width));"
        " const canvas = new OffscreenCanvas(w, h); const context = canvas.getContext('2d'); context.imageSmoothingQuality = 'high';"
        " context.drawImage(image, 0, 0, w, h); const blob = await canvas.convertToBlob({ type: 'image/png' });"
        " const bytes = new Uint8Array(await blob.arrayBuffer()); let out = '';"
        " for (let i = 0; i < bytes.length; i += 32768) out += String.fromCharCode.apply(null, bytes.subarray(i, i + 32768));"
        " return btoa(out); })()";
}

} // namespace

void RegisterPageTools(mcp::Server& server, Browser& browser)
{
    Browser* b = &browser;

    server.Add({ "console",
        "A tab's console: what its scripts logged and the engine reported (errors, warnings, security and network "
        "messages), with source locations and stacks for errors, kept from the first page tool call on that tab. "
        "reload=true reloads the page and waits (wait_ms, default 4000) to catch its load. since: the last serial "
        "of a previous call.",
        Schema().String("tab", kTabArgument).String("extension", kExtensionArgument).Integer("since", "Only entries after this serial")
            .Enum("level", "Lowest level shown (default debug: all)", { "debug", "log", "info", "warning", "error" })
            .String("filter", "Text or glob on the message").Integer("limit", "Most entries (default 200)")
            .Boolean("reload", "Reload the page first").Integer("wait_ms", "Wait before reading").Boolean("clear", "Forget the entries afterwards"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const bool reload = mcp::BooleanArgument(arguments, "reload", false);
            if (reload)
                Send(connection, "Page.reload", { { "ignoreCache", false } });
            Pause(mcp::IntegerArgument(arguments, "wait_ms", reload ? 4000 : 300, 0, 120000) * 1000);
            const uint64_t since = uint64_t(mcp::IntegerArgument(arguments, "since", 0, 0));
            const std::string level = mcp::StringArgument(arguments, "level", "debug");
            const int minimum = level == "error" ? 4 : level == "warning" ? 3 : level == "info" ? 2 : level == "log" ? 1 : 0;
            std::string pattern = mcp::StringArgument(arguments, "filter");
            if (!pattern.empty() && pattern.find('*') == std::string::npos)
                pattern = "*" + pattern + "*";
            const size_t limit = size_t(mcp::IntegerArgument(arguments, "limit", 200, 1, 10000));
            std::vector<std::string> lines;
            uint64_t last = 0;
            std::string url;
            {
                std::lock_guard lock(sLock);
                auto& model = connection->channel.Model();
                url = model.PageURL();
                for (const auto& entry : model.Entries()) {
                    last = std::max(last, entry.serial);
                    if (entry.serial <= since || int(entry.level) < minimum)
                        continue;
                    if (!pattern.empty() && !mcp::Matches(pattern, entry.text))
                        continue;
                    std::string line = "#" + std::to_string(entry.serial) + " [" + LevelName(entry.level) + "]";
                    if (entry.kind == devtools::EntryKind::Navigation)
                        line += " (navigated)";
                    if (!entry.source.empty() && entry.source != "console-api")
                        line += " (" + entry.source + ")";
                    line += " " + entry.text;
                    if (entry.repeat > 1)
                        line += " ×" + std::to_string(entry.repeat);
                    if (!entry.Location().empty())
                        line += "  — " + entry.Location();
                    if (!entry.stack.empty() && entry.level >= devtools::Level::Warning)
                        line += "\n    " + entry.stack;
                    lines.push_back(line);
                }
                if (mcp::BooleanArgument(arguments, "clear", false))
                    model.ClearConsole();
            }
            std::string text = "Console of tab " + connection->id + " (" + url + "), collected for "
                + std::to_string((Now() - connection->attachedAt) / 1000000) + " s:\n";
            const size_t first = lines.size() > limit ? lines.size() - limit : 0;
            if (first)
                text += "(" + std::to_string(first) + " earlier entries left out)\n";
            for (size_t i = first; i < lines.size(); ++i)
                text += lines[i] + "\n";
            if (lines.empty())
                text += "(nothing" + std::string(since ? " new" : "") + ")\n";
            text += "last=" + std::to_string(last);
            return ToolResult::Text(mcp::Truncate(text, 400000));
        } });

    server.Add({ "network",
        "A tab's requests since the first page tool call on it (reload=true to see its load): method, address, "
        "status, type, protocol, sizes, timing, failures and where the answer came from (network, memory or disk "
        "cache); a summary with the slowest and failed ones. request=SERIAL gives one request's headers and body.",
        Schema().String("tab", kTabArgument).String("filter", "Text or glob on the address").Boolean("failed", "Only failed or 4xx/5xx")
            .Integer("limit", "Most requests (default 100), latest last").Boolean("reload", "Reload the page first")
            .Integer("wait_ms", "Wait before reading").Integer("request", "One request's serial, for its headers and body")
            .Integer("max_body", "Most of a body returned (default 20000)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const bool reload = mcp::BooleanArgument(arguments, "reload", false);
            if (reload)
                Send(connection, "Page.reload", { { "ignoreCache", false } });
            Pause(mcp::IntegerArgument(arguments, "wait_ms", reload ? 5000 : 200, 0, 120000) * 1000);
            if (mcp::HasArgument(arguments, "request")) {
                const uint64_t serial = uint64_t(mcp::IntegerArgument(arguments, "request", 0, 1));
                std::vector<std::string> outgoing;
                {
                    std::lock_guard lock(sLock);
                    if (!connection->channel.Model().FindRequest(serial))
                        throw ToolError("no request " + std::to_string(serial));
                    connection->channel.Model().RequestBody(serial);
                    outgoing = connection->channel.TakeOutgoing();
                }
                Flush(connection, std::move(outgoing));
                std::unique_lock lock(sLock);
                sChanged.wait_for(lock, std::chrono::seconds(5), [&] {
                    const auto* request = connection->channel.Model().FindRequest(serial);
                    return !request || request->bodyState == devtools::BodyState::Loaded || request->bodyState == devtools::BodyState::Failed;
                });
                const auto* request = connection->channel.Model().FindRequest(serial);
                if (!request)
                    throw ToolError("the request is gone");
                std::string text = devtools::DescribeHeaders(*request).text;
                const size_t limit = size_t(mcp::IntegerArgument(arguments, "max_body", 20000, 0, 16 << 20));
                if (request->bodyState == devtools::BodyState::Loaded)
                    text += "\nBody (" + std::to_string(request->body.size()) + " bytes):\n" + mcp::Truncate(request->body, limit);
                else if (request->bodyState == devtools::BodyState::Failed)
                    text += "\nBody unavailable: " + request->bodyError;
                return ToolResult::Text(text);
            }
            std::string pattern = mcp::StringArgument(arguments, "filter");
            if (!pattern.empty() && pattern.find('*') == std::string::npos)
                pattern = "*" + pattern + "*";
            const bool failedOnly = mcp::BooleanArgument(arguments, "failed", false);
            const size_t limit = size_t(mcp::IntegerArgument(arguments, "limit", 100, 1, 5000));
            Json list = Json::array();
            std::lock_guard lock(sLock);
            const auto& requests = connection->channel.Model().Requests();
            std::vector<const devtools::Request*> chosen;
            for (const auto& request : requests) {
                if (!pattern.empty() && !mcp::Matches(pattern, request.url))
                    continue;
                if (failedOnly && !request.IsError())
                    continue;
                chosen.push_back(&request);
            }
            const size_t first = chosen.size() > limit ? chosen.size() - limit : 0;
            const double firstStart = requests.empty() ? 0 : requests.front().started;
            std::vector<std::pair<double, const devtools::Request*>> slowest;
            size_t failures = 0, pending = 0;
            for (size_t i = 0; i < chosen.size(); ++i) {
                const auto& request = *chosen[i];
                if (request.IsError())
                    ++failures;
                if (request.Pending())
                    ++pending;
                if (request.Duration() >= 0)
                    slowest.emplace_back(request.Duration(), &request);
                if (i < first)
                    continue;
                Json entry = { { "serial", request.serial }, { "method", request.method }, { "url", request.url.substr(0, 300) },
                    { "status", request.StatusLabel() }, { "type", request.type }, { "mime", request.mimeType }, { "bytes", request.size },
                    { "transferred", request.transferred }, { "startMs", std::round((request.started - firstStart) * 10000) / 10 } };
                if (request.Duration() >= 0)
                    entry["durationMs"] = std::round(request.Duration() * 10000) / 10;
                if (!request.protocol.empty())
                    entry["protocol"] = request.protocol;
                if (!request.source.empty() && request.source != "network")
                    entry["source"] = request.source;
                if (!request.error.empty())
                    entry["error"] = request.error;
                if (!request.remoteAddress.empty())
                    entry["remote"] = request.remoteAddress;
                list.push_back(entry);
            }
            std::sort(slowest.begin(), slowest.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
            Json slow = Json::array();
            for (size_t i = 0; i < slowest.size() && i < 5; ++i)
                slow.push_back({ { "serial", slowest[i].second->serial }, { "url", slowest[i].second->url.substr(0, 200) },
                    { "durationMs", std::round(slowest[i].first * 10000) / 10 } });
            return ToolResult::Data({ { "tab", connection->id }, { "page", connection->channel.Model().PageURL() },
                { "summary", devtools::SummarizeRequests(requests, chosen.size()) }, { "matching", chosen.size() },
                { "failed", failures }, { "pending", pending }, { "slowest", slow }, { "requests", list } });
        } });

    server.Add({ "page_metrics",
        "A tab's page in numbers: navigation timing (DNS, connect, TLS, first byte, DOM ready, load), first and "
        "largest contentful paint, resources by type with the slowest, DOM size (elements, iframes, images, "
        "scripts, canvases, videos, shadow roots), viewport and document size, device pixel ratio, and the "
        "animation frame rate the page gets (requestAnimationFrame callbacks per second over half a second).",
        Schema().String("tab", kTabArgument),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            return ToolResult::Data(Script(connection, kMetricsScript, 20000000));
        } });

    server.Add({ "page_media",
        "The page's video and audio elements as the page sees them: source (blob: means Media Source "
        "Extensions), ready and network state, paused, time and duration, buffered ranges, size, playback "
        "quality (decoded, dropped and corrupted frames, WebKit's decoded/dropped counters), errors. The "
        "GStreamer side (which decoder, hardware or not) is in graphics and logs.",
        Schema().String("tab", kTabArgument),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            return ToolResult::Data({ { "tab", connection->id }, { "elements", Script(connection, kMediaScript) } });
        } });

    server.Add({ "timeline",
        "Records a tab's main-thread work for some seconds (default 3) with the inspector's Timeline: time per "
        "kind (script evaluation, function calls, timers, animation frames, style recalculation, layout, paint, "
        "composite), how busy the main thread was, rendering frames (median, 95th percentile, longest, over 16 "
        "ms) and the longest tasks with what was inside them and where they came from. reload=true records the "
        "page's load; scroll=true sends a wheel burst while recording.",
        Schema().String("tab", kTabArgument).Number("seconds", "Recording time (0.2-60, default 3)")
            .Boolean("reload", "Reload the page when recording starts").Boolean("scroll", "Scroll the page while recording")
            .Integer("top", "Longest records listed (default 12)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const double seconds = std::clamp(mcp::NumberArgument(arguments, "seconds", 3), 0.2, 60.0);
            {
                std::lock_guard lock(sLock);
                connection->channel.Collect("Timeline.", true);
                connection->channel.TakeEvents("Timeline.");
            }
            try {
                Command(connection, "Timeline.enable", Json::object());
                Command(connection, "Timeline.setInstruments", { { "instruments", { "Timeline" } } });
                Command(connection, "Timeline.start", { { "maxCallStackDepth", 5 } });
            } catch (...) {
                std::lock_guard lock(sLock);
                connection->channel.Collect("Timeline.", false);
                throw;
            }
            const int64_t started = Now();
            if (mcp::BooleanArgument(arguments, "reload", false))
                Send(connection, "Page.reload", { { "ignoreCache", false } });
            if (mcp::BooleanArgument(arguments, "scroll", false) && connection->tab) {
                const std::string tab = connection->id;
                try {
                    for (int step = 0; step < 60; ++step) {
                        Sync([b, tab] { WheelStep(ResolveTab(*b, tab), 40, false); return Json(); }, 3000);
                        std::this_thread::sleep_for(std::chrono::milliseconds(16));
                    }
                    Sync([b, tab] { WheelStep(ResolveTab(*b, tab), 0, true); return Json(); }, 3000);
                } catch (const ToolError&) {
                }
            }
            Pause(int64_t(seconds * 1e6) - (Now() - started));
            std::string stopError;
            try {
                Command(connection, "Timeline.stop", Json::object());
            } catch (const ToolError& error) {
                stopError = error.what();
            }
            Pause(300000);
            std::vector<Json> records;
            {
                std::lock_guard lock(sLock);
                for (auto& event : connection->channel.TakeEvents("Timeline."))
                    if (event.value("method", "") == "Timeline.eventRecorded" && event.contains("params"))
                        records.push_back(event["params"].value("record", Json::object()));
                connection->channel.Collect("Timeline.", false);
            }
            Send(connection, "Timeline.disable", Json::object());
            Json summary = mcp::SummarizeTimeline(records, size_t(mcp::IntegerArgument(arguments, "top", 12, 1, 200)));
            summary["tab"] = connection->id;
            summary["recordedSeconds"] = seconds;
            if (!stopError.empty())
                summary["stopError"] = stopError;
            return ToolResult::Data(summary);
        } });

    server.Add({ "resource_usage",
        "Records the inspected web process's CPU and memory timelines (default 3 seconds), with timestamped "
        "samples and per-thread CPU usage. 100% CPU is one full core; the process can exceed 100%. Memory "
        "categories are allocation/resident estimates in bytes: JavaScript covers the page VM, JIT covers "
        "the process, and Other includes unattributed resident areas. Shared areas may be counted more than "
        "once; these are not exact private-memory totals. CPU-only recording avoids waiting on a busy page "
        "thread for memory counters. Other tabs in the same process contribute to these measurements.",
        Schema().String("tab", kTabArgument).Number("seconds", "Recording time (1-60, default 3)")
            .Boolean("cpu", "Collect CPU samples (default true)").Boolean("memory", "Collect memory samples (default true)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const bool cpu = mcp::BooleanArgument(arguments, "cpu", true);
            const bool memory = mcp::BooleanArgument(arguments, "memory", true);
            if (!cpu && !memory)
                throw ToolError("Select CPU, memory, or both.");
            const double seconds = std::clamp(mcp::NumberArgument(arguments, "seconds", 3), 1.0, 60.0);
            int commits;
            {
                std::lock_guard lock(sLock);
                if (!sResourceRecordings.insert(connection->id).second)
                    throw ToolError("This tab already has a resource recording in progress.");
                commits = connection->channel.Commits();
                for (const char* prefix : { "CPUProfiler.", "Memory." }) {
                    connection->channel.TakeEvents(prefix);
                    connection->channel.Collect(prefix, true);
                }
            }
            struct CollectionGuard {
                PageConnection& connection;
                ~CollectionGuard()
                {
                    std::lock_guard lock(sLock);
                    sResourceRecordings.erase(connection.id);
                    for (const char* prefix : { "CPUProfiler.", "Memory." }) {
                        connection.channel.Collect(prefix, false);
                        connection.channel.TakeEvents(prefix);
                    }
                }
            } guard { *connection };
            bool cpuStarted = false, memoryEnabled = false, memoryStarted = false;
            Json stopErrors = Json::array();
            auto stop = [&] {
                auto command = [&](bool& active, const char* method) {
                    if (!active)
                        return;
                    active = false;
                    try {
                        Command(connection, method, Json::object(), 5000000);
                    } catch (const ToolError& error) {
                        stopErrors.push_back(error.what());
                    }
                };
                command(cpuStarted, "CPUProfiler.stopTracking");
                command(memoryStarted, "Memory.stopTracking");
                command(memoryEnabled, "Memory.disable");
            };
            try {
                if (cpu) {
                    cpuStarted = true;
                    Command(connection, "CPUProfiler.startTracking", Json::object());
                }
                if (memory) {
                    Command(connection, "Memory.enable", Json::object());
                    memoryEnabled = true;
                    memoryStarted = true;
                    Command(connection, "Memory.startTracking", Json::object());
                }
                Pause(int64_t(seconds * 1e6));
                stop();
            } catch (...) {
                stop();
                throw;
            }
            Json result = { { "tab", connection->id }, { "recordedSeconds", seconds },
                { "scope", "WebProcess" }, { "cpu", Json::array() }, { "memory", Json::array() } };
            {
                std::lock_guard lock(sLock);
                result["processChanged"] = connection->channel.Commits() != commits;
                for (const auto& event : connection->channel.TakeEvents("CPUProfiler."))
                    if (event.value("method", "") == "CPUProfiler.trackingUpdate")
                        result["cpu"].push_back(event.at("params").at("event"));
                for (const auto& event : connection->channel.TakeEvents("Memory."))
                    if (event.value("method", "") == "Memory.trackingUpdate")
                        result["memory"].push_back(event.at("params").at("event"));
            }
            if (!stopErrors.empty())
                result["stopErrors"] = std::move(stopErrors);
            return ToolResult::Data(result);
        } });

    server.Add({ "layers",
        "A tab's compositing layers (the inspector's LayerTree): how many, their memory and paint counts, and "
        "for the largest the element, size and why they are composited. Too many or too large layers cost GPU "
        "memory and upload time; a layer that repaints every frame shows a high paint count.",
        Schema().String("tab", kTabArgument).Integer("top", "Layers described (default 12)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const Json document = Command(connection, "DOM.getDocument", Json::object());
            const int root = document.value("root", Json::object()).value("nodeId", 0);
            Command(connection, "LayerTree.enable", Json::object());
            const Json layers = Command(connection, "LayerTree.layersForNode", { { "nodeId", root } });
            const Json& list = layers.value("layers", Json::array());
            std::vector<const Json*> sorted;
            uint64_t memory = 0, paints = 0;
            for (const auto& layer : list) {
                sorted.push_back(&layer);
                memory += layer.value("memory", uint64_t(0));
                paints += layer.value("paintCount", uint64_t(0));
            }
            std::sort(sorted.begin(), sorted.end(), [](const Json* x, const Json* y) { return x->value("memory", 0) > y->value("memory", 0); });
            Json largest = Json::array();
            const size_t top = size_t(mcp::IntegerArgument(arguments, "top", 12, 1, 500));
            for (size_t i = 0; i < sorted.size() && i < top; ++i) {
                const Json& layer = *sorted[i];
                Json entry = { { "layerId", layer.value("layerId", "") }, { "memoryBytes", layer.value("memory", 0) },
                    { "paintCount", layer.value("paintCount", 0) }, { "bounds", layer.value("bounds", Json::object()) } };
                if (layer.contains("pseudoElement"))
                    entry["pseudoElement"] = layer["pseudoElement"];
                if (layer.value("isGeneratedContent", false) || layer.value("isAnonymous", false))
                    entry["anonymous"] = true;
                if (const int node = layer.value("nodeId", 0)) {
                    entry["nodeId"] = node;
                    try {
                        const Json resolved = Command(connection, "DOM.resolveNode", { { "nodeId", node }, { "objectGroup", "summit-mcp" } }, 3000000);
                        const Json name = Command(connection, "Runtime.callFunctionOn", { { "objectId", resolved["object"]["objectId"] },
                            { "functionDeclaration", "function() { return this.nodeName ? this.nodeName.toLowerCase() + (this.id ? '#' + this.id : '')"
                                                     " + (typeof this.className === 'string' && this.className ? '.' + this.className.trim().split(/\\s+/).join('.') : '') : String(this); }" },
                            { "returnByValue", true } }, 3000000);
                        entry["element"] = name["result"].value("value", "");
                    } catch (const ToolError&) {
                    }
                }
                try {
                    const Json reasons = Command(connection, "LayerTree.reasonsForCompositingLayer", { { "layerId", layer.value("layerId", "") } }, 3000000);
                    Json why = Json::array();
                    for (const auto& [reason, on] : reasons.value("compositingReasons", Json::object()).items())
                        if (on.is_boolean() && on.get<bool>())
                            why.push_back(reason);
                    entry["reasons"] = why;
                } catch (const ToolError&) {
                }
                largest.push_back(entry);
            }
            Send(connection, "Runtime.releaseObjectGroup", { { "objectGroup", "summit-mcp" } });
            Send(connection, "LayerTree.disable", Json::object());
            return ToolResult::Data({ { "tab", connection->id }, { "layers", list.size() }, { "memoryMiB", std::round(memory / 10485.76) / 100 },
                { "paintCountTotal", paints }, { "largest", largest } });
        } });

    server.Add({ "heap",
        "A tab's JavaScript heap: action summary (default) takes a heap snapshot and lists objects and bytes "
        "per class, the largest first (finds what a leaking page keeps); gc runs a full garbage collection "
        "first (then compare snapshots).",
        Schema().String("tab", kTabArgument).String("extension", kExtensionArgument)
            .Enum("action", "summary or gc", { "summary", "gc" }).Integer("top", "Classes listed (default 25)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const std::string action = mcp::StringArgument(arguments, "action", "summary");
            Command(connection, "Heap.enable", Json::object());
            if (action == "gc") {
                const int64_t started = Now();
                Command(connection, "Heap.gc", Json::object(), 60000000);
                return ToolResult::Data({ { "tab", connection->id }, { "gcMs", (Now() - started) / 1000 } });
            }
            const Json snapshot = Command(connection, "Heap.snapshot", Json::object(), 120000000);
            Json summary = mcp::SummarizeHeapSnapshot(snapshot.value("snapshotData", ""), size_t(mcp::IntegerArgument(arguments, "top", 25, 1, 1000)));
            summary["tab"] = connection->id;
            summary["snapshotBytes"] = snapshot.value("snapshotData", "").size();
            Send(connection, "Heap.disable", Json::object());
            return ToolResult::Data(summary);
        } });

    server.Add({ "page_render",
        "The tab's page as WebCore paints it (the inspector's Page.snapshotRect, without the compositor or the "
        "screen): the visible viewport, or full_page. Compare with screenshot: content wrong in both is layout or "
        "painting, right here but wrong on screen is compositing or presentation.",
        Schema().String("tab", kTabArgument).Boolean("full_page", "The whole document (capped at 8000 px tall)")
            .Integer("max_width", "Scale down to at most this width (default 1600, 0: full size)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const bool full = mcp::BooleanArgument(arguments, "full_page", false);
            const Json size = Script(connection, "({ width: innerWidth, height: innerHeight, documentHeight: document.documentElement.scrollHeight, "
                                                 "documentWidth: document.documentElement.scrollWidth })");
            const int width = full ? size.value("documentWidth", 800) : size.value("width", 800);
            const int height = full ? std::min(8000, size.value("documentHeight", 600)) : size.value("height", 600);
            const Json snapshot = Command(connection, "Page.snapshotRect", { { "x", 0 }, { "y", 0 }, { "width", width }, { "height", height },
                { "coordinateSystem", full ? "Page" : "Viewport" } }, 30000000);
            const std::string url = snapshot.value("dataURL", "");
            const size_t comma = url.find(',');
            if (comma == std::string::npos)
                throw ToolError("the engine gave no picture");
            std::string data = url.substr(comma + 1);
            const int maxWidth = int(mcp::IntegerArgument(arguments, "max_width", 1600, 0, 16384));
            const std::string caption = "Tab " + connection->id + " rendered by WebCore, " + std::to_string(width) + "×"
                + std::to_string(height) + " CSS px";
            // The snapshot is in device pixels; scaled in the page (the
            // full-size picture is still the answer when that fails).
            if (maxWidth) {
                try {
                    const Json scaled = Script(connection, ScaleScript(data, maxWidth), 30000000);
                    if (scaled.is_string() && !scaled.get<std::string>().empty() && width > maxWidth)
                        data = scaled.get<std::string>();
                } catch (const ToolError&) {
                }
            }
            return ToolResult::Image(data, "image/png", caption);
        } });

    server.Add({ "inspector",
        "Sends any Web Inspector protocol command to a tab's page target and returns its result (domains: "
        "Runtime, Page, DOM, CSS, Network, Console, Debugger, DOMStorage, IndexedDB, LayerTree, Timeline, Heap, "
        "Canvas, Animation, Audit, Worker, Memory, CPUProfiler; see WebKit's Source/JavaScriptCore/inspector/protocol). "
        "Events are not returned; resource_usage records CPU/memory events and the other tools cover the common ones.",
        Schema().String("method", "Domain.command", true).Object("params", "The command's parameters").String("tab", kTabArgument)
            .String("extension", kExtensionArgument)
            .Integer("timeout_ms", "How long to wait (default 15000)").Integer("max_bytes", "Most of the result returned (default 200000)"),
        [b](const Json& arguments) {
            auto connection = Connect(*b, arguments);
            const Json parameters = mcp::HasArgument(arguments, "params") && arguments["params"].is_object() ? arguments["params"] : Json::object();
            const Json result = Command(connection, mcp::StringArgument(arguments, "method"), parameters,
                mcp::IntegerArgument(arguments, "timeout_ms", 15000, 100, 600000) * 1000);
            return ToolResult::Text(mcp::Truncate(result.dump(1, ' ', false, Json::error_handler_t::replace),
                size_t(mcp::IntegerArgument(arguments, "max_bytes", 200000, 100, 32 << 20))));
        }, false });

    server.Add({ "memory_action",
        "Asks web pages to free memory: gc runs a full JavaScript garbage collection in a tab's page (or every "
        "tab's with a page, all=true) and gives the web processes' resident memory before and after. (Dropping "
        "caches as under memory pressure, air/OS's release-memory, has no WPE interface.)",
        Schema().Enum("action", "gc", { "gc" }, true).String("tab", kTabArgument).Boolean("all", "Every tab with a page"),
        [b](const Json& arguments) {
            auto resident = [] {
                Json processes = Json::object();
                for (const auto& stat : SummitProcesses())
                    if (Role(stat) == "web")
                        processes[std::to_string(stat.pid)] = ProcessJson(stat).value("rss_kib", int64_t(0));
                return processes;
            };
            std::vector<std::string> tabs;
            if (mcp::BooleanArgument(arguments, "all", false))
                tabs = Sync([b] {
                    Json ids = Json::array();
                    for (const auto& window : b->windows()) {
                        if (window->isPrivate() && !gPrivateAllowed)
                            continue;
                        for (const auto& tab : window->tabs())
                            if (tab->view() && !tab->crashed())
                                ids.push_back(TabId(*window, *tab));
                    }
                    return ids;
                }).get<std::vector<std::string>>();
            else
                tabs.push_back(mcp::StringArgument(arguments, "tab"));
            const Json before = resident();
            Json collected = Json::array();
            for (const auto& tab : tabs) {
                Json entry = { { "tab", tab } };
                try {
                    auto connection = Connect(*b, { { "tab", tab } });
                    Command(connection, "Heap.enable", Json::object());
                    const int64_t started = Now();
                    Command(connection, "Heap.gc", Json::object(), 60000000);
                    entry["gcMs"] = (Now() - started) / 1000;
                    entry["tab"] = connection->id;
                    Send(connection, "Heap.disable", Json::object());
                } catch (const ToolError& error) {
                    entry["error"] = error.what();
                }
                collected.push_back(entry);
            }
            return ToolResult::Data({ { "collected", collected }, { "residentKiBBefore", before }, { "residentKiBAfter", resident() } });
        }, false });

    server.Add({ "page_detach",
        "Ends the inspector session of a tab (or all=true: every tab's and extension's), which the page tools keep "
        "from their first use: the page then stops sending console and network events.",
        Schema().String("tab", kTabArgument).String("extension", kExtensionArgument).Boolean("all", "Every session"),
        [b](const Json& arguments) {
            std::vector<std::shared_ptr<PageConnection>> ended;
            if (mcp::BooleanArgument(arguments, "all", false)) {
                std::lock_guard lock(sLock);
                for (auto& [id, connection] : sByTab)
                    ended.push_back(connection);
                sByTab.clear();
            } else {
                std::string id;
                if (const std::string extension = mcp::StringArgument(arguments, "extension", ""); !extension.empty())
                    id = "extension:" + extension;
                else {
                    const std::string requested = mcp::StringArgument(arguments, "tab");
                    id = Sync([b, requested] {
                        Tab& tab = ResolveTab(*b, requested);
                        return Json(TabId(tab.window(), tab));
                    }).get<std::string>();
                }
                std::lock_guard lock(sLock);
                if (auto found = sByTab.find(id); found != sByTab.end()) {
                    ended.push_back(found->second);
                    sByTab.erase(found);
                }
            }
            Json ids = Json::array();
            for (auto& connection : ended) {
                ids.push_back(connection->id);
                Retire(std::move(connection));
            }
            return ToolResult::Data({ { "detached", ids } });
        }, false });
}

} // namespace summit::desktop::mcp_tools
