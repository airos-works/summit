#if SUMMIT_MODERN_WEBKIT
// MCP tools for the browser itself: what runs, its tabs, what they show, and
// input to them (McpService.h).
#include "McpService.h"
#include "BrowserWindow.h"
#include "FeedService.h"
#include "Messages.h"
#include <Application.h>
#include "core/BuildTarget.h"
#include "core/McpAgent.h"
#include "core/PrivacyTest.h"
#include <WebKit/WebKitInfo.h>
#include <WebKit/WebKitView.h>
#include <Accelerant.h>
#include <Bitmap.h>
#include <BitmapStream.h>
#include <DataIO.h>
#include <File.h>
#include <Node.h>
#include <Screen.h>
#include <TranslatorRoster.h>
#include <View.h>
#include <fs_attr.h>
#include <image.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>

extern char** environ;

namespace summit {
namespace {
using mcp::Schema;
using mcp::Tool;
using mcp::ToolError;
using mcp::ToolResult;

const char* kTabArgument = "Tab as the tabs tool names it (\"WINDOW.TAB\", or TAB in the front window); "
    "omitted: the front window's selected tab";

// The package a file came from (packagefs's SYS:PACKAGE attribute), if any.
std::string PackageOf(const char* path)
{
    BNode node(path);
    char name[B_FILE_NAME_LENGTH] = "";
    const ssize_t length = node.ReadAttr("SYS:PACKAGE", B_STRING_TYPE, 0, name, sizeof(name) - 1);
    return length > 0 ? std::string(name, size_t(length)) : std::string();
}

std::string ImagePath(const char* fileName)
{
    int32 cookie = 0;
    image_info image;
    while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK) {
        const char* slash = std::strrchr(image.name, '/');
        if (!std::strcmp(slash ? slash + 1 : image.name, fileName)) return image.name;
    }
    return { };
}

std::string ExecutablePath()
{
    int32 cookie = 0;
    image_info image;
    while (get_next_image_info(B_CURRENT_TEAM, &cookie, &image) == B_OK)
        if (image.type == B_APP_IMAGE) return image.name;
    return { };
}

Json Environment(const std::string& pattern)
{
    Json variables = Json::object();
    static const char* const prefixes[] = { "SUMMIT_", "WEBKIT_", "JSC_", "MESA_", "GALLIUM_", "ZINK_", "LIBGL_",
        "__EGL_", "EGL_", "GBM_", "VK_", "LIBRARY_PATH", "MALLOC", "MIMALLOC_", "TZ", "LANG", "LC_" };
    for (char** entry = environ; entry && *entry; ++entry) {
        const std::string text = *entry;
        const size_t equals = text.find('=');
        if (equals == std::string::npos) continue;
        const std::string name = text.substr(0, equals);
        bool wanted = false;
        if (!pattern.empty()) wanted = mcp::Matches(pattern, name);
        else for (const char* prefix : prefixes) wanted = wanted || name.rfind(prefix, 0) == 0;
        // The server's own token is not repeated back.
        const bool secret = name.find("TOKEN") != std::string::npos || name.find("SECRET") != std::string::npos
            || name.find("PASSWORD") != std::string::npos;
        if (wanted) variables[name] = secret ? std::string("(hidden)") : text.substr(equals + 1);
    }
    return variables;
}

Json DisplayInfo()
{
    BScreen screen(B_MAIN_SCREEN_ID);
    Json display = {{"frame", {{"width", screen.Frame().Width() + 1}, {"height", screen.Frame().Height() + 1}}},
        {"deviceScale", BWebKitDisplayScale()}, {"colorSpace", int(screen.ColorSpace())}};
    display_mode mode;
    if (screen.GetMode(&mode) == B_OK && mode.timing.h_total && mode.timing.v_total)
        display["refreshHz"] = std::round(double(mode.timing.pixel_clock) * 1000.0 / (double(mode.timing.h_total) * mode.timing.v_total) * 100) / 100;
    accelerant_device_info device;
    if (screen.GetDeviceInfo(&device) == B_OK)
        display["accelerant"] = {{"name", device.name}, {"chipset", device.chipset}, {"memoryBytes", device.memory}};
    int32 count = 1;
    for (BScreen other(B_MAIN_SCREEN_ID); other.SetToNext() == B_OK && count < 16;) ++count;
    display["screens"] = count;
    return display;
}

// The screen (or part of it) as app_server shows it.
std::unique_ptr<BBitmap> CaptureScreen(const BRect* frame)
{
    BScreen screen(B_MAIN_SCREEN_ID);
    BBitmap* bitmap = nullptr;
    BRect area = frame ? *frame : screen.Frame();
    area = area & screen.Frame();
    if (!area.IsValid()) throw ToolError("that part of the screen is not on the screen");
    const status_t status = screen.GetBitmap(&bitmap, false, &area);
    if (status != B_OK || !bitmap) throw ToolError(std::string("app_server gave no picture: ") + std::strerror(status));
    return std::unique_ptr<BBitmap>(bitmap);
}

// Scales down to at most maxWidth pixels wide (bilinear), for the client's sake.
std::unique_ptr<BBitmap> Scaled(std::unique_ptr<BBitmap> source, int32 maxWidth)
{
    const BRect bounds = source->Bounds();
    if (maxWidth <= 0 || bounds.Width() + 1 <= maxWidth) return source;
    const float scale = maxWidth / (bounds.Width() + 1);
    const BRect target(0, 0, maxWidth - 1, std::max(0.0f, std::round((bounds.Height() + 1) * scale) - 1));
    auto scaled = std::make_unique<BBitmap>(target, B_BITMAP_ACCEPTS_VIEWS, B_RGB32);
    auto* view = new BView(target, "scale", B_FOLLOW_NONE, 0);
    scaled->AddChild(view);
    if (scaled->Lock()) {
        view->DrawBitmap(source.get(), bounds, target, B_FILTER_BITMAP_BILINEAR);
        view->Sync();
        scaled->Unlock();
    }
    scaled->RemoveChild(view);
    delete view;
    return scaled;
}

std::string EncodePNG(std::unique_ptr<BBitmap> bitmap)
{
    BBitmapStream stream(bitmap.release());
    BMallocIO output;
    const status_t status = BTranslatorRoster::Default()->Translate(&stream, nullptr, nullptr, &output, B_PNG_FORMAT);
    BBitmap* detached = nullptr;
    stream.DetachBitmap(&detached);
    delete detached;
    if (status != B_OK) throw ToolError(std::string("the PNG translator failed: ") + std::strerror(status));
    return std::string(static_cast<const char*>(output.Buffer()), output.BufferLength());
}

ToolResult ImageResult(const std::string& png, const Json& arguments, const std::string& caption)
{
    const std::string saveTo = mcp::StringArgument(arguments, "save_to");
    if (!saveTo.empty()) {
        BFile file(saveTo.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_ERASE_FILE);
        if (file.InitCheck() != B_OK || file.Write(png.data(), png.size()) != ssize_t(png.size()))
            throw ToolError("could not write " + saveTo);
        return ToolResult::Text(caption + "; saved to " + saveTo + " (" + std::to_string(png.size()) + " bytes)");
    }
    return ToolResult::Image(mcp::Base64(png.data(), png.size()), "image/png", caption);
}

// The request for a tab's window, with the tab added.
Json AskTab(const McpTabRef& ref, Json request, bigtime_t timeout = 3000000)
{
    if (ref.tab) request["tab"] = ref.tab;
    return McpAsk(ref.window, request, timeout, ("Window " + std::to_string(ref.windowKey)).c_str());
}

Json AllTabs()
{
    Json windows = Json::array();
    for (const auto& window : McpWindows()) {
        try {
            windows.push_back(McpAsk(window.messenger, {{"action", "tabs"}}, 3000000,
                ("Window " + std::to_string(window.key)).c_str()));
        } catch (const ToolError& error) {
            windows.push_back({{"key", window.key}, {"error", error.what()}});
        }
    }
    return windows;
}
}

void RegisterMcpBrowserTools(mcp::Server& server, const std::shared_ptr<McpContext>& context)
{
    server.Add({"summit_info",
        "What is running: Summit and engine versions and packages, the processes (browser, web, network) with "
        "their roles, the display (size, refresh, device scale, accelerant/GPU), the environment's trace and "
        "graphics switches, profile folder, uptime, windows and tabs. Start here.",
        Schema(),
        [context](const Json&) {
            Json info;
            const std::string executable = ExecutablePath();
            const std::string webkit = ImagePath("libWebKit.so.1");
            info["summit"] = {{"target", SUMMIT_TARGET_NAME}, {"executable", executable}, {"package", PackageOf(executable.c_str())},
                {"team", getpid()}, {"uptimeSeconds", double(system_time() - context->startedAt) / 1e6},
                {"profile", context->profile.string()}};
            info["engine"] = {{"webkit", BWebKitVersion()}, {"port", BWebKitPortVersion()}, {"revision", BWebKitSourceRevision()},
                {"library", webkit}, {"package", PackageOf(webkit.c_str())}};
            utsname name;
            if (uname(&name) == 0)
                info["system"] = {{"name", name.sysname}, {"release", name.release}, {"version", name.version}, {"machine", name.machine}};
            system_info system;
            if (get_system_info(&system) == B_OK) {
                info["system"]["cpus"] = system.cpu_count;
                info["system"]["memoryBytes"] = uint64(system.max_pages) * B_PAGE_SIZE;
                info["system"]["usedMemoryBytes"] = uint64(system.used_pages) * B_PAGE_SIZE;
                info["system"]["uptimeSeconds"] = double(system_time()) / 1e6;
            }
            info["display"] = DisplayInfo();
            Json processes = Json::array();
            for (team_id team : McpSummitTeams()) {
                team_info teamInfo;
                if (get_team_info(team, &teamInfo) != B_OK) continue;
                processes.push_back({{"team", team}, {"role", McpTeamRole(team)}, {"threads", teamInfo.thread_count},
                    {"ageSeconds", double(system_time() - teamInfo.start_time) / 1e6}});
            }
            info["processes"] = processes;
            info["environment"] = Environment({ });
            info["windows"] = McpWindows().size();
            info["log"] = {{"capturing", mcplog::Capturing()}, {"sinceSecondsAgo", mcplog::Capturing()
                ? double(system_time() - mcplog::Since()) / 1e6 : 0.0}};
            try {
                info["application"] = McpAsk(context->app, {{"action", "state"}}, 2000000, "The application thread (WebKit's main loop)");
            } catch (const ToolError& error) {
                info["application"] = {{"error", error.what()}};
            }
            return ToolResult::Data(info);
        }});

    server.Add({"tabs",
        "Every browser window and its tabs: id (\"WINDOW.TAB\"), address, title, loading state and errors, web "
        "process (team), frames delivered in the last second, zoom, capture state; window frame, focus and "
        "status line. A window that does not answer is reported (busy or hung).",
        Schema(),
        [](const Json&) { return ToolResult::Data({{"windows", AllTabs()}}); }});

    server.Add({"page_protections",
        "What Summit's protections did on a tab's page (#319), as its shield panel shows it: requests blocked, served "
        "a stand-in (redirected) and stopped as cloaked trackers (CNAME aliases) - the shield's badge is their sum -, "
        "cross-site cookies withheld, HTTPS upgrades, hiding lists that hid something (and whether a cookie notice was "
        "hidden); by_site groups the requests by site with why (the filter list), most first; choices are the "
        "site's own (shields down, blocking level, cross-site cookies, scripts, fingerprinting, HTTPS only). Counts "
        "start with each page load.",
        Schema().String("tab", kTabArgument),
        [](const Json& arguments) { return ToolResult::Data(AskTab(McpResolveTab(arguments), {{"action", "protections"}})); }});

    server.Add({"privacy_test",
        "Runs Summit's privacy self-test (#473, summit:privacy-test) in a new tab of the front window (or a new private "
        "window) against Summit's own test server on 127.0.0.1 and localhost, and returns its verdicts: each check "
        "(Global Privacy Control, tracking parameters, referrer, third-party cookies, storage and cache partitioning, "
        "fingerprinting noise and reduced values, WebRTC addresses) is protected, exposed (the setting is on but the "
        "protection did not hold), off (the setting is off) or untested; failures lists the exposed ones. Takes about "
        "ten seconds.",
        Schema().Enum("kind", "normal (default) or private", {"normal", "private"})
            .Integer("timeout", "Seconds to wait for the run (default 60)")
            .Boolean("close", "Close the test's tab afterwards (default true; a private window stays)"),
        [](const Json& arguments) {
            const bool privateWindow = mcp::HasArgument(arguments, "kind") && mcp::StringArgument(arguments, "kind") == "private";
            const auto before = privacytest::Service::Shared().Current();
            std::string opened;
            if (privateWindow) {
                if (!McpPrivateWindowsAllowed())
                    throw ToolError("private windows are not open to MCP clients (Preferences › Developer)");
                BMessage request(kNewWindow);
                request.AddString("url", privacytest::kPage);
                request.AddBool("private", true);
                be_app->PostMessage(&request);
            } else {
                const Json answer = McpAsk(McpResolveTab(Json::object()).window, {{"action", "open"},
                    {"url", privacytest::kPage}, {"select", true}}, 3000000, "The window");
                opened = answer.value("opened", "");
            }
            const auto deadline = std::chrono::steady_clock::now()
                + std::chrono::seconds(std::clamp<int64_t>(mcp::IntegerArgument(arguments, "timeout", 60), 5, 600));
            std::shared_ptr<privacytest::Run> run;
            while (std::chrono::steady_clock::now() < deadline) {
                run = privacytest::Service::Shared().Current();
                if (run && run != before && run->Finished()) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
            if (!run || run == before) throw ToolError("the privacy test did not start (see the tab)");
            Json results = run->Results();
            if (!opened.empty()) results["tab"] = opened;
            if (!opened.empty() && mcp::BooleanArgument(arguments, "close", true) && run->Finished()) {
                // The results page's frame removes what the test stored.
                std::this_thread::sleep_for(std::chrono::milliseconds(1500));
                try {
                    AskTab(McpResolveTab({{"tab", opened}}), {{"action", "close"}});
                } catch (const ToolError&) {
                }
            }
            return ToolResult::Data(results);
        }, false});

    server.Add({"open_tab",
        "Opens a tab (in the front window, or the given window) with an address or search text. agent: the tab "
        "is this session's own, opened in the background unless select is given, and closes when the session "
        "ends (or the user presses Stop); lean: its pages load no images and preload no media.",
        Schema().String("url", "Address (or text to search for); omitted: the new tab page", false)
            .Integer("window", "Window key (from tabs); omitted: the front window")
            .Boolean("select", "Select the new tab (default true; false for agent tabs)")
            .Integer("container", "Open the tab in this container (Firefox's firefox-container-N); omitted: none")
            .Boolean("agent", "The session's own tab, closed with the session")
            .Boolean("lean", "No images in this tab"),
        [](const Json& arguments) {
            Json windowArgument = Json::object();
            if (mcp::HasArgument(arguments, "window"))
                windowArgument["tab"] = std::to_string(mcp::IntegerArgument(arguments, "window", 0)) + ".0";
            McpTabRef ref = McpResolveTab(windowArgument, false);
            const bool agent = mcp::BooleanArgument(arguments, "agent", false);
            const bool lean = mcp::BooleanArgument(arguments, "lean", false);
            Json answer = McpAsk(ref.window, {{"action", "open"}, {"url", mcp::StringArgument(arguments, "url")},
                {"select", mcp::BooleanArgument(arguments, "select", !agent)}, {"lean", lean},
                {"container", mcp::IntegerArgument(arguments, "container", 0)}}, 3000000, "The window");
            const std::string opened = answer.value("opened", std::string());
            if (agent && !opened.empty()) {
                const std::string& session = mcp::CurrentCaller().session;
                if (session.empty()) answer["agent"] = "not kept: the client has no session (initialize gives one)";
                else {
                    mcp::Clients::Shared().AddAgentTab(session, opened, lean);
                    mcp::Clients::Shared().Acted(session, opened, mcp::SteadySeconds());
                    answer["agent"] = true;
                }
            }
            return ToolResult::Data(answer);
        }, false});

    server.Add({"open_window",
        "Opens a browser window: normal, private, or a private window with Tor (#330), with an address or the new tab page.",
        Schema().String("url", "Address; omitted: the new tab page", false)
            .Enum("kind", "normal (default), private or tor", {"normal", "private", "tor"}),
        [](const Json& arguments) {
            const std::string kind = mcp::HasArgument(arguments, "kind") ? mcp::StringArgument(arguments, "kind") : "normal";
            if (kind != "normal" && !McpPrivateWindowsAllowed())
                throw ToolError("private and Tor windows are not open to MCP clients (Preferences › Developer)");
            BMessage request(kNewWindow);
            if (mcp::HasArgument(arguments, "url")) request.AddString("url", mcp::StringArgument(arguments, "url").c_str());
            request.AddBool("private", kind != "normal");
            request.AddBool("tor", kind == "tor");
            be_app->PostMessage(&request);
            return ToolResult::Data({{"ok", true}, {"kind", kind}});
        }, false});

    server.Add({"tor",
        "Tor windows (#330): new_circuit gives the tab's site new Tor circuits and reloads it (File › New Tor Connection "
        "for This Site). Tor's state is in each Tor window's torState (tabs tool).",
        Schema().Enum("action", "What to do", {"new_circuit"}, true).String("tab", kTabArgument),
        [](const Json& arguments) {
            return ToolResult::Data(AskTab(McpResolveTab(arguments), {{"action", "new_tor_circuit"}}));
        }, false});

    server.Add({"navigate",
        "Loads an address (or searches for text) in a tab, which is selected first.",
        Schema().String("url", "Address or search text", true).String("tab", kTabArgument),
        [](const Json& arguments) {
            return ToolResult::Data(AskTab(McpResolveTab(arguments), {{"action", "navigate"},
                {"url", mcp::StringArgument(arguments, "url")}}));
        }, false});

    server.Add({"tab_control",
        "Acts on a tab: reload, stop, back, forward, select (activate=true also raises the window), close, zoom "
        "(factor 0.25-5), devtools (opens Summit's Developer Tools window for it, panel elements, network, console or storage). "
        "Tab tiling (Split View, up to 4 x 4): tile (puts the tab beside the tab with, on side left, right, top or bottom), "
        "join (as dropping the tab onto the tab with in the tab strip: into its tiling, a grid from four tiles), "
        "strip_drag (testing: drags the tab in the tab strip to share 0-1 of the way along the tab with and drops it; hold keeps "
        "the button down until strip_release), splitter_drag (testing: as splitter, by a pointer drag in the page area), "
        "sidebar_drag (testing: drags the vertical tab sidebar's edge position pixels, negative narrower; past its minimum it "
        "collapses, a collapsed one dragged out expands), pointer (testing: moves the real pointer to x, y in the window), "
        "strip_click (testing: a click at x, y in the tab strip, y negative from its bottom; button 2 secondary), untile, arrange "
        "(arrangement side-by-side, stacked or grid), follower (on: links clicked in the first tile load in the second), "
        "splitter (moves splitter index of the tiling to position, in the page area's pixels).",
        Schema().Enum("action", "What to do", {"reload", "stop", "back", "forward", "select", "close", "zoom", "devtools",
                "tile", "join", "untile", "arrange", "follower", "splitter", "splitter_drag", "strip_drag", "strip_release", "sidebar_drag",
                "pointer", "strip_click"}, true)
            .String("tab", kTabArgument).Number("factor", "Zoom factor for zoom").Boolean("activate", "For select: raise the window")
            .String("panel", "For devtools: elements, network, console or storage")
            .String("with", "For tile and join: the tab to tile beside (same window)")
            .Enum("side", "For tile: where the tab goes (default right)", {"left", "right", "top", "bottom"})
            .Enum("arrangement", "For arrange", {"side-by-side", "stacked", "grid"})
            .Boolean("on", "For follower").Integer("splitter", "For splitter: its index").Number("position", "For splitter; for sidebar_drag how far")
            .Number("x", "For pointer and strip_click").Number("y", "For pointer and strip_click").Integer("button", "For strip_click: 1 or 2")
            .Number("share", "For strip_drag: where along the tab with (0-1, default 0.5)").Boolean("hold", "For strip_drag: keep the button down"),
        [](const Json& arguments) {
            Json request = {{"action", mcp::StringArgument(arguments, "action")}};
            if (mcp::HasArgument(arguments, "factor")) request["factor"] = mcp::NumberArgument(arguments, "factor", 1);
            if (mcp::HasArgument(arguments, "activate")) request["activate"] = mcp::BooleanArgument(arguments, "activate", false);
            if (mcp::HasArgument(arguments, "panel")) request["panel"] = mcp::StringArgument(arguments, "panel");
            if (mcp::HasArgument(arguments, "with")) {
                // "1.4" (window.tab) or "4": the tab's id within the window.
                const std::string with = mcp::StringArgument(arguments, "with");
                request["with"] = std::atoll(with.substr(with.find('.') == std::string::npos ? 0 : with.find('.') + 1).c_str());
            }
            if (mcp::HasArgument(arguments, "side")) request["side"] = mcp::StringArgument(arguments, "side");
            if (mcp::HasArgument(arguments, "arrangement")) request["arrangement"] = mcp::StringArgument(arguments, "arrangement");
            if (mcp::HasArgument(arguments, "on")) request["on"] = mcp::BooleanArgument(arguments, "on", false);
            if (mcp::HasArgument(arguments, "splitter")) request["splitter"] = mcp::IntegerArgument(arguments, "splitter", 0);
            if (mcp::HasArgument(arguments, "position")) request["position"] = mcp::NumberArgument(arguments, "position", 0);
            if (mcp::HasArgument(arguments, "share")) request["share"] = mcp::NumberArgument(arguments, "share", 0.5);
            if (mcp::HasArgument(arguments, "hold")) request["hold"] = mcp::BooleanArgument(arguments, "hold", false);
            for (const char* name : {"x", "y"})
                if (mcp::HasArgument(arguments, name)) request[name] = mcp::NumberArgument(arguments, name, 0);
            if (mcp::HasArgument(arguments, "button")) request["button"] = mcp::IntegerArgument(arguments, "button", 1);
            return ToolResult::Data(AskTab(McpResolveTab(arguments), request));
        }, false});

    server.Add({"screenshot",
        "A PNG of what is shown: target screen (the whole main screen), window (a browser window's frame), page "
        "(the tab's page view as on screen). All come from app_server's frame buffer copy, so they show what the "
        "user sees, including drawing bugs; compare with page_render (the engine's own rendering) to tell a "
        "compositor or presentation fault from a layout one. max_width scales the picture down (default 1600).",
        Schema().Enum("target", "screen, window or page (default page)", {"screen", "window", "page"})
            .String("tab", kTabArgument).Integer("max_width", "Scale down to at most this width (0: full size)")
            .String("save_to", "Write the PNG to this path on the machine instead of returning it"),
        [](const Json& arguments) {
            const std::string target = mcp::StringArgument(arguments, "target", "page");
            const int32 maxWidth = int32(mcp::IntegerArgument(arguments, "max_width", 1600, 0, 16384));
            std::unique_ptr<BBitmap> bitmap;
            std::string caption;
            if (target == "screen") {
                bitmap = CaptureScreen(nullptr);
                caption = "The main screen";
            } else {
                McpTabRef ref = McpResolveTab(arguments);
                const Json geometry = AskTab(ref, {{"action", "geometry"}});
                if (geometry.contains("error")) throw ToolError(geometry["error"].get<std::string>());
                const Json& rect = geometry[target == "window" ? "window" : "view"];
                const BRect frame(rect["left"].get<float>(), rect["top"].get<float>(),
                    rect["left"].get<float>() + rect["width"].get<float>() - 1, rect["top"].get<float>() + rect["height"].get<float>() - 1);
                if (target == "page" && geometry.value("hidden", false))
                    throw ToolError("tab " + ref.id + " is not on screen (not selected); select it first or use page_render");
                bitmap = CaptureScreen(&frame);
                caption = (target == "window" ? "Window " + std::to_string(ref.windowKey) : "Page view of tab " + geometry.value("tab", ref.id))
                    + " at " + std::to_string(int(frame.left)) + "," + std::to_string(int(frame.top)) + " "
                    + std::to_string(int(frame.Width() + 1)) + "×" + std::to_string(int(frame.Height() + 1));
            }
            // A blanked desktop captures black.
            if (team_info blanker; [&] {
                    int32 cookie = 0;
                    while (get_next_team_info(&cookie, &blanker) == B_OK)
                        if (std::strstr(blanker.args, "screen_blanker")) return true;
                    return false;
                }())
                caption += " (screen_blanker is running: a blanked desktop captures black)";
            const BRect full = bitmap->Bounds();
            bitmap = Scaled(std::move(bitmap), maxWidth);
            if (bitmap->Bounds().Width() != full.Width())
                caption += " (scaled from " + std::to_string(int(full.Width() + 1)) + " px wide)";
            return ImageResult(EncodePNG(std::move(bitmap)), arguments, caption);
        }});

    server.Add({"frame_stats",
        "Frames the engine delivered to a tab's view over the last seconds (default 5): frames per second, "
        "gaps between frames (median, 95th percentile, longest, counts over 33/50/100 ms), frames put straight "
        "into the screen (direct present), the longest wait in the window's queue. Use while scrolling, playing "
        "video or animating; an idle page delivers no frames. With scroll=true a wheel burst of 60 notches at 60 "
        "per second is sent first and measured.",
        Schema().String("tab", kTabArgument).Number("seconds", "Window to report (0.1-60, default 5)")
            .Boolean("scroll", "Scroll the page first (a burst; then the report covers it)")
            .Number("delta", "For scroll: notches per event (positive down, default 3)"),
        [](const Json& arguments) {
            McpTabRef ref = McpResolveTab(arguments);
            double seconds = mcp::NumberArgument(arguments, "seconds", 5);
            if (mcp::BooleanArgument(arguments, "scroll", false)) {
                const Json started = AskTab(ref, {{"action", "burst"}, {"count", 60}, {"interval_ms", 16},
                    {"delta", mcp::NumberArgument(arguments, "delta", 3)}});
                if (started.contains("error")) throw ToolError(started["error"].get<std::string>());
                std::this_thread::sleep_for(std::chrono::milliseconds(1400));
                if (!mcp::HasArgument(arguments, "seconds")) seconds = 1.5;
            }
            return ToolResult::Data(AskTab(ref, {{"action", "frames"}, {"seconds", seconds}}));
        }});

    auto input = [](const Json& arguments, Json request) {
        McpTabRef ref = McpResolveTab(arguments);
        if (mcp::BooleanArgument(arguments, "activate", false)) request["activate"] = true;
        if (mcp::HasArgument(arguments, "modifiers")) request["modifiers"] = arguments["modifiers"];
        const Json answer = AskTab(ref, request);
        if (answer.contains("error")) throw ToolError(answer["error"].get<std::string>());
        return ToolResult::Data(answer);
    };
    server.Add({"click",
        "Clicks in a tab's page: an element by ref (from snapshot), role and name, visible text or label (scrolled "
        "into view and clicked in its middle; in a background tab with the element's own plain click), or at view "
        "coordinates (pixels from the page view's top left; default the middle), with synthesized mouse messages "
        "(the pointer does not move). Coordinates need the tab selected (activate=true selects it and raises the window).",
        Schema().String("tab", kTabArgument).Number("x", "X in the page view").Number("y", "Y in the page view")
            .String("ref", "An element's ref from snapshot (e12)").String("role", "Its role, with name")
            .String("name", "Its accessible name").String("text", "Its visible text").String("label", "A field's label")
            .Enum("button", "left (default), right or middle", {"left", "right", "middle"}).Integer("clicks", "1-3").Integer("count", "The same as clicks")
            .Enum("kind", "click (default), down, up or move", {"click", "down", "up", "move"})
            .StringArray("modifiers", "shift, control, command, option").Boolean("activate", "Select the tab and raise the window first")
            .String("extension", "Instead of the page: this extension's toolbar button (identifier from extensions); "
                "kind move is the pointer reaching it (pre-loads its popup), click opens it"),
        [input](const Json& arguments) {
            if (mcp::HasTarget(arguments)) return ToolResult::Data(McpAgentAct(arguments, "click"));
            Json request = {{"action", "input"}, {"kind", mcp::StringArgument(arguments, "kind", "click")},
                {"button", mcp::StringArgument(arguments, "button", "left")}, {"clicks", mcp::IntegerArgument(arguments, mcp::HasArgument(arguments, "clicks") ? "clicks" : "count", 1, 1, 3)}};
            if (mcp::HasArgument(arguments, "extension")) request["extension"] = mcp::StringArgument(arguments, "extension");
            if (mcp::HasArgument(arguments, "x")) request["x"] = mcp::NumberArgument(arguments, "x", 0);
            if (mcp::HasArgument(arguments, "y")) request["y"] = mcp::NumberArgument(arguments, "y", 0);
            return input(arguments, request);
        }, false});
    server.Add({"type_text",
        "Types text into a tab's page: into a field named by ref (from snapshot), role and name, or label (focused "
        "first; clear replaces its text, submit submits its form after), or else into the focused element. Key "
        "messages per character in the tab on screen; in a background tab the field's value is set with input events.",
        Schema().String("text", "What to type", true).String("tab", kTabArgument).Boolean("activate", "Select the tab and raise the window first")
            .String("ref", "A field's ref from snapshot (e12)").String("role", "Its role, with name").String("name", "Its accessible name")
            .String("label", "Its label or placeholder").Boolean("clear", "Replace the field's text").Boolean("submit", "Submit its form after (Enter)"),
        [input](const Json& arguments) {
            Json targetArguments = arguments;
            targetArguments.erase("text");
            if (mcp::HasTarget(targetArguments)) return ToolResult::Data(McpAgentAct(arguments, "type"));
            return input(arguments, {{"action", "input"}, {"kind", "text"}, {"text", mcp::StringArgument(arguments, "text")}});
        }, false});
    server.Add({"press_key",
        "Presses a key in a tab's page: enter, tab, escape, backspace, delete, space, left/right/up/down, home, "
        "end, pageup, pagedown, f1-f12 or one character, with modifiers. Escape closes the page's open context menu, if any.",
        Schema().String("key", "Key name", true).String("tab", kTabArgument).StringArray("modifiers", "shift, control, command, option")
            .Boolean("activate", "Select the tab and raise the window first"),
        [input](const Json& arguments) {
            return input(arguments, {{"action", "input"}, {"kind", "key"}, {"key", mcp::StringArgument(arguments, "key")}});
        }, false});
    server.Add({"scroll",
        "Scrolls a tab's page with mouse wheel messages at a point (default the middle): one event of dy notches "
        "(positive scrolls down), or with count a burst paced at interval_ms (default 16 ms, as a fast wheel), "
        "which frame_stats can then measure. With phase, one touchpad message instead: dx/dy in fractions of a "
        "step (air/OS's precise deltas) at that point of a gesture. With gesture, a whole touchpad gesture paced "
        "in time: [[ms after the step before, dx, dy], ...] in fractions of a step, the first step sent as began "
        "(no movement), the last as ended, the others as changed.",
        Schema().String("tab", kTabArgument).Number("dy", "Vertical notches per event (default 3)").Number("dx", "Horizontal notches")
            .Number("x", "X in the page view").Number("y", "Y in the page view").Integer("count", "Events in a burst")
            .Integer("interval_ms", "Time between burst events").Boolean("activate", "Select the tab and raise the window first")
            .String("phase", "A touchpad gesture's message: began, changed or ended (ended sends no movement)")
            .NumberRows("gesture", "A touchpad gesture: [[delay_ms, dx, dy], ...] (began, changed..., ended)"),
        [input](const Json& arguments) {
            if (arguments.contains("gesture")) {
                const Json& steps = arguments["gesture"];
                if (!steps.is_array() || steps.size() < 2 || steps.size() > 100000)
                    return ToolResult::Error("gesture is a list of at least two [delay_ms, dx, dy] steps");
                for (const auto& step : steps) {
                    if (!step.is_array() || step.size() != 3 || !step[0].is_number() || !step[1].is_number() || !step[2].is_number())
                        return ToolResult::Error("each gesture step is [delay_ms, dx, dy]");
                }
                Json request = {{"action", "burst"}, {"count", 1}, {"interval_ms", 0}, {"gesture", steps}};
                if (mcp::HasArgument(arguments, "x")) request["x"] = mcp::NumberArgument(arguments, "x", 0);
                if (mcp::HasArgument(arguments, "y")) request["y"] = mcp::NumberArgument(arguments, "y", 0);
                return input(arguments, request);
            }
            if (mcp::HasArgument(arguments, "count")) {
                Json request = {{"action", "burst"}, {"count", mcp::IntegerArgument(arguments, "count", 30, 1, 10000)},
                    {"interval_ms", mcp::IntegerArgument(arguments, "interval_ms", 16, 0, 1000)},
                    {"delta", mcp::NumberArgument(arguments, "dy", 3)},
                    {"delta_x", mcp::NumberArgument(arguments, "dx", 0)}};
                if (mcp::HasArgument(arguments, "x")) request["x"] = mcp::NumberArgument(arguments, "x", 0);
                if (mcp::HasArgument(arguments, "y")) request["y"] = mcp::NumberArgument(arguments, "y", 0);
                return input(arguments, request);
            }
            Json request = {{"action", "input"}, {"kind", "scroll"}, {"dy", mcp::NumberArgument(arguments, "dy", 3)},
                {"dx", mcp::NumberArgument(arguments, "dx", 0)}};
            if (mcp::HasArgument(arguments, "phase")) {
                const std::string phase = mcp::StringArgument(arguments, "phase", "");
                const int phaseCode = phase == "began" ? 1 : phase == "changed" ? 2 : phase == "ended" ? 3 : 0;
                if (!phaseCode) return ToolResult::Error("phase is began, changed or ended");
                request["phase"] = phaseCode;
            }
            if (mcp::HasArgument(arguments, "x")) request["x"] = mcp::NumberArgument(arguments, "x", 0);
            if (mcp::HasArgument(arguments, "y")) request["y"] = mcp::NumberArgument(arguments, "y", 0);
            return input(arguments, request);
        }, false});

    server.Add({"extensions",
        "Installed extensions: identifier, name, version, enabled, loaded, the base URL of its pages "
        "(webkit-extension://…, open its pages with open_tab to inspect them), errors and notices from loading, "
        "private-window access, toolbar pin. Extension background pages' and popups' console messages are in "
        "logs (filter by the extension's name or URL) for pages made after the server started: restart an "
        "extension with extension_control to have its background page's.",
        Schema(),
        [context](const Json&) {
            return ToolResult::Data(McpAsk(context->app, {{"action", "extensions"}}, 3000000, "The application thread (WebKit's main loop)"));
        }});
    server.Add({"extension_control",
        "Enables or disables an installed extension (disabling unloads it; enabling loads it again: a quick way "
        "to restart an extension's background page).",
        Schema().String("extension", "Identifier from extensions", true).Boolean("enabled", "true loads it, false unloads it", true),
        [context](const Json& arguments) {
            return ToolResult::Data(McpAsk(context->app, {{"action", "extension_enable"},
                {"extension", mcp::StringArgument(arguments, "extension")}, {"enabled", mcp::BooleanArgument(arguments, "enabled", true)}},
                3000000, "The application thread (WebKit's main loop)"));
        }, false});

    server.Add({"install_extension",
        "Installs an extension from a package (CRX, ZIP, XPI) or an unpacked folder on this computer, granting the "
        "access it asks for without the review prompt (for tests). Returns at once: poll extensions until "
        "installerBusy is false, then read installerStatus and the new entry. An unpacked folder that changes "
        "later needs SUMMIT_EXTENSION_DEVELOPER_MODE=1 to load again.",
        Schema().String("path", "Absolute path of the package or folder", true)
            .Boolean("privateWindows", "Allow it in private windows").Boolean("fileURLs", "Allow access to local files"),
        [context](const Json& arguments) {
            return ToolResult::Data(McpAsk(context->app, {{"action", "extension_install"},
                {"path", mcp::StringArgument(arguments, "path")},
                {"privateWindows", mcp::BooleanArgument(arguments, "privateWindows", false)},
                {"fileURLs", mcp::BooleanArgument(arguments, "fileURLs", false)}},
                3000000, "The application thread (WebKit's main loop)"));
        }, false});
    server.Add({"downloads",
        "The downloads panel's list (this and earlier sessions, private windows' too): id, state (active, paused, "
        "succeeded, failed, cancelled), addresses, file, bytes, whether a partial file is kept and the download can "
        "resume, and the panel's status line. do=start downloads url in the front window; pause, resume, cancel, "
        "retry and remove act on the download id as the panel's buttons do; clear is Clear List.",
        Schema().Enum("do", "list (default), start, pause, resume, cancel, retry, remove or clear",
            {"list", "start", "pause", "resume", "cancel", "retry", "remove", "clear"})
            .Integer("id", "For pause, resume, cancel, retry and remove: the download's id from list")
            .String("url", "For start: the address to download"),
        [context](const Json& arguments) {
            return ToolResult::Data(McpAsk(context->app, {{"action", "downloads"}, {"do", mcp::StringArgument(arguments, "do", "list")},
                {"id", uint64(mcp::IntegerArgument(arguments, "id", 0))}, {"url", mcp::StringArgument(arguments, "url", "")}},
                3000000, "The application thread (WebKit's main loop)"));
        }, false});
    server.Add({"bookmarks",
        "The bookmarks as a tree: the bookmarks bar and Other Bookmarks with their folders, each node with its id. "
        "action=import reads path as File › Import Bookmarks and History does (WebPositive's Bookmarks folder, an "
        "exported bookmarks HTML file, Chrome's Bookmarks file, Firefox's places.sqlite) into \"Imported from …\"; "
        "action=export writes every bookmark to path as bookmarks HTML.",
        Schema().Enum("action", "list (default), import or export", {"list", "import", "export"})
            .String("path", "For import and export: a path on this machine")
            .Boolean("history", "For import: the history of visited pages too (default true)"),
        [context](const Json& arguments) {
            const std::string action = mcp::StringArgument(arguments, "action", "list");
            if (action != "list" && mcp::StringArgument(arguments, "path", "").empty()) throw ToolError(action + " needs a path");
            return ToolResult::Data(McpAsk(context->app, {{"action", "bookmarks"}, {"do", action},
                {"path", mcp::StringArgument(arguments, "path", "")}, {"history", mcp::BooleanArgument(arguments, "history", true)}},
                60000000, "The application thread (WebKit's main loop)"));
        }, false});
#if SUMMIT_MODERN_WEBKIT
    server.Add({"feeds",
        "The feed reader (summit:feeds): the feeds followed (with unread counts, folders, when each was last fetched and "
        "any error) and their posts. action=posts lists posts (feed: one feed's id; unread: only unread; limit); "
        "follow (url, title, folder, interval minutes), unfollow (feed), refresh (feed, or every feed), read (feed, post, "
        "read), import (path: an OPML file), export (path).",
        Schema().Enum("action", "list (default), posts, follow, unfollow, refresh, read, import or export",
                {"list", "posts", "follow", "unfollow", "refresh", "read", "import", "export"})
            .String("feed", "A feed's id (from list)").String("post", "A post's id (from posts)")
            .String("url", "For follow: the feed's address").String("title", "For follow: its name")
            .String("folder", "For follow: a folder").Integer("interval", "For follow: minutes between fetches (0: only when asked)")
            .Boolean("unread", "For posts: only unread ones").Boolean("read", "For read: read (default) or unread")
            .Integer("limit", "For posts: at most this many (default 50)").String("path", "For import and export: a path on this machine"),
        [context](const Json& arguments) {
            auto& service = FeedService::For(context->profile);
            const auto store = service.Store();
            const std::string action = mcp::StringArgument(arguments, "action", "list");
            const std::string feed = mcp::StringArgument(arguments, "feed", "");
            Json result;
            if (action == "list") {
                Json feeds = Json::array();
                for (const auto& item : store->Feeds())
                    feeds.push_back({{"id", item.id}, {"url", item.url}, {"title", item.title}, {"site", item.siteURL},
                        {"folder", item.folder}, {"interval", item.interval}, {"notify", item.notify},
                        {"unread", store->Unread(item.id)}, {"posts", store->Posts(item.id).size()},
                        {"lastChecked", item.lastChecked}, {"lastSuccess", item.lastSuccess}, {"nextCheck", item.nextCheck},
                        {"failures", item.failures}, {"error", item.error}});
                result["feeds"] = feeds;
            } else if (action == "posts") {
                const bool unread = mcp::BooleanArgument(arguments, "unread", false);
                const auto limit = size_t(std::clamp<int64_t>(mcp::IntegerArgument(arguments, "limit", 50), 1, 1000));
                FeedsPageView view {feed.empty() ? (unread ? "unread" : "all") : "feed:" + feed, ""};
                Json posts = Json::array();
                for (const auto& [id, post] : FeedsViewPosts(*store, view, SIZE_MAX)) {
                    if (unread && post.read) continue;
                    if (posts.size() >= limit) break;
                    Json enclosures = Json::array();
                    for (const auto& enclosure : post.enclosures)
                        enclosures.push_back({{"url", enclosure.url}, {"type", enclosure.type}, {"length", enclosure.length}});
                    posts.push_back({{"feed", id}, {"id", post.id}, {"title", post.title}, {"link", post.link},
                        {"author", post.author}, {"published", post.published}, {"read", post.read}, {"starred", post.starred},
                        {"youtube", post.youtube}, {"enclosures", enclosures}, {"text", FeedPlainText(post.content).substr(0, 600)}});
                }
                result["posts"] = posts;
            } else if (action == "follow") {
                const auto url = mcp::StringArgument(arguments, "url", "");
                const auto id = store->Follow(url, mcp::StringArgument(arguments, "title", ""), "",
                    mcp::StringArgument(arguments, "folder", ""), int(mcp::IntegerArgument(arguments, "interval", 60)));
                if (id.empty()) throw ToolError("follow needs an http or https url");
                service.Refresh(id);
                result["id"] = id;
            } else if (action == "unfollow") {
                if (!store->Unfollow(feed)) throw ToolError("no feed " + feed);
                result["unfollowed"] = feed;
            } else if (action == "refresh") {
                service.Refresh(feed);
                result["refreshing"] = feed.empty() ? "every feed" : feed;
            } else if (action == "read") {
                result["changed"] = store->SetRead(feed, mcp::StringArgument(arguments, "post", ""),
                    mcp::BooleanArgument(arguments, "read", true));
            } else if (action == "import" || action == "export") {
                const auto path = mcp::StringArgument(arguments, "path", "");
                if (path.empty()) throw ToolError(action + " needs a path");
                if (action == "export") {
                    std::ofstream file(path, std::ios::binary | std::ios::trunc);
                    file << ExportOPML(store->Feeds());
                    if (!file.flush()) throw ToolError("could not write " + path);
                    result["exported"] = store->Feeds().size();
                } else {
                    std::ifstream file(path, std::ios::binary);
                    if (!file) throw ToolError("could not read " + path);
                    std::ostringstream text;
                    text << file.rdbuf();
                    size_t added = 0;
                    const auto feeds = ParseOPML(text.str());
                    for (const auto& item : feeds)
                        if (!store->FindURL(item.url) && !store->Follow(item.url, item.title, item.siteURL, item.folder, 60).empty()) ++added;
                    if (added) service.Refresh();
                    result["listed"] = feeds.size();
                    result["imported"] = added;
                }
            }
            if (action != "list" && action != "posts") service.Changed(false);
            return ToolResult::Data(result);
        }, false});
#endif
    server.Add({"preferences",
        "Summit's settings as the profile keeps them (home page, search engine, session restore, appearance, "
        "site permissions, cross-site tracking prevention and its exceptions, link handlers, trusted certificates; "
        "the MCP server's port). show=true also opens the Preferences window (tab: general, browsing, privacy, data, "
        "sites, links, developer, autofill, security or shortcuts).",
        Schema().Boolean("show", "Open the Preferences window").Enum("tab", "Which tab to show",
            {"general", "browsing", "privacy", "data", "sites", "links", "developer", "autofill", "security", "shortcuts"}),
        [context](const Json& arguments) {
            if (mcp::BooleanArgument(arguments, "show", false)) {
                BMessage show('pref');
                show.AddString("tab", mcp::StringArgument(arguments, "tab", "general").c_str());
                context->app.SendMessage(&show);
            }
            return ToolResult::Data(McpAsk(context->app, {{"action", "preferences"}}, 3000000, "The application thread (WebKit's main loop)"));
        }, false});

    server.Add({"containers",
        "Containers without an extension (#634, #635): do=list (default) gives the containers (temporary ones "
        "marked), the website rules, the container new tabs open in and the containers each window's tabs and "
        "closed tabs hold; create (name, color, icon), update (container, name/color/icon), remove (container); "
        "temporary opens url (or the new tab page) in a new temporary container in the front window; rule sets "
        "host -> container (0 removes); new_tabs sets value (0 none, -1 a new temporary container, or a "
        "container); check removes now the temporary containers nothing holds (the browser does it a few "
        "seconds after one loses its last tab). Site choices such as Compatibility mode (#628): do=site_choice "
        "with site, permission (compatibility, shields, content-blocker, ...) and state (1 on, 0 off, -1 default), "
        "as the shield panel sends them; the page loads again to see it.",
        Schema().Enum("do", "list, create, update, remove, temporary, rule, new_tabs, check or site_choice",
                     {"list", "create", "update", "remove", "temporary", "rule", "new_tabs", "check", "site_choice"})
            .Integer("container", "A container's identifier").String("name", "Name").String("color", "Firefox's colour name")
            .String("icon", "Firefox's icon name").String("url", "Address for do=temporary").String("host", "Site for do=rule")
            .Integer("value", "For do=new_tabs").String("site", "For do=site_choice").String("permission", "For do=site_choice")
            .Integer("state", "For do=site_choice"),
        [context](const Json& arguments) {
            Json request = {{"action", "containers"}, {"do", mcp::StringArgument(arguments, "do", "list")}};
            for (const char* key : {"name", "color", "icon", "url", "host", "site", "permission"})
                if (mcp::HasArgument(arguments, key)) request[key] = mcp::StringArgument(arguments, key);
            for (const char* key : {"container", "value", "state"})
                if (mcp::HasArgument(arguments, key)) request[key] = mcp::IntegerArgument(arguments, key, 0);
            return ToolResult::Data(McpAsk(context->app, request, 5000000, "The application thread (WebKit's main loop)"));
        }, false});

    server.Add({"updates",
        "Summit's own updates (File › Check for Updates…): the build that runs (its summit and summit_webkit "
        "packages and commit, or why it cannot update itself), the release it updates from, the daily check, the "
        "last check's result and the update window (phase, status, progress). do=check checks now as the menu "
        "does (the Checking for updates window, then the update window for a newer build); install, later and "
        "changes press that window's buttons, cancel the Cancel of the checking window.",
        Schema().Enum("do", "status (default), check, install, later, changes or cancel",
            {"status", "check", "install", "later", "changes", "cancel"}),
        [context](const Json& arguments) {
            return ToolResult::Data(McpAsk(context->app, {{"action", "updates"}, {"do", mcp::StringArgument(arguments, "do", "status")}},
                5000000, "The application thread (WebKit's main loop)"));
        }, false});

    server.Add({"clear_data",
        "Clear the profile's data as Preferences › History and Data does, for all time: history (with form history "
        "and favicons), site_data (cookies, storage, IndexedDB, service workers, form history, tracking records; the "
        "profile's and every container's) and cache. Returns at once; pending counts site data and cache removals "
        "still running (call again with no what until it is 0).",
        Schema().StringArray("what", "history, site_data and/or cache"),
        [context](const Json& arguments) {
            Json what = Json::array();
            if (auto list = arguments.find("what"); list != arguments.end() && list->is_array()) what = *list;
            return ToolResult::Data(McpAsk(context->app, {{"action", "clear_data"}, {"what", what}}, 3000000,
                "The application thread (WebKit's main loop)"));
        }, false});
}
}
#endif
