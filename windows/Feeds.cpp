#include "OwnPages.h"
#include "DeviceTabs.h"
#include "FileDialogs.h"
#include "MainThread.h"
#include "Menu.h"
#include "Script.h"
#include "core/LogText.h"
#include "core/NetworkSettings.h"
#include "core/OwnConnections.h"
#include "core/OwnRequest.h"
#include "core/Tor.h"
#include "LiveFolders.h"
#include <WebKit/WKPage.h>
#include <ctime>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>

namespace summit::win {
namespace {
using json = nlohmann::json;
constexpr size_t kMostBytes = 8 * 1024 * 1024, kTogether = 4;
// How long the answer for a preview is used again: its page loads again while
// it waits, and once more when the answer is there.
constexpr ULONGLONG kPreviewKept = 30'000;
// A name has the address in it, two digits a byte, up to this length.
constexpr size_t kInName = 100;

// The feeds a page lists, and whether it is an XML document: the engine shows
// one as a tree, which does not tell a feed.
constexpr char kProbe[] = R"JS((() => {
  const kinds = ['application/rss+xml', 'application/atom+xml', 'application/feed+json', 'application/rdf+xml', 'application/json'];
  const feeds = [];
  for (const link of document.querySelectorAll('link[rel~="alternate" i][href]')) {
    const type = (link.getAttribute('type') || '').toLowerCase().trim();
    if (!kinds.includes(type) || type == 'application/json' && !/feed/i.test(link.getAttribute('href'))) continue;
    let url;
    try { url = new URL(link.getAttribute('href'), document.baseURI).href; } catch (error) { continue; }
    if (!/^https?:/.test(url) || feeds.some(feed => feed.url == url)) continue;
    feeds.push({url, title: (link.getAttribute('title') || '').trim().slice(0, 200)});
    if (feeds.length >= 12) break;
  }
  const type = document.contentType || '';
  return JSON.stringify({feeds, xml: /xml/.test(type) && !/xhtml/.test(type)});
})())JS";

bool web(const std::string& url) { return url.starts_with("https://") || url.starts_with("http://"); }

std::string headerOf(CURL* easy, const char* name, size_t limit)
{
    curl_header* header = nullptr;
    return curl_easy_header(easy, name, 0, CURLH_HEADER, -1, &header) == CURLHE_OK ? std::string(header->value).substr(0, limit) : std::string();
}

int number(const std::string& text, int otherwise)
{
    try {
        return std::stoi(text);
    } catch (const std::exception&) {
        return otherwise;
    }
}

Window* windowWithID(Application& app, int64_t id)
{
    for (auto& window : app.windows) if (window->id == id && !window->closing) return window.get();
    return nullptr;
}
}

Feeds::Feeds(Application& app)
    : fApp(app), fStore(FeedStore::Open(app.path.parent_path() / L"Feeds")), fToken(BookmarkPageToken(tor::NewSecret()))
{
    // The first time soon after the start, then every minute for what is due.
    fTimer = SetTimer(nullptr, 0, 15'000, [](HWND, UINT, UINT_PTR id, DWORD) {
        auto* app = Application::shared;
        if (!app || !app->feeds || app->feeds->fTimer != id) return;
        SetTimer(nullptr, id, 60'000, nullptr);
        app->feeds->tick(false);
    });
}

Feeds::~Feeds() { KillTimer(nullptr, fTimer); }

// ---- Fetching ----

Feeds::Response Feeds::get(const std::string& url, const std::string& etag, const std::string& lastModified)
{
    Response response;
    if (!OwnConnectionAllowed("feeds")) {
        response.error = OwnConnectionOffText("feeds");
        return response;
    }
    network::OwnRequest request(url);
    auto* easy = request.Handle();
    if (!easy) {
        response.error = "Could not start the request.";
        return response;
    }
    auto* list = curl_slist_append(nullptr, "Accept: application/rss+xml, application/atom+xml, application/feed+json, application/xml;q=0.9, text/xml;q=0.9, */*;q=0.5");
    const auto conditional = [&](const char* name, const std::string& value) {
        if (!value.empty() && value.find_first_of("\r\n") == value.npos) list = curl_slist_append(list, (name + value).c_str());
    };
    conditional("If-None-Match: ", etag);
    conditional("If-Modified-Since: ", lastModified);
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(list, curl_slist_free_all);
    request.Protocols("http,https", network::RedirectProtocols(url), 5);
    request.TimeLimit(std::chrono::seconds(45));
    request.Body(+[](char* data, size_t size, size_t count, void* context) -> size_t {
        auto& body = *static_cast<std::string*>(context);
        if (body.size() + size * count > kMostBytes) return 0;
        body.append(data, size * count);
        return size * count;
    }, &response.body);
    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 15L);
    const auto result = request.Perform();
    response.status = request.Status();
    response.url = request.URL();
    response.etag = headerOf(easy, "ETag", 500);
    response.lastModified = headerOf(easy, "Last-Modified", 100);
    auto control = headerOf(easy, "Cache-Control", 500);
    std::ranges::transform(control, control.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (const auto at = control.find("max-age="); at != control.npos) response.maxAge = std::clamp(std::atoi(control.c_str() + at + 8), 0, 86400);
    if (result == CURLE_WRITE_ERROR) response.error = "The feed is larger than 8 MB.";
    else if (result == CURLE_UNSUPPORTED_PROTOCOL) response.error = "The server sent this feed on to an address that is not https.";
    else if (result != CURLE_OK) response.error = request.Error();
    else if (response.status >= 400) response.error = "The server answered " + std::to_string(response.status) + ".";
    return response;
}

void Feeds::fetch(const std::string& url, const std::string& etag, const std::string& lastModified, std::function<void(Feeds&, Response&)> done)
{
    std::thread([=, done = std::move(done)] {
        onMain([response = get(url, etag, lastModified), done]() mutable {
            if (auto* app = Application::shared; app && app->feeds) done(*app->feeds, response);
        });
    }).detach();
}

void Feeds::tick(bool now, const std::string& only)
{
    // While only Tor windows are open nothing goes out by itself.
    if (!now && (ScheduledConnectionsWait() || !OwnConnectionAllowed("feeds"))) return;
    auto feeds = now ? fStore->Feeds() : fStore->Due(std::time(nullptr));
    if (!only.empty()) std::erase_if(feeds, [&](const auto& feed) { return feed.id != only; });
    std::ranges::sort(feeds, {}, &FeedSubscription::nextCheck);
    for (const auto& feed : feeds) {
        if (!now && fFetching.size() >= kTogether) break;
        if (!fFetching.insert(feed.id).second) continue;
        fetch(feed.url, feed.etag, feed.lastModified, [id = feed.id](Feeds& feeds, Response& response) { feeds.fetched(id, response); });
    }
}

void Feeds::fetched(const std::string& id, Response& response)
{
    fFetching.erase(id);
    const auto feed = fStore->Find(id);
    if (!feed) return;
    const int64_t now = std::time(nullptr);
    std::vector<FeedPost> added;
    auto problem = response.error;
    if (problem.empty() && response.status != 304) {
        if (auto read = ParseFeed(response.body, response.url.empty() ? feed->url : response.url)) added = fStore->Merge(id, std::move(*read), now);
        else problem = "The address does not give a feed.";
    }
    fStore->Update(id, [&](FeedSubscription& one) {
        one.lastChecked = now;
        one.error = problem;
        if (problem.empty()) {
            one.lastSuccess = now;
            one.failures = 0;
            if (response.status != 304) {
                one.etag = response.etag;
                one.lastModified = response.lastModified;
            }
            one.maxAge = response.maxAge;
        } else ++one.failures;
        one.nextCheck = NextFeedCheck(one, problem.empty(), now);
    });
    // Not of the first time: those are the posts there were.
    if (!added.empty() && feed->lastSuccess && feed->notify) {
        const auto text = added.size() == 1 ? added.front().title : std::to_string(added.size()) + " new posts, the newest: " + added.front().title;
        showNotification(wide(DisplayText(feed->title, 60)).c_str(), wide(DisplayText(text, 200)), [] {
            auto* app = Application::shared;
            if (!app) return;
            Window* window = nullptr;
            for (auto& one : app->windows) if (!one->privateMode && !one->compact && !one->closing) window = one.get();
            if (!window) window = app->open(false);
            if (!window) return;
            BookmarkPages::show(*window, kFeedsPage);
            if (IsIconic(window->hwnd)) ShowWindow(window->hwnd, SW_RESTORE);
            SetForegroundWindow(window->hwnd);
        });
    }
    changed(!added.empty());
}

// ---- The pages ----

bool Feeds::is(const std::string& url) const { return url == kFeedsPage || !FeedPreviewTarget(url).empty(); }

std::string Feeds::name(const std::string& url) const
{
    const auto feed = FeedPreviewTarget(url);
    if (feed.empty()) return "feeds.html";
    if (feed.size() > kInName) {
        const auto name = "feed-of-" + FeedID(feed) + ".html";
        fNames[name] = url;
        return name;
    }
    std::string name = "feed-";
    for (unsigned char c : feed) {
        char digits[3];
        std::snprintf(digits, sizeof digits, "%02x", c);
        name += digits;
    }
    return name + ".html";
}

std::string Feeds::address(std::string_view name) const
{
    if (name == "feeds.html") return kFeedsPage;
    if (!name.starts_with("feed-") || !name.ends_with(".html")) return {};
    if (name.starts_with("feed-of-")) {
        // One of an earlier run, of which only the name is left.
        const auto known = fNames.find(std::string(name));
        return known == fNames.end() ? kFeedsPage : known->second;
    }
    name.remove_prefix(5);
    name.remove_suffix(5);
    std::string feed;
    for (size_t at = 0; at + 1 < name.size(); at += 2) {
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        const int high = digit(name[at]), low = digit(name[at + 1]);
        if (high < 0 || low < 0) return kFeedsPage;
        feed += char(high * 16 + low);
    }
    return web(feed) ? FeedPreviewAddress(feed) : kFeedsPage;
}

std::string Feeds::render(const std::string& url)
{
    const auto feed = FeedPreviewTarget(url);
    if (feed.empty()) return RenderFeedsPage(*fStore, fView, fToken);
    auto& known = fPreviews[feed];
    known.preview.url = feed;
    if (!known.fetching && (!known.fetched || GetTickCount64() - known.fetched > kPreviewKept)) {
        known.fetching = true;
        fetch(feed, {}, {}, [feed](Feeds& feeds, Response& response) { feeds.previewed(feed, response); });
    }
    auto preview = known.preview;
    if (const auto followed = fStore->FindURL(feed)) preview.followed = followed->id;
    preview.loading = !preview.feed && preview.error.empty();
    std::set<std::string> folders;
    for (const auto& one : fStore->Feeds()) if (!one.folder.empty()) folders.insert(one.folder);
    return RenderFeedPreview(preview, { folders.begin(), folders.end() }, fToken);
}

void Feeds::previewed(const std::string& url, Response& response)
{
    const auto known = fPreviews.find(url);
    if (known == fPreviews.end()) return;
    auto& [preview, fetching, fetched] = known->second;
    fetching = false;
    fetched = GetTickCount64();
    preview.error = response.error;
    preview.feed.reset();
    if (preview.error.empty()) {
        preview.feed = ParseFeed(response.body, response.url.empty() ? url : response.url);
        if (!preview.feed) preview.error = "The address does not give a feed.";
    }
    fApp.bookmarkPages->reload(FeedPreviewAddress(url));
}

void Feeds::changed(bool posts)
{
    if (fApp.live) fApp.live->tell();
    for (auto& window : fApp.windows)
        for (auto& tab : window->tabs) {
            if (!tab->page || tab->loading) continue;
            const auto url = tab->arrivedURL();
            // The page that is read keeps its place and offers the new posts.
            if (url == kFeedsPage && posts) WKPageEvaluateJavaScriptInMainFrame(tab->page, wkString(L"window.summitFeedsNew && window.summitFeedsNew(0)").get(), nullptr, nullptr);
            else if (is(url)) WKPageReload(tab->page);
            else if (window->tab() == tab.get() && !links(*tab).empty()) window->layout(), window->invalidate();
        }
}

void Feeds::preview(Tab& tab, const std::string& feed) { tab.navigate(FeedPreviewAddress(feed)); }

// ---- The button ----

void Feeds::loaded(Tab& tab)
{
    fListed.erase(tab.id);
    // Not for private windows: their feeds would be fetched outside of them.
    if (!tab.page || tab.failed || tab.readerActive || tab.unrecorded() || !web(tab.record.url)) return;
    askWorld(tab, L"summit-feeds", kProbe, [url = tab.record.url](Tab& tab, std::optional<std::string> text) {
        auto& all = *tab.window.app.feeds;
        const auto answer = json::parse(text.value_or(""), nullptr, false);
        if (!answer.is_object() || tab.loading || tab.record.url != url) return;
        std::vector<Link> links;
        if (const auto feeds = answer.find("feeds"); feeds != answer.end() && feeds->is_array())
            for (const auto& feed : *feeds) {
                if (!feed.is_object() || !feed.contains("url") || !feed["url"].is_string() || links.size() >= 12) continue;
                Link link { feed["url"], feed.contains("title") && feed["title"].is_string() ? feed["title"].get<std::string>() : std::string() };
                if (web(link.url)) links.push_back(std::move(link));
            }
        if (!links.empty()) {
            all.fListed[tab.id] = { url, std::move(links) };
            tab.window.layout();
            tab.window.invalidate();
        }
        // A feed opens as its preview, once: Show the feed file and Back show it as it is.
        if (answer.contains("xml") && answer["xml"] == true && all.fShownRaw[tab.id].insert(url).second)
            fetch(url, {}, {}, [id = tab.id, url](Feeds& all, Response& response) {
                auto feed = response.error.empty() ? ParseFeed(response.body, response.url.empty() ? url : response.url) : std::nullopt;
                auto* tab = tabWithID(id);
                if (!feed || !tab || tab->loading || tab->record.url != url) return;
                all.fPreviews[url] = { { .url = url, .feed = std::move(feed) }, false, GetTickCount64() };
                all.preview(*tab, url);
            });
    });
}

void Feeds::removed(int64_t tab)
{
    fListed.erase(tab);
    fShownRaw.erase(tab);
}

std::vector<Feeds::Link> Feeds::links(const Tab& tab) const
{
    const auto found = fListed.find(tab.id);
    if (found == fListed.end() || tab.loading || tab.failed || tab.readerActive || tab.record.url != found->second.first) return {};
    return found->second.second;
}

bool Feeds::follows(const Tab& tab) const
{
    return std::ranges::any_of(links(tab), [&](const Link& link) { return fStore->FindURL(link.url).has_value(); });
}

std::wstring Feeds::button(const Tab& tab) const
{
    const auto count = links(tab).size();
    return !count ? L"" : follows(tab) ? L"You follow this site’s feed" : count == 1 ? L"Follow this site’s feed" : L"This site has " + std::to_wstring(count) + L" feeds";
}

void Feeds::press(Window& window, RECT button)
{
    auto* tab = window.tab();
    const auto all = tab ? links(*tab) : std::vector<Link>();
    if (all.empty()) return;
    if (all.size() == 1) return preview(*tab, all.front().url);
    PopupMenu menu;
    for (const auto& link : all)
        menu.add(PopupMenu::plain(wide(DisplayText(link.title.empty() ? link.url : link.title, 100))), [this, id = tab->id, url = link.url] {
            if (auto* tab = tabWithID(id)) preview(*tab, url);
        }, true, fStore->FindURL(link.url).has_value());
    POINT point { button.left, button.bottom };
    ClientToScreen(window.hwnd, &point);
    menu.show(window.hwnd, point);
}

// ---- What the pages ask for ----

void Feeds::act(Tab& tab, const std::string& text)
{
    auto& window = tab.window;
    const auto link = ParseFeedsPageLink(text);
    if (!link || link->token != fToken) return;
    const auto shown = FeedPreviewTarget(tab.arrivedURL()); // empty: the Feeds page
    const auto& action = link->action;
    const auto field = [&](const char* name) { return link->Field(name); };
    const auto id = field("id");
    if (action == "view") {
        fView = { field("view"), field("q") };
        if (fView.view != "search") fView.query.clear();
        else if (fView.query.empty()) fView.view = "unread";
        if (shown.empty()) WKPageReload(tab.page);
        else tab.navigate(kFeedsPage);
    } else if (action == "read" || action == "unread") fStore->SetRead(field("feed"), field("post"), action == "read");
    else if (action == "star" || action == "unstar") fStore->SetStarred(field("feed"), field("post"), action == "star");
    else if (action == "read-all") {
        const FeedsPageView view { field("view"), field("q") };
        if (view.view.starts_with("feed:")) fStore->MarkAllRead(view.view.substr(5));
        else if (view.view == "all" || view.view == "unread") fStore->MarkAllRead("");
        else
            for (const auto& [feed, post] : FeedsViewPosts(*fStore, view, SIZE_MAX))
                if (!post.read) fStore->SetRead(feed, post.id, true);
        WKPageReload(tab.page);
    } else if (action == "refresh") {
        tick(true, id);
        window.showToast(id.empty() ? L"Fetching every feed…" : L"Fetching the feed…");
    } else if (action == "follow") {
        if (shown.empty() || field("url") != shown || window.privateMode || !fApp.writable) return;
        const auto followed = fStore->Follow(shown, field("title"), field("site"), field("folder"), number(field("interval"), 60));
        if (followed.empty()) return window.showToast(L"Summit could not follow this feed.");
        fStore->Update(followed, [&](FeedSubscription& feed) { feed.notify = field("notify") == "1"; });
        // The posts of the preview; asked for again for what the server says of them.
        if (const auto known = fPreviews.find(shown); known != fPreviews.end() && known->second.preview.feed) fStore->Merge(followed, *known->second.preview.feed, std::time(nullptr));
        tick(true, followed);
        window.showToast(L"Following " + wide(DisplayText(field("title").empty() ? shown : field("title"), 100)));
        fView = { "feed:" + followed, "" };
        tab.navigate(kFeedsPage);
    } else if (action == "unfollow") unfollow(window, id);
    else if (action == "settings") {
        const int interval = number(field("interval"), -1);
        fStore->Update(id, [&](FeedSubscription& feed) {
            if (const auto title = field("title"); !title.empty()) feed.title = title.substr(0, 300);
            feed.folder = field("folder").substr(0, 200);
            feed.notify = field("notify") == "1";
            if (interval < 0 || interval == feed.interval) return;
            feed.interval = std::min(interval, 7 * 24 * 60);
            feed.nextCheck = interval ? feed.lastChecked + int64_t(interval) * 60 : 0;
        });
        changed(false);
        window.showToast(L"The feed’s settings are saved.");
    } else if (action == "save") {
        for (const auto& post : fStore->Posts(field("feed")))
            if (post.id == field("post") && !post.link.empty()) return fApp.readingList->add(window, post.link, post.title);
    } else if (action == "import") import(window);
    else if (action == "export") write(window);
    else if (action == "raw" && !shown.empty() && field("url") == shown) {
        fShownRaw[tab.id].insert(shown);
        tab.navigate(shown);
    }
}

void Feeds::unfollow(Window& window, const std::string& id)
{
    const auto feed = fStore->Find(id);
    if (!feed) return;
    const auto posts = fStore->Posts(id).size();
    if (!askQuestion(window.hwnd, L"Stop following “" + wide(DisplayText(feed->title, 100)) + L"”?",
            L"Its " + std::to_wstring(posts) + (posts == 1 ? L" post is" : L" posts are") + L" removed from Summit, starred ones too.", L"Unfollow")) return;
    if (!fStore->Unfollow(id)) return;
    if (fView.view == "feed:" + id) fView = {};
    changed(false);
}

void Feeds::import(Window& window)
{
    std::wstring name(32768, 0);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = window.hwnd;
    panel.lpstrFilter = L"Lists of feeds\0*.opml;*.xml\0All files\0*.*\0";
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrTitle = L"Import feeds (OPML)";
    panel.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST;
    const auto id = window.id;
    const auto files = chooseFiles(panel, Choose::Open, window.privateMode);
    if (files.empty()) return;
    std::ifstream file(files.front(), std::ios::binary);
    std::ostringstream content;
    content << file.rdbuf();
    const auto feeds = ParseOPML(content.str());
    size_t added = 0;
    for (const auto& feed : feeds)
        added += !fStore->FindURL(feed.url) && !fStore->Follow(feed.url, feed.title, feed.siteURL, feed.folder, 60).empty();
    if (added) {
        tick(true);
        changed(false);
    }
    // The dialog ran the message loop.
    if (auto* window = windowWithID(fApp, id))
        window->showToast(feeds.empty() ? L"The file lists no feeds that Summit can follow." : std::to_wstring(added) + (added == 1 ? L" feed" : L" feeds") + L" imported"
            + (added < feeds.size() ? L", " + std::to_wstring(feeds.size() - added) + L" followed already" : L""));
}

void Feeds::write(Window& window)
{
    std::wstring name = L"feeds.opml";
    name.resize(32768);
    OPENFILENAMEW panel { sizeof(panel) };
    panel.hwndOwner = window.hwnd;
    panel.lpstrFilter = L"List of feeds\0*.opml\0";
    panel.lpstrFile = name.data();
    panel.nMaxFile = DWORD(name.size());
    panel.lpstrDefExt = L"opml";
    panel.lpstrTitle = L"Export feeds (OPML)";
    panel.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;
    const auto id = window.id;
    const auto files = chooseFiles(panel, Choose::Save, window.privateMode);
    if (files.empty()) return;
    const auto feeds = fStore->Feeds();
    std::ofstream file(files.front(), std::ios::binary | std::ios::trunc);
    file << ExportOPML(feeds);
    file.close();
    if (auto* window = windowWithID(fApp, id))
        window->showToast(file ? std::to_wstring(feeds.size()) + (feeds.size() == 1 ? L" feed" : L" feeds") + L" exported to " + files.front().filename().wstring() : L"The feeds could not be saved there.");
}
}
