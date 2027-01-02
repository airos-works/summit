// Summit for Linux: MCP tools for the browser's own data and settings and
// for the system, as air/OS's (src/ui/McpBrowserTools.cpp,
// src/ui/McpSystemTools.cpp): bookmarks, feeds, preferences, updates,
// clear_data, privacy_test, tor, extension_control, install_extension,
// set_environment, restart_process, syslog, crash_reports and stacks.
#include "Browser.h"
#include "Extensions.h"
#include "Feeds.h"
#include "McpTools.h"
#include "Profiler.h"
#include "TaskManager.h"
#include "UpdateCheck.h"
#include "core/Bookmarks.h"
#include "core/FeedPages.h"
#include "core/Feeds.h"
#include "core/PrivacyTest.h"
#include <glib.h>
#include <wpe/webkit.h>
#include <algorithm>
#include <chrono>
#include <csignal>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <sys/prctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

// The engine's diagnostics (UIProcess/API/wpe/SummitDiagnosticsWPE.cpp in
// the engine), declared here as the engine's other Summit additions are.
extern "C" {
int webkit_summit_web_view_get_web_process_id(WebKitWebView*);
void webkit_summit_process_diagnostics(int pid, const char* request, unsigned timeoutMs, void (*function)(const char* json, gpointer userData), gpointer userData);
char* webkit_summit_engine_report(void);
}

namespace summit::desktop::mcp_tools {

namespace {

using namespace summit::desktop::mcpx;
using summit::mcp::Schema;
using summit::mcp::ToolError;
using summit::mcp::ToolResult;
namespace mcp = summit::mcp;
namespace fs = std::filesystem;

const char* kTabArgument = "Tab as the tabs tool names it (\"WINDOW.TAB\", or TAB in any window); "
    "omitted: the front window's selected tab";

Json BookmarkJson(const summit::BookmarkNode& item)
{
    Json result = { { "id", item.id }, { "title", item.title } };
    if (!item.metadata.description.empty())
        result["description"] = item.metadata.description;
    if (!item.metadata.tags.empty())
        result["tags"] = item.metadata.tags;
    if (!item.metadata.keywords.empty()) {
        result["keywords"] = Json::array();
        for (const auto& keyword : item.metadata.keywords)
            result["keywords"].push_back({ { "name", keyword.name }, { "postData", keyword.postData }, { "charset", keyword.charset } });
    }
    if (item.separator)
        result["separator"] = true;
    else if (!item.folder)
        result["url"] = item.url;
    else {
        result["children"] = Json::array();
        for (const auto& child : item.children)
            result["children"].push_back(BookmarkJson(child));
    }
    return result;
}

// A command's output (stdout and stderr), at most limit bytes, or why it
// could not run.
struct Output {
    bool ran = false;
    int status = -1;
    std::string text;
};

Output Run(const std::vector<std::string>& command, int timeoutSeconds, size_t limit = 4 << 20)
{
    Output output;
    std::vector<std::string> argv = { "timeout", "-k", "2", std::to_string(timeoutSeconds) };
    argv.insert(argv.end(), command.begin(), command.end());
    std::vector<char*> pointers;
    for (auto& argument : argv)
        pointers.push_back(argument.data());
    pointers.push_back(nullptr);
    gchar* out = nullptr;
    gint status = 0;
    GError* error = nullptr;
    if (!g_spawn_sync(nullptr, pointers.data(), nullptr, static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL),
            nullptr, nullptr, &out, nullptr, &status, &error)) {
        output.text = error ? error->message : "could not run";
        g_clear_error(&error);
        return output;
    }
    output.ran = true;
    output.status = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    output.text = out ? out : "";
    g_free(out);
    if (output.text.size() > limit)
        output.text = output.text.substr(output.text.size() - limit);
    return output;
}

bool HasProgram(const char* name)
{
    gchar* path = g_find_program_in_path(name);
    const bool found = path;
    g_free(path);
    return found;
}

// Lines matching a glob (or containing a text), the last count of them.
std::string LastLines(const std::string& text, std::string pattern, size_t count)
{
    if (!pattern.empty() && pattern.find('*') == std::string::npos && pattern.find('?') == std::string::npos)
        pattern = "*" + pattern + "*";
    std::vector<std::string> lines;
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);)
        if (pattern.empty() || mcp::Matches(pattern, line))
            lines.push_back(line);
    std::string result;
    for (size_t i = lines.size() > count ? lines.size() - count : 0; i < lines.size(); ++i)
        result += lines[i] + "\n";
    return result;
}

// The process a tool is about: a tab's web process (by its view's
// process, found among Summit's web processes) or a pid of Summit's.
int TabWebProcess(Browser& browser, const std::string& tab)
{
    // The engine names the process that shows the tab's page.
    const Json pid = Sync([&browser, tab] {
        Tab& found = ResolveTab(browser, tab);
        if (!found.view())
            throw ToolError("The tab has no page (not shown since Summit started, or discarded): select it first.");
        return Json(webkit_summit_web_view_get_web_process_id(found.view()));
    });
    if (pid.get<int>() <= 0)
        throw ToolError("the engine has not started the tab's web process yet");
    return pid.get<int>();
}

// The web processes with a page of a locked space (#1377): the engine tells
// their addresses, so they aren't asked.
std::set<int> LockedProcesses(Browser& browser)
{
    const Json pids = Sync([&browser] {
        Json pids = Json::array();
        for (const auto& window : browser.windows())
            for (const auto& tab : window->tabs())
                if (tab->view() && !browser.mayShow(*tab))
                    pids.push_back(webkit_summit_web_view_get_web_process_id(tab->view()));
        return pids;
    });
    return pids.get<std::set<int>>();
}

// Asks an engine process about itself (air/OS's BWebKitProcessDiagnostics):
// its answer, or a tool error when none came.
Json ProcessReport(int pid, const Json& request, int timeoutMs)
{
    struct Waiting {
        std::function<void(Json)> reply;
        std::function<void(std::string)> fail;
        int pid;
    };
    const std::string text = request.dump();
    Json report = OnMain([pid, text, timeoutMs](auto reply, auto fail) {
        webkit_summit_process_diagnostics(pid, text.c_str(), static_cast<unsigned>(timeoutMs) + 3000, [](const char* json, gpointer data) {
            std::unique_ptr<Waiting> waiting(static_cast<Waiting*>(data));
            if (!json) {
                waiting->fail("process " + std::to_string(waiting->pid) + " gave no answer (not an engine process, or it is stuck as a whole)");
                return;
            }
            Json parsed = Json::parse(json, nullptr, false);
            if (parsed.is_discarded())
                waiting->fail("the engine's answer is not JSON");
            else
                waiting->reply(parsed);
        }, new Waiting { reply, fail, pid });
    }, timeoutMs + 6000);
    return report;
}

// The engine's own processes, as it lists them.
Json EngineReport()
{
    return Sync([] {
        char* text = webkit_summit_engine_report();
        Json report = Json::parse(text ? text : "{}", nullptr, false);
        g_free(text);
        if (report.is_discarded())
            report = Json::object();
        return report;
    });
}

// Stack traces with gdb (when it is installed and the system lets it
// attach: Yama's ptrace_scope 0, or Summit's own process, which allows its
// debugger for the moment). Per thread: the kernel's view too.
std::string Stacks(int pid, int depth, const std::string& filter)
{
    std::string text;
    const auto threads = Threads(pid);
    text += "Process " + std::to_string(pid) + ", " + std::to_string(threads.size()) + " threads (kernel state, wait channel):\n";
    std::string pattern = filter;
    if (!pattern.empty() && pattern.find('*') == std::string::npos)
        pattern = "*" + pattern + "*";
    for (const auto& [tid, stat] : threads) {
        if (!pattern.empty() && !mcp::Matches(pattern, stat.comm))
            continue;
        const std::string base = "/proc/" + std::to_string(pid) + "/task/" + std::to_string(tid);
        std::string wchan = ReadFile(base + "/wchan", 256);
        std::string syscall = ReadFile(base + "/syscall", 256);
        if (!syscall.empty() && syscall.back() == '\n')
            syscall.pop_back();
        text += "  " + std::to_string(tid) + " " + stat.comm + " [" + std::string(1, stat.state) + "] "
            + (wchan.empty() || wchan == "0" ? std::string() : "in " + wchan) + (syscall.empty() ? "" : " syscall " + syscall.substr(0, syscall.find(' '))) + "\n";
    }
    std::string gdb = HasProgram("gdb") ? "gdb" : "";
    if (gdb.empty()) {
        text += "\nNo stack traces: gdb is not installed (install it for them).\n";
        return text;
    }
    std::vector<std::string> command = { gdb, "-nx", "-batch", "-ex", "set pagination off", "-ex", "set print thread-events off",
        "-ex", "set auto-load safe-path /", "-ex", "attach " + std::to_string(pid),
        "-ex", "thread apply all bt " + std::to_string(depth), "-ex", "detach" };
    const bool self = pid == getpid();
    Output output;
    if (self) {
        // Yama lets a process be traced by its ancestors only; Summit names
        // the debugger it starts as its own for the moment it reads.
        std::vector<std::string> argv = { "timeout", "-k", "2", "30" };
        argv.insert(argv.end(), command.begin(), command.end());
        std::vector<char*> pointers;
        for (auto& argument : argv)
            pointers.push_back(argument.data());
        pointers.push_back(nullptr);
        GPid child = 0;
        gint outFd = -1;
        GError* error = nullptr;
        if (!g_spawn_async_with_pipes(nullptr, pointers.data(), nullptr, static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD | G_SPAWN_STDERR_TO_DEV_NULL),
                nullptr, nullptr, &child, nullptr, &outFd, nullptr, &error)) {
            text += "\ngdb could not start: " + std::string(error ? error->message : "") + "\n";
            g_clear_error(&error);
            return text;
        }
        prctl(PR_SET_PTRACER, PR_SET_PTRACER_ANY, 0, 0, 0);
        std::string all;
        char buffer[65536];
        for (ssize_t n; (n = read(outFd, buffer, sizeof(buffer))) > 0;)
            all.append(buffer, size_t(n));
        close(outFd);
        int status = 0;
        waitpid(child, &status, 0);
        g_spawn_close_pid(child);
        prctl(PR_SET_PTRACER, 0, 0, 0, 0);
        output.ran = true;
        output.text = all;
    } else
        output = Run(command, 30);
    if (!output.ran) {
        text += "\ngdb could not run: " + output.text + "\n";
        return text;
    }
    if (output.text.find("ptrace: Operation not permitted") != std::string::npos || output.text.find("Could not attach") != std::string::npos) {
        text += "\ngdb may not attach: the system allows tracing a process by its ancestors only (Yama ptrace_scope "
            + ReadFile("/proc/sys/kernel/yama/ptrace_scope", 16).substr(0, 1)
            + "). As root: echo 0 > /proc/sys/kernel/yama/ptrace_scope while debugging.\n";
        return text;
    }
    // Only the threads asked for, from gdb's "Thread N (Thread 0x… (LWP tid) "name")" blocks.
    std::string kept;
    std::istringstream stream(output.text);
    bool keep = pattern.empty();
    for (std::string line; std::getline(stream, line);) {
        if (line.rfind("Thread ", 0) == 0) {
            // Thread 2 (Thread 0x7f… (LWP 154) "pool-spawner"):
            const auto close = line.rfind('"'), open = close == std::string::npos ? close : line.rfind('"', close - 1);
            const std::string name = open == std::string::npos ? line : line.substr(open + 1, close - open - 1);
            keep = pattern.empty() || mcp::Matches(pattern, name);
        }
        if (keep && (line.rfind("Thread ", 0) == 0 || line.rfind("#", 0) == 0 || line.empty()))
            kept += line + "\n";
    }
    text += "\nStacks (gdb):\n" + kept;
    return text;
}

} // namespace

void RegisterBrowserTools(mcp::Server& server, Browser& browser)
{
    Browser* b = &browser;

    server.Add({ "bookmarks",
        "The bookmarks as a tree: the bookmarks bar and Other Bookmarks with their folders, each node with its id. "
        "action=import reads path as Import from Another Browser › Import from a File does (an exported bookmarks HTML file, "
        "Chrome's Bookmarks file, Firefox's places.sqlite) into \"Imported from …\"; action=export writes every "
        "bookmark to path as bookmarks HTML.",
        Schema().Enum("action", "list (default), import or export", { "list", "import", "export" })
            .String("path", "For import and export: a path on this machine"),
        [b](const Json& arguments) {
            const std::string action = mcp::StringArgument(arguments, "action", "list");
            const std::string path = mcp::StringArgument(arguments, "path", "");
            if (action != "list" && path.empty())
                throw ToolError(action + " needs a path");
            if (action == "import" || action == "export")
                return ToolResult::Data(OnMain([b, action, path](auto reply, auto) {
                    auto told = [reply, action, path](std::string message) {
                        Json answer { { "message", message } };
                        if (action == "export")
                            answer["path"] = path;
                        reply(answer);
                    };
                    action == "import" ? b->importBookmarks(path, told) : b->exportBookmarks(path, told);
                }, 60000));
            return ToolResult::Data(Sync([b] {
                const auto& bookmarks = b->profile().bookmarks;
                return Json { { "bookmarks", bookmarks.Count() }, { "folders", bookmarks.FolderCount() },
                    { "separators", bookmarks.SeparatorCount() }, { "bar", BookmarkJson(bookmarks.Bar()) },
                    { "other", BookmarkJson(bookmarks.Other()) } };
            }, 60000));
        }, false });

    server.Add({ "feeds",
        "The feed reader (summit:feeds): the feeds followed (with unread counts, folders, when each was last fetched and "
        "any error) and their posts. action=posts lists posts (feed: one feed's id; unread: only unread; limit); "
        "follow (url, title, folder, interval minutes), unfollow (feed), refresh (feed, or every feed), read (feed, post, "
        "read), import (path: an OPML file), export (path).",
        Schema().Enum("action", "list (default), posts, follow, unfollow, refresh, read, import or export",
                    { "list", "posts", "follow", "unfollow", "refresh", "read", "import", "export" })
            .String("feed", "A feed's id (from list)").String("post", "A post's id (from posts)")
            .String("url", "For follow: the feed's address").String("title", "For follow: its name")
            .String("folder", "For follow: a folder").Integer("interval", "For follow: minutes between fetches (0: only when asked)")
            .Boolean("unread", "For posts: only unread ones").Boolean("read", "For read: read (default) or unread")
            .Integer("limit", "For posts: at most this many (default 50)").String("path", "For import and export: a path on this machine"),
        [b](const Json& arguments) {
            return ToolResult::Data(Sync([b, arguments] {
                auto& feeds = b->feeds();
                auto& store = feeds.store();
                const std::string action = mcp::StringArgument(arguments, "action", "list");
                const std::string feed = mcp::StringArgument(arguments, "feed", "");
                Json result = Json::object();
                if (action == "list") {
                    Json list = Json::array();
                    for (const auto& item : store.Feeds())
                        list.push_back({ { "id", item.id }, { "url", item.url }, { "title", item.title }, { "site", item.siteURL },
                            { "folder", item.folder }, { "interval", item.interval }, { "notify", item.notify },
                            { "unread", store.Unread(item.id) }, { "posts", store.Posts(item.id).size() },
                            { "lastChecked", item.lastChecked }, { "lastSuccess", item.lastSuccess }, { "nextCheck", item.nextCheck },
                            { "failures", item.failures }, { "error", item.error } });
                    result["feeds"] = list;
                } else if (action == "posts") {
                    const bool unread = mcp::BooleanArgument(arguments, "unread", false);
                    const auto limit = size_t(std::clamp<int64_t>(mcp::IntegerArgument(arguments, "limit", 50), 1, 1000));
                    summit::FeedsPageView view { feed.empty() ? (unread ? "unread" : "all") : "feed:" + feed, "" };
                    Json posts = Json::array();
                    for (const auto& [id, post] : summit::FeedsViewPosts(store, view, SIZE_MAX)) {
                        if (unread && post.read)
                            continue;
                        if (posts.size() >= limit)
                            break;
                        Json enclosures = Json::array();
                        for (const auto& enclosure : post.enclosures)
                            enclosures.push_back({ { "url", enclosure.url }, { "type", enclosure.type }, { "length", enclosure.length } });
                        posts.push_back({ { "feed", id }, { "id", post.id }, { "title", post.title }, { "link", post.link },
                            { "author", post.author }, { "published", post.published }, { "read", post.read }, { "starred", post.starred },
                            { "youtube", post.youtube }, { "enclosures", enclosures }, { "text", summit::FeedPlainText(post.content).substr(0, 600) } });
                    }
                    result["posts"] = posts;
                } else if (action == "follow") {
                    const auto id = store.Follow(mcp::StringArgument(arguments, "url", ""), mcp::StringArgument(arguments, "title", ""), "",
                        mcp::StringArgument(arguments, "folder", ""), int(mcp::IntegerArgument(arguments, "interval", 60)));
                    if (id.empty())
                        throw ToolError("follow needs an http or https url");
                    feeds.refresh(id);
                    result["id"] = id;
                } else if (action == "unfollow") {
                    if (!store.Unfollow(feed))
                        throw ToolError("no feed " + feed);
                    result["unfollowed"] = feed;
                } else if (action == "refresh") {
                    feeds.refresh(feed);
                    result["refreshing"] = feed.empty() ? "every feed" : feed;
                } else if (action == "read") {
                    result["changed"] = store.SetRead(feed, mcp::StringArgument(arguments, "post", ""), mcp::BooleanArgument(arguments, "read", true));
                } else if (action == "import" || action == "export") {
                    const auto path = mcp::StringArgument(arguments, "path", "");
                    if (path.empty())
                        throw ToolError(action + " needs a path");
                    if (action == "export") {
                        std::ofstream file(path, std::ios::binary | std::ios::trunc);
                        file << summit::ExportOPML(store.Feeds());
                        if (!file.flush())
                            throw ToolError("could not write " + path);
                        result["exported"] = store.Feeds().size();
                    } else {
                        std::ifstream file(path, std::ios::binary);
                        if (!file)
                            throw ToolError("could not read " + path);
                        std::ostringstream text;
                        text << file.rdbuf();
                        size_t added = 0;
                        const auto listed = summit::ParseOPML(text.str());
                        for (const auto& item : listed)
                            if (!store.FindURL(item.url) && !store.Follow(item.url, item.title, item.siteURL, item.folder, 60).empty())
                                ++added;
                        if (added)
                            feeds.refresh();
                        result["listed"] = listed.size();
                        result["imported"] = added;
                    }
                }
                if (action != "list" && action != "posts")
                    feeds.storeChanged(false);
                return result;
            }, 30000));
        }, false });

    server.Add({ "preferences",
        "Summit's settings as the profile keeps them (home page, search engine, session restore, appearance, "
        "site permissions, cross-site tracking prevention and its exceptions, link handlers, trusted certificates; "
        "the MCP server's port). show=true also opens the Preferences window.",
        Schema().Boolean("show", "Open the Preferences window"),
        [b](const Json& arguments) {
            const bool show = mcp::BooleanArgument(arguments, "show", false);
            return ToolResult::Data(Sync([b, show] {
                if (show && b->preferencesOpener)
                    b->preferencesOpener({});
                const auto& profile = b->profile();
                Json sites = Json::object();
                for (const auto& [permission, origins] : profile.sitePermissions)
                    for (const auto& [origin, allowed] : origins) {
                        const int64_t until = profile.SitePermissionUntil(permission, origin);
                        if (until > 0)
                            sites[permission][origin] = { { "allowed", allowed }, { "until", until } };
                        else
                            sites[permission][origin] = allowed;
                    }
                Json handlers = Json::object();
                for (const auto& [scheme, handler] : profile.protocolHandlers)
                    handlers[scheme] = handler.target;
                Json certificates = Json::array();
                for (const auto& certificate : profile.trustedCertificates)
                    certificates.push_back(certificate.host);
                return Json { { "homeURL", profile.homeURL }, { "searchEngine", profile.searchEngine }, { "restoreSession", profile.restoreSession },
                    { "interfaceStyle", profile.interfaceStyle }, { "verticalTabs", profile.verticalTabs }, { "showBookmarksBar", profile.showBookmarksBar },
                    { "bookmarks", profile.bookmarks.Count() }, { "history", profile.history.size() }, { "containersWithOwnHistory", b->historySources().size() - 1 }, { "siteZoom", profile.siteZoom },
                    { "sitePermissions", sites }, { "protocolHandlers", handlers }, { "trustedCertificates", certificates },
                    { "privacy", { { "preventCrossSiteTracking", profile.preventCrossSiteTracking },
                                     { "crossSiteCookieSites", profile.crossSiteCookieSites },
                                     { "fingerprintingProtection", profile.fingerprintingProtection },
                                     { "fingerprintingOff", profile.fingerprintingOff }, { "contentBlocking", profile.contentBlocking },
                                     { "gpc", profile.network.gpc }, { "removeTrackingParameters", profile.removeTrackingParameters },
                                     { "webrtcIPPolicy", profile.webrtcIPPolicy } } },
                    { "mcp", { { "enabled", profile.mcpEnabled }, { "port", profile.mcpPort }, { "localOnly", profile.mcpLocalOnly } } },
                    { "updates", { { "dailyCheck", profile.checkForUpdates }, { "lastCheck", profile.lastUpdateCheck } } } };
            }));
        }, false });

    server.Add({ "updates",
        "Summit's own updates (Help › Check for Updates…): the installed summit-browser package's version (or why "
        "Summit cannot be updated, for a build of one's own), the daily check and its last answer (a newer release "
        "and its page, or the error). do=check checks now as the menu does; the window that asked is told. The "
        "package manager installs a newer release (it carries the whole engine).",
        Schema().Enum("do", "status (default) or check", { "status", "check" }),
        [b](const Json& arguments) {
            const std::string what = mcp::StringArgument(arguments, "do", "status");
            if (what == "check")
                Sync([b] {
                    Window* window = FrontWindow(*b);
                    b->checkForUpdates(true, window);
                    return Json();
                });
            if (what == "check")
                for (int i = 0; i < 150; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                    if (!Sync([b] { return Json(b->updateStatus().checking); }).get<bool>())
                        break;
                }
            const std::string installed = InstalledPackageVersion();
            return ToolResult::Data(Sync([b, installed] {
                const auto& status = b->updateStatus();
                const auto& profile = b->profile();
                Json result = { { "installed", installed.empty() ? Json(nullptr) : Json(installed) },
                    { "dailyCheck", profile.checkForUpdates }, { "lastCheck", profile.lastUpdateCheck }, { "checking", status.checking } };
                if (installed.empty())
                    result["cannotUpdate"] = "not installed from a summit-browser package: its updates come from where it was built";
                if (status.checkedAt) {
                    result["lastAnswer"] = { { "at", status.checkedAt }, { "newer", status.latest.empty() ? Json(nullptr) : Json(status.latest) },
                        { "page", status.page }, { "error", status.error } };
                }
                return result;
            }));
        }, false });

    server.Add({ "clear_data",
        "Clear the profile's data as Preferences › Privacy › Clear History and Website Data does, for all time: "
        "history (with form history and favicons), site_data (cookies, storage, IndexedDB, service workers; the "
        "profile's and every container's) and cache. Waits until the engine has removed them (at most a minute).",
        Schema().StringArray("what", "history, site_data and/or cache"),
        [b](const Json& arguments) {
            Browser::ClearChoices choices;
            choices.history = choices.cookies = choices.cache = false;
            Json requested = Json::array();
            if (auto list = arguments.find("what"); list != arguments.end() && list->is_array())
                for (const auto& what : *list) {
                    const std::string kind = what.is_string() ? what.get<std::string>() : std::string();
                    if (kind == "history")
                        choices.history = true;
                    else if (kind == "site_data")
                        choices.cookies = true;
                    else if (kind == "cache")
                        choices.cache = true;
                    else
                        throw ToolError("unknown kind \"" + kind + "\" (history, site_data or cache)");
                    requested.push_back(kind);
                }
            if (requested.empty())
                return ToolResult::Data({ { "requested", requested }, { "pending", 0 } });
            const int64_t started = g_get_monotonic_time();
            OnMain([b, choices](auto reply, auto fail) {
                b->clearBrowsingData(0, choices, [reply, fail](const std::string& error) {
                    if (error.empty())
                        reply(Json());
                    else
                        fail(error);
                });
            }, 60000);
            return ToolResult::Data({ { "requested", requested }, { "pending", 0 }, { "ms", (g_get_monotonic_time() - started) / 1000 } });
        }, false });

    server.Add({ "privacy_test",
        "Runs Summit's privacy self-test (#473, summit:privacy-test) in a new tab of the front window (or a new private "
        "window) against Summit's own test server on 127.0.0.1 and localhost, and returns its verdicts: each check "
        "(Global Privacy Control, tracking parameters, referrer, third-party cookies, storage and cache partitioning, "
        "fingerprinting noise and reduced values, WebRTC addresses) is protected, exposed (the setting is on but the "
        "protection did not hold), off (the setting is off) or untested; failures lists the exposed ones. Takes about "
        "ten seconds.",
        Schema().Enum("kind", "normal (default) or private", { "normal", "private" })
            .Integer("timeout", "Seconds to wait for the run (default 60)")
            .Boolean("close", "Close the test's tab afterwards (default true; a private window stays)"),
        [b](const Json& arguments) {
            const bool privateWindow = mcp::StringArgument(arguments, "kind", "normal") == "private";
            if (privateWindow && !gPrivateAllowed)
                throw ToolError("private windows are not open to MCP clients (Preferences › Developer)");
            const auto before = summit::privacytest::Service::Shared().Current();
            const std::string opened = Sync([b, privateWindow] {
                Window* window = privateWindow ? (b->windowFactory ? b->windowFactory(true) : nullptr) : FrontWindow(*b);
                if (!window)
                    throw ToolError("there is no window for the test");
                Tab& tab = privateWindow && !window->tabs().empty() ? *window->tabs().front() : window->newTab({});
                window->go(summit::privacytest::kPage, &tab);
                if (privateWindow && window->delegate())
                    window->delegate()->presentWindow();
                return Json(privateWindow ? std::string() : TabId(*window, tab));
            }).get<std::string>();
            const auto deadline = std::chrono::steady_clock::now()
                + std::chrono::seconds(std::clamp<int64_t>(mcp::IntegerArgument(arguments, "timeout", 60), 5, 600));
            std::shared_ptr<summit::privacytest::Run> run;
            while (std::chrono::steady_clock::now() < deadline) {
                run = summit::privacytest::Service::Shared().Current();
                if (run && run != before && run->Finished())
                    break;
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
            if (!run || run == before)
                throw ToolError("the privacy test did not start (see the tab)");
            Json results = run->Results();
            if (!opened.empty())
                results["tab"] = opened;
            if (!opened.empty() && mcp::BooleanArgument(arguments, "close", true) && run->Finished()) {
                // The results page's frame removes what the test stored.
                std::this_thread::sleep_for(std::chrono::milliseconds(1500));
                try {
                    Sync([b, opened] {
                        Tab& tab = ResolveTab(*b, opened);
                        tab.window().close(tab);
                        return Json();
                    });
                } catch (const ToolError&) {
                }
            }
            return ToolResult::Data(results);
        }, false });

    server.Add({ "tor",
        "Tor windows (#556): new_circuit gives the tab's site new Tor circuits and reloads it (File › New Tor "
        "Connection for This Site). Tor's state is on summit:tor.",
        Schema().Enum("action", "What to do", { "new_circuit" }, true).String("tab", kTabArgument),
        [b](const Json& arguments) {
            const std::string id = mcp::StringArgument(arguments, "tab");
            return ToolResult::Data(Sync([b, id] {
                Tab& tab = ResolveTab(*b, id);
                if (!tab.isTor())
                    throw ToolError("tab " + TabId(tab.window(), tab) + " is not in a Tor window");
                b->newTorConnection(tab);
                return Json { { "tab", TabId(tab.window(), tab) }, { "newCircuit", true } };
            }));
        }, false });

    server.Add({ "extension_control",
        "Enables or disables an installed extension (disabling unloads it; enabling loads it again: a quick way "
        "to restart an extension's background page), as the extension list's switch.",
        Schema().String("extension", "Identifier from extensions", true).Boolean("enabled", "true loads it, false unloads it", true),
        [b](const Json& arguments) {
            const std::string id = mcp::StringArgument(arguments, "extension");
            const bool enabled = mcp::BooleanArgument(arguments, "enabled", true);
            Sync([b, id, enabled] {
                b->extensions().setEnabledByPerson(id, enabled);
                return Json();
            });
            return ToolResult::Data({ { "extension", id }, { "enabled", enabled } });
        }, false });

    server.Add({ "install_extension",
        "Installs an extension from a package (CRX, ZIP, XPI) on this computer, granting the access it asks for "
        "without the review prompt (for tests), and waits (at most a minute) until it is added: the installer's "
        "status says how it went; extensions lists it.",
        Schema().String("path", "Absolute path of the package", true).Boolean("privateWindows", "Allow it in private windows"),
        [b](const Json& arguments) {
            const std::string path = mcp::StringArgument(arguments, "path");
            const bool privateWindows = mcp::BooleanArgument(arguments, "privateWindows", false);
            if (!fs::exists(path))
                throw ToolError("no file " + path);
            Sync([b, path, privateWindows] {
                if (b->extensions().installing())
                    throw ToolError("another extension is being added");
                b->extensions().installWithoutReview(path, privateWindows);
                return Json();
            });
            bool busy = true;
            for (int i = 0; i < 300 && busy; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                busy = Sync([b] { return Json(b->extensions().installing()); }).get<bool>();
            }
            return ToolResult::Data(Sync([b, busy] {
                return Json { { "installerBusy", busy }, { "installerStatus", b->extensions().status() } };
            }));
        }, false });

    server.Add({ "set_environment",
        "Sets (or with an empty value removes) an environment variable in Summit, inherited by engine processes "
        "started afterwards: GStreamer (GST_DEBUG), Mesa, JSC options (JSC_*), WebKit's (WEBKIT_DEBUG). Then "
        "restart_process the tab and read logs.",
        Schema().String("name", "Variable name", true).String("value", "Value; empty removes it"),
        [b](const Json& arguments) {
            const std::string name = mcp::StringArgument(arguments, "name");
            const std::string value = mcp::StringArgument(arguments, "value", "");
            if (name.empty() || name.find('=') != std::string::npos)
                throw ToolError("not a variable name: " + name);
            Sync([name, value] {
                if (value.empty())
                    g_unsetenv(name.c_str());
                else
                    g_setenv(name.c_str(), value.c_str(), TRUE);
                return Json();
            });
            (void)b;
            return ToolResult::Data({ { "name", name }, { "value", value.empty() ? Json(nullptr) : Json(value) } });
        }, false });

    server.Add({ "restart_process",
        "Ends a web process (a tab's, or a pid of Summit's web processes) so the engine starts it again: its tabs "
        "show the page process as gone and reload. Picks up set_environment changes; also the way out of a hung page.",
        Schema().String("tab", "A tab, for its web process").Integer("pid", "A web process's pid (processes lists them)"),
        [b](const Json& arguments) {
            if (mcp::HasArgument(arguments, "pid")) {
                const int pid = ProcessArgument(arguments);
                for (const auto& stat : SummitProcesses())
                    if (stat.pid == pid && Role(stat) != "web")
                        throw ToolError("process " + std::to_string(pid) + " is Summit's " + Role(stat) + " process, not a web process");
                if (kill(pid, SIGKILL))
                    throw ToolError("could not end process " + std::to_string(pid));
                return ToolResult::Data({ { "ended", pid } });
            }
            const std::string id = mcp::StringArgument(arguments, "tab");
            return ToolResult::Data(Sync([b, id] {
                Tab& tab = ResolveTab(*b, id);
                if (!tab.view())
                    throw ToolError("the tab has no page");
                webkit_web_view_terminate_web_process(tab.view());
                return Json { { "tab", TabId(tab.window(), tab) }, { "ended", true } };
            }));
        }, false });

    server.Add({ "syslog",
        "The end of the system log (the journal, else /var/log/syslog or /var/log/messages): kernel and driver "
        "messages (GPU, USB, audio), crashes, the desktop's. filter: text or glob per line.",
        Schema().String("filter", "Text or glob to match").Integer("lines", "Most lines (default 200)"),
        [](const Json& arguments) {
            const std::string filter = mcp::StringArgument(arguments, "filter", "");
            const size_t lines = size_t(mcp::IntegerArgument(arguments, "lines", 200, 1, 20000));
            std::string source, text;
            if (HasProgram("journalctl")) {
                const auto output = Run({ "journalctl", "--no-pager", "-o", "short-iso", "-n", std::to_string(filter.empty() ? lines : 20000) }, 20);
                if (output.ran && output.status == 0 && !output.text.empty() && output.text.find("No journal files") == std::string::npos
                    && output.text.rfind("-- No entries --", 0) != 0) {
                    source = "journal";
                    text = output.text;
                }
            }
            for (const char* path : { "/var/log/syslog", "/var/log/messages" }) {
                if (!source.empty())
                    break;
                std::ifstream file(path, std::ios::binary);
                if (!file)
                    continue;
                file.seekg(0, std::ios::end);
                const std::streamoff size = file.tellg();
                const std::streamoff from = std::max<std::streamoff>(0, size - (8 << 20));
                file.seekg(from);
                text.assign(std::istreambuf_iterator<char>(file), {});
                source = path;
            }
            if (source.empty()) {
                const auto output = Run({ "dmesg" }, 10);
                if (output.ran && output.status == 0) {
                    source = "dmesg";
                    text = output.text;
                }
            }
            if (source.empty())
                throw ToolError("no system log could be read here (no journal, syslog file or dmesg access)");
            return ToolResult::Text("From " + source + ":\n" + mcp::Truncate(LastLines(text, filter, lines), 400000));
        }, false });

    server.Add({ "crash_reports",
        "Crash reports of Summit's processes (summit-gnome, summit-kde, WPEWebProcess, WPENetworkProcess, "
        "WPEGPUProcess): systemd-coredump's list (coredumpctl), else apport's /var/crash files, newest first; "
        "with name (a pid from the list, or a file name), the report itself with its stack.",
        Schema().String("name", "A report's pid or file name to read").Integer("max_bytes", "Most of a report returned (default 200000)"),
        [](const Json& arguments) {
            const std::string name = mcp::StringArgument(arguments, "name", "");
            const size_t limit = size_t(mcp::IntegerArgument(arguments, "max_bytes", 200000, 1000, 16 << 20));
            static const char* kNames[] = { "summit-gnome", "summit-kde", "WPEWebProcess", "WPENetworkProcess", "WPEGPUProcess" };
            if (HasProgram("coredumpctl")) {
                if (!name.empty() && name.find_first_not_of("0123456789") == std::string::npos) {
                    const auto output = Run({ "coredumpctl", "--no-pager", "info", name }, 60);
                    return ToolResult::Text(mcp::Truncate(output.text.empty() ? "no report " + name : output.text, limit));
                }
                if (name.empty()) {
                    std::string text;
                    for (const char* program : kNames) {
                        // The journal has a program's name as the kernel keeps it: 15 letters ("WPENetworkProce").
                        const auto output = Run({ "coredumpctl", "--no-pager", "-r", "list", std::string(program).substr(0, 15) }, 20);
                        if (output.ran && output.status == 0)
                            text += output.text;
                    }
                    return ToolResult::Text(text.empty() ? "No crash reports of Summit's processes (coredumpctl)." : mcp::Truncate(text, limit));
                }
            }
            std::vector<fs::directory_entry> files;
            std::error_code error;
            for (const auto& entry : fs::directory_iterator("/var/crash", error)) {
                const std::string file = entry.path().filename().string();
                for (const char* program : kNames)
                    if (file.find(program) != std::string::npos)
                        files.push_back(entry);
            }
            std::sort(files.begin(), files.end(), [](const auto& x, const auto& y) { return x.last_write_time() > y.last_write_time(); });
            if (!name.empty()) {
                for (const auto& entry : files)
                    if (entry.path().filename() == name) {
                        // apport's report, without its base64 core dump.
                        std::string text = ReadFile(entry.path().string(), 16 << 20);
                        if (auto core = text.find("\nCoreDump: base64"); core != std::string::npos) {
                            const auto next = text.find("\n", text.find("\n", core + 1) + 1);
                            text.erase(core, next == std::string::npos ? std::string::npos : next - core);
                        }
                        return ToolResult::Text(mcp::Truncate(text, limit));
                    }
                throw ToolError("no report " + name);
            }
            Json list = Json::array();
            for (const auto& entry : files)
                list.push_back({ { "name", entry.path().filename().string() }, { "bytes", entry.file_size(error) } });
            return ToolResult::Data({ { "source", HasProgram("coredumpctl") ? "coredumpctl" : "/var/crash" }, { "reports", list } });
        }, false });

    server.Add({ "stacks",
        "Stack traces of the threads of one of Summit's processes (pid, default Summit itself; processes lists the web "
        "and network processes) with gdb, when it is installed and the system lets it attach (Yama's ptrace_scope 0; "
        "Summit's own process always), and each thread's kernel state and wait channel. With threads and cpu, the "
        "way to see what a hung process is doing.",
        Schema().Integer("pid", "Process id (default this browser)").String("tab", "A tab, for its web process (when Summit has one)")
            .String("filter", "Glob on thread names (default all)").Integer("depth", "Frames per thread (default 24)")
            .Integer("max_bytes", "Most text returned (default 120000)"),
        [b](const Json& arguments) {
            int pid;
            if (mcp::HasArgument(arguments, "tab") && !mcp::HasArgument(arguments, "pid"))
                pid = TabWebProcess(*b, mcp::StringArgument(arguments, "tab"));
            else
                pid = ProcessArgument(arguments);
            const int depth = int(mcp::IntegerArgument(arguments, "depth", 24, 1, 200));
            const std::string text = Stacks(pid, depth, mcp::StringArgument(arguments, "filter", ""));
            return ToolResult::Text(mcp::Truncate(text, size_t(mcp::IntegerArgument(arguments, "max_bytes", 120000, 1000, 16 << 20))));
        }, false });

    server.Add({ "engine_report",
        "Asks one of the engine's processes about itself; it answers from a queue of its own, so it comes back while "
        "that process's main thread hangs (mainThread.responsive false then, with what other threads can read). Topics: "
        "pages (addresses, identifiers, visibility, rendering updates, frames), memory (JavaScript heap size and objects, "
        "JIT, memory cache by type, back/forward cache, fonts, memory pressure), media (every media element with its "
        "player: GStreamer's decoders, hardware or not, frames presented and dropped), graphics and compositor (GL "
        "renderer, frames rendered and their times). Actions: gc, release-memory. With no pid or tab: the engine's own "
        "view (web and network processes, their pages and whether they answer).",
        Schema().Integer("pid", "An engine process (see processes)").String("tab", "A tab, for its web process")
            .StringArray("topics", "Topics (default all)").String("action", "gc or release-memory instead of topics")
            .Integer("timeout_ms", "Time given to its main thread (default 2000)"),
        [b](const Json& arguments) {
            const int timeoutMs = int(mcp::IntegerArgument(arguments, "timeout_ms", 2000, 50, 120000));
            int pid = -1;
            if (mcp::HasArgument(arguments, "pid"))
                pid = int(mcp::IntegerArgument(arguments, "pid", 0, 1, INT32_MAX));
            else if (mcp::HasArgument(arguments, "tab"))
                pid = TabWebProcess(*b, mcp::StringArgument(arguments, "tab"));
            if (pid < 0 || pid == getpid()) {
                Json report = EngineReport();
                report["browser"] = { { "pid", getpid() } };
                const auto locked = LockedProcesses(*b);
                if (report.contains("webProcesses") && report["webProcesses"].is_array())
                    for (auto& process : report["webProcesses"])
                        if (process.is_object() && locked.contains(process.value("pid", 0))) {
                            process["pages"] = Json::array();
                            process["lockedSpace"] = true;
                        }
                return ToolResult::Data(report);
            }
            if (LockedProcesses(*b).contains(pid))
                throw ToolError("That process has a page of a locked space.");
            Json request = { { "timeoutMs", timeoutMs } };
            const std::string action = mcp::StringArgument(arguments, "action", "");
            if (!action.empty())
                request["action"] = action;
            else {
                std::string topics;
                if (arguments.contains("topics") && arguments["topics"].is_array())
                    for (const auto& topic : arguments["topics"])
                        if (topic.is_string())
                            topics += (topics.empty() ? "" : ",") + topic.get<std::string>();
                request["topics"] = topics.empty() ? "all" : topics;
            }
            Json report = ProcessReport(pid, request, action.empty() ? timeoutMs : std::max(timeoutMs, 30000));
            report["pid"] = pid;
            for (const auto& stat : SummitProcesses())
                if (stat.pid == pid)
                    report["role"] = Role(stat);
            return ToolResult::Data(report);
        }, false });

    server.Add({ "task_manager",
        "The Task Manager's rows (#640, the menu's Task Manager, Shift+Esc): each of Summit's processes with the tabs "
        "(\"WINDOW.TAB\") and other pages (extensions' background pages, workers) it serves, its CPU over sample_ms as "
        "a percentage of one core, and its resident memory; unloaded tabs last. Whether Energy Saver saves now.",
        Schema().Integer("sample_ms", "Measuring time (100-10000, default 1000)"),
        [b](const Json& arguments) {
            const int sample = int(mcp::IntegerArgument(arguments, "sample_ms", 1000, 100, 10000));
            // Shared with the main loop's steps: a step that runs after a
            // timeout writes into these, never into a gone stack frame.
            struct Snapshots {
                taskmanager::Snapshot before, after;
                bool saving = false;
            };
            auto taken = std::make_shared<Snapshots>();
            Sync([b, taken] {
                taken->before = taskmanager::Take(*b);
                return Json();
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(sample));
            const Json rows = Sync([b, taken] {
                taken->after = taskmanager::Take(*b);
                taken->saving = b->energySaving();
                return summit::energy::TaskRowsJSON(taskmanager::Rows(taken->before, taken->after));
            });
            return ToolResult::Data({ { "sampleMs", (taken->after.at - taken->before.at) / 1000 },
                { "energySaverSaving", taken->saving }, { "rows", rows } });
        } });

    server.Add({ "media",
        "The engine's media players: for a tab's web process (or every web process), each media element with its player "
        "as the engine sees it: GStreamer (or GStreamer MSE), the pipeline's decoders (factory, video or audio, hardware: "
        "VA-API, NVDEC, V4L2) and sinks, natural size, frames presented and dropped, ready and network state, buffered. "
        "What the page sees is in page_media.",
        Schema().String("tab", "A tab, for its web process (default every web process)"),
        [b](const Json& arguments) {
            std::vector<int> pids;
            if (mcp::HasArgument(arguments, "tab"))
                pids.push_back(TabWebProcess(*b, mcp::StringArgument(arguments, "tab")));
            else
                for (const auto& process : EngineReport().value("webProcesses", Json::array()))
                    if (!process.value("prewarmed", false))
                        pids.push_back(process.value("pid", 0));
            Json processes = Json::array();
            const auto locked = LockedProcesses(*b);
            for (int pid : pids) {
                if (pid <= 0)
                    continue;
                if (locked.contains(pid)) {
                    processes.push_back({ { "pid", pid }, { "lockedSpace", true } });
                    continue;
                }
                try {
                    Json report = ProcessReport(pid, { { "topics", "media" }, { "timeoutMs", 2000 } }, 2000);
                    report["pid"] = pid;
                    processes.push_back(report);
                } catch (const ToolError& error) {
                    processes.push_back({ { "pid", pid }, { "error", error.what() } });
                }
            }
            return ToolResult::Data({ { "processes", processes } });
        }, false });

    server.Add({ "profile",
        "Samples where a process's threads run for some seconds (default 3) and says where the CPU goes: functions by "
        "samples where they were running (self), functions anywhere on the sampled stacks (inclusive, with depth > 1), "
        "libraries, and each busy thread with its top functions and CPU time. pid: one of Summit's processes (default "
        "Summit itself; processes lists the web and network processes). Each tick the threads the kernel shows running "
        "are stopped for a moment and unwound with elfutils' libdw; names come from the libraries' symbols (exported ones "
        "in release builds), else library+offset; JavaScript and other JIT code shows as \"(JIT or unknown)\".",
        Schema().Integer("pid", "Process id (default this browser)").String("tab", "A tab, for its web process (when Summit has one)")
            .Number("seconds", "Sampling time (0.1-60, default 3)").Integer("interval_us", "Time between ticks (default 5000)")
            .Integer("depth", "Return addresses per sample (1-64, default 12)").String("filter", "Glob on thread names (default all)"),
        [b](const Json& arguments) {
            profiler::Options options;
            if (mcp::HasArgument(arguments, "tab") && !mcp::HasArgument(arguments, "pid"))
                options.pid = TabWebProcess(*b, mcp::StringArgument(arguments, "tab"));
            else
                options.pid = ProcessArgument(arguments);
            options.seconds = std::clamp(mcp::NumberArgument(arguments, "seconds", 3), 0.1, 60.0);
            options.intervalMicros = int(mcp::IntegerArgument(arguments, "interval_us", 5000, 100, 1000000));
            options.depth = int(mcp::IntegerArgument(arguments, "depth", 12, 1, 64));
            std::string pattern = mcp::StringArgument(arguments, "filter", "");
            if (!pattern.empty()) {
                if (pattern.find('*') == std::string::npos)
                    pattern = "*" + pattern + "*";
                for (const auto& [tid, stat] : Threads(options.pid))
                    if (mcp::Matches(pattern, stat.comm))
                        options.threads.push_back(tid);
                if (options.threads.empty())
                    throw ToolError("no thread of process " + std::to_string(options.pid) + " matches " + pattern);
            }
            Json result = profiler::Profile(options);
            if (result.contains("error"))
                throw ToolError(result["error"].get<std::string>());
            for (const auto& stat : SummitProcesses())
                if (stat.pid == options.pid)
                    result["role"] = Role(stat);
            return ToolResult::Data(result);
        }, false });
}

} // namespace summit::desktop::mcp_tools
