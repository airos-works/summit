// Feeds (#335): the address field's feed button, the preview of a feed before
// it is followed (summit:feed?url=) and the summit:feeds page. Fetching and
// keeping feeds is FeedService's (FeedService.h, core/Feeds.h).
#if SUMMIT_MODERN_WEBKIT
#include "BrowserWindow.h"
#include "Chrome.h"
#include "FeedService.h"
#include "FileWork.h"
#include "LossAlert.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "FaviconCache.h"
#include "core/Address.h"
#include "core/FeedPages.h"
#include <Alert.h>
#include <Entry.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <MenuItem.h>
#include <Path.h>
#include <StringView.h>
#include <WebKit/WebKitEmbedding.h>
#include <nlohmann/json.hpp>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <mutex>
#include <sstream>

namespace summit {
namespace {
using json = nlohmann::json;
constexpr uint64 kFeedProbeQuery = 0x66656564'00000001ULL;
// The answer of the alert that asks before a feed is unfollowed: "which"
// (1: Unfollow), "id".
constexpr uint32 kUnfollowAnswer = 'fdun';
constexpr size_t kMaxFeedListBytes = 8 * 1024 * 1024;

// What the pages' links must carry: random, made once per run.
const std::string& FeedsSecret()
{
    static std::once_flag once;
    static std::string secret;
    std::call_once(once, [] {
        uint8 bytes[16];
        std::ifstream random("/dev/urandom", std::ios::binary);
        if (!random.read(reinterpret_cast<char*>(bytes), sizeof bytes))
            for (auto& byte : bytes) byte = uint8(std::rand() ^ system_time());
        for (uint8 byte : bytes) {
            secret += "0123456789abcdef"[byte >> 4];
            secret += "0123456789abcdef"[byte & 15];
        }
    });
    return secret;
}

// The feeds a page lists (<link rel=alternate>), and whether the page is an
// XML document: the engine shows those as a tree, which keeps nothing of the
// source to tell a feed by, so the window fetches it to see.
const char* kFeedProbeScript = R"((() => {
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
  return {feeds, xml: /xml/.test(type) && !/xhtml/.test(type)};
})())";

std::filesystem::path PreviewPath(const std::filesystem::path& pages, const std::string& feedURL)
{
    return pages / ("feed-" + FeedID(feedURL) + ".html");
}
bool WriteText(const std::filesystem::path& path, const std::string& text)
{
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.flush()) { std::remove(temporary.c_str()); return false; }
    }
    return std::rename(temporary.c_str(), path.c_str()) == 0;
}
std::vector<std::string> Folders(const FeedStore& store)
{
    std::set<std::string> folders;
    for (const auto& feed : store.Feeds()) if (!feed.folder.empty()) folders.insert(feed.folder);
    return {folders.begin(), folders.end()};
}
std::string Host(const std::string& url)
{
    auto start = url.find("://");
    if (start == std::string::npos) return url;
    start += 3;
    return url.substr(start, url.find_first_of("/?#", start) - start);
}
}

FeedService& BrowserWindow::Feeds() const { return FeedService::For(fShared->Path().parent_path()); }

void BrowserWindow::ProbeFeeds(Tab& tab)
{
    if (tab.url == kFeedsPage && fFeedsNew && !tab.loading && tab.loadOutcome == "succeeded"
        && fFeedsNewShown != tab.loadGeneration) {
        fFeedsNewShown = tab.loadGeneration;
        tab.view->EvaluateJavaScript("window.summitFeedsNew && window.summitFeedsNew(0)", BMessenger(), 0);
    }
    if (fClosingWindow || tab.closeQueued || tab.closeRequested || tab.closeApproved || tab.loading || tab.processExited
        || !tab.loadError.empty() || tab.readerActive || tab.loadOutcome != "succeeded" || !tab.loadGeneration
        || !(tab.url.starts_with("https://") || tab.url.starts_with("http://"))) return;
    // No feeds in a Tor window: following one, or previewing a feed
    // document, fetches it over the profile's network.
    if (fTor) return;
    auto& probed = fFeedLinks[tab.id];
    if (probed.first == tab.loadGeneration) return;
    probed = {tab.loadGeneration, {}};
    if (tab.id == fSelected) RefreshFeedButton();
    tab.view->EvaluateJavaScriptIsolated(kFeedProbeScript, BMessenger(this), kFeedProbeQuery, tab.loadGeneration);
}

bool BrowserWindow::FeedProbeResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kFeedProbeQuery) return false;
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return true;
    auto* tab = FindTab(view);
    if (!tab || message.GetUInt64("generation", 0) != tab->loadGeneration || message.HasString("error")) return true;
    const auto result = json::parse(message.GetString("result", ""), nullptr, false);
    if (!result.is_object()) return true;
    std::vector<FeedLink> links;
    if (result.contains("feeds") && result["feeds"].is_array())
        for (const auto& feed : result["feeds"])
            if (feed.is_object() && feed.value("url", "").starts_with("http"))
                links.push_back({feed.value("url", ""), feed.value("title", "")});
    fFeedLinks[tab->id] = {tab->loadGeneration, links};
    // A feed document opens as its preview, once: Show the feed file and
    // Back show it as it is.
    // The preview fetches the document again over the profile's network and
    // writes a file: never for a page of a private window or a container
    // with its own proxy.
    if (result.value("xml", false) && AppNetworkMatches(*tab) && fFeedRawShown[tab->id].insert(tab->url).second) {
        fFeedDocuments[tab->url] = tab->id;
        Feeds().Preview(tab->url, BMessenger(this));
    }
    if (tab->id == fSelected) RefreshFeedButton();
    return true;
}

void BrowserWindow::RefreshFeedButton()
{
    if (!fAddress) return;
    auto* tab = ActiveTab();
    const std::vector<FeedLink>* links = nullptr;
    if (tab && !tab->loading && !tab->processExited && tab->loadError.empty() && !tab->readerActive)
        if (auto found = fFeedLinks.find(tab->id); found != fFeedLinks.end() && found->second.first == tab->loadGeneration)
            links = &found->second.second;
    if (!links || links->empty()) {
        SetFeedButton(false, {});
        return;
    }
    bool followed = false;
    const auto store = Feeds().Store();
    for (const auto& link : *links) followed |= store->FindURL(link.url).has_value();
    SetFeedButton(true, followed ? "You follow this site's feed" : links->size() == 1 ? "Follow this site's feed"
        : "This site has " + std::to_string(links->size()) + " feeds");
}

void BrowserWindow::OpenFeedPreview(Tab& tab, const std::string& feedURL)
{
    if (!PrepareTabNavigation(tab)) return;
    fFeedNavigations[tab.id] = FeedPreviewAddress(feedURL);
    tab.view->LoadURL(LoadableURL(FeedPreviewAddress(feedURL)).c_str());
}

std::string BrowserWindow::FeedPreviewFile(const std::string& feedURL)
{
    // Fetched each time it is opened; until the first answer the page says
    // it is fetching (and looks again every second).
    auto& preview = fFeedPreviews[feedURL];
    preview.url = feedURL;
    if (!preview.loading) {
        preview.loading = true;
        Feeds().Preview(feedURL, BMessenger(this));
    }
    WriteFeedPreview(feedURL);
    return FileURL(PreviewPath(fShared->PagesDirectory(), feedURL).string());
}

std::string BrowserWindow::FeedPreviewForFile(const std::string& fileURL) const
{
    if (fileURL.find("/Pages/feed-") == std::string::npos) return {};
    for (const auto& [url, preview] : fFeedPreviews) {
        const auto file = FileURL(PreviewPath(fShared->PagesDirectory(), url).string());
        if (fileURL == file || (file.starts_with("file:///") && fileURL == "file:" + file.substr(7))) return FeedPreviewAddress(url);
    }
    return {};
}

bool BrowserWindow::WriteFeedPreview(const std::string& feedURL)
{
    auto preview = fFeedPreviews[feedURL];
    const auto store = Feeds().Store();
    if (auto followed = store->FindURL(feedURL)) preview.followed = followed->id;
    // Loading only until the first answer.
    preview.loading = !preview.feed && preview.error.empty();
    const auto path = PreviewPath(fShared->PagesDirectory(), feedURL);
    const auto html = RenderFeedPreview(preview, Folders(*store), FeedsSecret());
    std::ifstream current(path, std::ios::binary);
    std::ostringstream text;
    text << current.rdbuf();
    if (text.str() == html) return false;
    if (!WriteText(path, html)) fStatus->SetText("Could not write the feed's preview.");
    return true;
}

std::string BrowserWindow::FeedsPageHTML()
{
    fFeedsNew = false;
    return RenderFeedsPage(*Feeds().Store(), fFeedsView, FeedsSecret(), [this](const std::string& site) {
        return fFavicons->DataURL(site);
    });
}

void BrowserWindow::ReloadFeedPages(bool posts)
{
    for (auto& tab : fTabs) {
        if (auto going = fFeedNavigations.find(tab.id); going != fFeedNavigations.end()) {
            // (A navigation that failed only keeps the page from being
            // brought up to date here.)
            if (going->second != tab.url) continue;
            fFeedNavigations.erase(going);
        }
        if (tab.url == kFeedsPage) {
            if (tab.id != fSelected) tab.pageRevision = 0;
            // The open page keeps what is being read; it offers the new posts
            // (when it has loaded, ProbeFeeds).
            else if (posts) {
                fFeedsNew = true;
                fFeedsNewShown = 0;
                ProbeFeeds(tab);
            } else RefreshInternalPage(tab, true);
        } else if (auto feed = FeedPreviewTarget(tab.url); !feed.empty() && fFeedPreviews.contains(feed)) {
            if (WriteFeedPreview(feed)) tab.view->Reload();
        }
    }
}

void BrowserWindow::FeedsCommand(const BMessage& message)
{
    switch (message.what) {
    case kShowFeeds: ShowInternalPage(kFeedsPage); break;
    case kFeedButton: {
        auto* tab = ActiveTab();
        auto found = tab ? fFeedLinks.find(tab->id) : fFeedLinks.end();
        if (!tab || found == fFeedLinks.end() || found->second.second.empty()) break;
        const auto& links = found->second.second;
        if (links.size() == 1) {
            OpenFeedPreview(*tab, links.front().url);
            break;
        }
        const BRect frame = FeedButtonFrame();
        if (!frame.IsValid()) break;
        auto* menu = new CancellableMenu("feeds", fMenusCancelled);
        auto* heading = new BMenuItem("Feeds of This Page", nullptr);
        heading->SetEnabled(false);
        menu->AddItem(heading);
        menu->AddSeparatorItem();
        const auto store = Feeds().Store();
        for (const auto& link : links) {
            auto* command = new BMessage(kFeedMenuCommand);
            command->AddString("url", link.url.c_str());
            std::string label = link.title.empty() ? link.url : link.title;
            if (label.size() > 80) label = label.substr(0, 77) + "…";
            auto* item = new BMenuItem(label.c_str(), command);
            item->SetMarked(store->FindURL(link.url).has_value());
            item->SetTarget(this);
            menu->AddItem(item);
        }
        menu->SetAsyncAutoDestruct(true);
        menu->Go(frame.LeftBottom() + BPoint(0, 2), true, false, frame, true);
        break;
    }
    case kFeedMenuCommand: {
        const std::string url = message.GetString("url", "");
        if (auto* tab = ActiveTab(); tab && (url.starts_with("https://") || url.starts_with("http://"))) OpenFeedPreview(*tab, url);
        break;
    }
    case FeedService::kPreviewFetched: {
        const std::string url = message.GetString("url", "");
        if (auto document = fFeedDocuments.find(url); document != fFeedDocuments.end()) {
            // An XML page: its preview when it is a feed.
            const auto tabID = document->second;
            fFeedDocuments.erase(document);
            const void* data = nullptr;
            ssize_t size = 0;
            if (!message.GetString("error", "")[0] && message.FindData("body", B_RAW_TYPE, &data, &size) == B_OK && size > 0) {
                const std::string base = message.GetString("final_url", "");
                auto feed = ParseFeed(std::string_view(static_cast<const char*>(data), size), base.empty() ? url : base);
                Tab* tab = nullptr;
                for (auto& candidate : fTabs) if (candidate.id == tabID) tab = &candidate;
                if (feed && tab && tab->url == url && !tab->loading) {
                    auto& preview = fFeedPreviews[url];
                    preview.url = url;
                    preview.feed = std::move(feed);
                    preview.error.clear();
                    OpenFeedPreview(*tab, url);
                }
            }
            break;
        }
        auto found = fFeedPreviews.find(url);
        if (found == fFeedPreviews.end()) break;
        auto& preview = found->second;
        preview.loading = false;
        // A page that said it was fetching loads the answer itself.
        bool wasLoading = !preview.feed && preview.error.empty();
        const void* data = nullptr;
        ssize_t size = 0;
        std::string body;
        if (message.FindData("body", B_RAW_TYPE, &data, &size) == B_OK && size > 0) body.assign(static_cast<const char*>(data), size);
        preview.error = message.GetString("error", "");
        if (preview.error.empty()) {
            std::string base = message.GetString("final_url", "");
            preview.feed = ParseFeed(body, base.empty() ? url : base);
            if (!preview.feed) preview.error = "The address does not give a feed.";
        } else preview.feed.reset();
        const bool changed = WriteFeedPreview(url);
        const auto address = FeedPreviewAddress(url);
        if (changed && !wasLoading)
            for (auto& tab : fTabs)
                if (tab.url == address && !tab.loading) tab.view->Reload();
        break;
    }
    case kUnfollowAnswer: {
        const std::string id = message.GetString("id", "");
        if (message.GetInt32("which", 0) != 1 || !Feeds().Store()->Unfollow(id)) break;
        if (fFeedsView.view == "feed:" + id) fFeedsView = {};
        Feeds().Changed(false);
        fStatus->SetText("Stopped following the feed.");
        break;
    }
    case FeedService::kFeedsChanged:
        ReloadFeedPages(message.GetBool("posts", false));
        RefreshFeedButton();
        break;
    case kFeedsImportChosen: {
        entry_ref ref;
        if (message.FindRef("refs", &ref) != B_OK) break;
        BPath path(&ref);
        fStatus->SetText((std::string("Reading ") + ref.name + "…").c_str());
        WorkOnFile(BMessenger(this), [path = std::string(path.Path())] {
            BMessage read(kFeedsFileRead);
            std::ifstream file(path, std::ios::binary);
            std::string text(kMaxFeedListBytes, 0);
            file.read(text.data(), text.size());
            if (file.bad() || (!file.gcount() && !file.eof())) read.AddString("error", std::strerror(errno ? errno : B_IO_ERROR));
            else read.AddData("text", B_RAW_TYPE, text.data(), file.gcount());
            return read;
        });
        break;
    }
    case kFeedsFileRead: {
        if (auto* tab = ActiveTab()) ShowTabStatus(*tab); // no longer "Reading…"
        if (const char* error = message.GetString("error", nullptr)) {
            ShowError(std::string("Could not read the file: ") + error);
            break;
        }
        const void* text = nullptr;
        ssize_t size = 0;
        message.FindData("text", B_RAW_TYPE, &text, &size);
        const auto feeds = ParseOPML(std::string(static_cast<const char*>(text), text ? size : 0));
        if (feeds.empty()) {
            ShowError("The file lists no feeds Summit can follow.");
            break;
        }
        const auto store = Feeds().Store();
        size_t added = 0;
        for (const auto& feed : feeds) {
            if (store->FindURL(feed.url)) continue;
            if (!store->Follow(feed.url, feed.title, feed.siteURL, feed.folder, 60).empty()) ++added;
        }
        fStatus->SetText(("Imported " + std::to_string(added) + (added == 1 ? " feed" : " feeds")
            + (added < feeds.size() ? " (" + std::to_string(feeds.size() - added) + " followed already)" : std::string())).c_str());
        Feeds().Refresh();
        Feeds().Changed(false);
        break;
    }
    case kFeedsExportChosen: {
        entry_ref directory;
        const char* name = nullptr;
        if (message.FindRef("directory", &directory) != B_OK || message.FindString("name", &name) != B_OK || !name) break;
        BPath path(&directory);
        if (path.InitCheck() != B_OK || path.Append(name) != B_OK) break;
        const auto feeds = Feeds().Store()->Feeds();
        fStatus->SetText((std::string("Exporting the feeds to ") + name + "…").c_str());
        WorkOnFile(BMessenger(this), [text = ExportOPML(feeds), count = feeds.size(), path = std::string(path.Path()), name = std::string(name)] {
            const auto error = WriteWholeFile(path, text);
            BMessage done(kFileWorkDone);
            if (!error.empty()) done.AddString("error", ("Could not export the feeds: " + error).c_str());
            else done.AddString("text", ("Exported " + std::to_string(count) + (count == 1 ? " feed to " : " feeds to ") + name).c_str());
            return done;
        });
        break;
    }
    }
}

bool BrowserWindow::FeedsPageRequest(Tab& tab, const std::string& source, const std::string& url)
{
    const std::string scheme = std::string(kFeedsPageScheme) + ":";
    if (url.size() < scheme.size() || strncasecmp(url.c_str(), scheme.c_str(), scheme.size()) != 0) return false;
    // Only the pages' own links, which carry this run's secret.
    const auto link = ParseFeedsPageLink(url);
    const auto from = StoredURL(BString(source.c_str()));
    const bool feedsPage = from == kFeedsPage && tab.url == kFeedsPage;
    const auto previewed = FeedPreviewTarget(from);
    if (!link || link->token != FeedsSecret() || (!feedsPage && (previewed.empty() || tab.url != from))) return true;
    const auto store = Feeds().Store();
    const auto& action = link->action;
    const auto id = link->Field("id");
    if (action == "view") {
        FeedsPageView view {link->Field("view"), link->Field("q")};
        if (view.view != "search") view.query.clear();
        else if (view.query.empty()) view.view = "unread";
        fFeedsView = view;
        if (feedsPage) RefreshInternalPage(tab, true);
        else if (PrepareTabNavigation(tab)) {
            fFeedNavigations[tab.id] = kFeedsPage;
            tab.view->LoadURL(LoadableURL(kFeedsPage).c_str());
        }
    } else if (action == "read" || action == "unread") {
        store->SetRead(link->Field("feed"), link->Field("post"), action == "read");
    } else if (action == "star" || action == "unstar") {
        store->SetStarred(link->Field("feed"), link->Field("post"), action == "star");
    } else if (action == "read-all") {
        const FeedsPageView view {link->Field("view"), link->Field("q")};
        if (view.view.starts_with("feed:")) store->MarkAllRead(view.view.substr(5));
        else if (view.view == "all" || view.view == "unread") store->MarkAllRead("");
        else
            for (const auto& [feed, post] : FeedsViewPosts(*store, view, SIZE_MAX))
                if (!post.read) store->SetRead(feed, post.id, true);
        RefreshInternalPage(tab, true);
    } else if (action == "refresh") {
        Feeds().Refresh(id);
        fStatus->SetText(id.empty() ? "Fetching every feed…" : "Fetching the feed…");
    } else if (action == "follow") {
        const auto feedURL = link->Field("url");
        if (feedURL != previewed) return true;
        int interval = 60;
        try { interval = std::stoi(link->Field("interval")); } catch (...) {}
        const auto followed = store->Follow(feedURL, link->Field("title"), link->Field("site"), link->Field("folder"), interval);
        if (followed.empty()) {
            ShowError("Summit could not follow this feed.");
            return true;
        }
        const bool notify = link->Field("notify") == "1";
        store->Update(followed, [&](FeedSubscription& feed) { feed.notify = notify; });
        // Its posts as the preview read them; fetched again soon all the
        // same, for the conditional request's validators.
        if (auto preview = fFeedPreviews.find(feedURL); preview != fFeedPreviews.end() && preview->second.feed)
            store->Merge(followed, *preview->second.feed, std::time(nullptr));
        Feeds().Refresh(followed);
        Feeds().Changed(false);
        fStatus->SetText(("Following " + (link->Field("title").empty() ? Host(feedURL) : link->Field("title"))).c_str());
        fFeedsView = {"feed:" + followed, ""};
        if (PrepareTabNavigation(tab)) {
            fFeedNavigations[tab.id] = kFeedsPage;
            tab.view->LoadURL(LoadableURL(kFeedsPage).c_str());
        }
    } else if (action == "unfollow") {
        const auto feed = store->Find(id);
        if (!feed) return true;
        const auto posts = store->Posts(id).size();
        auto* alert = LossAlert("Unfollow", ("Stop following “" + feed->title + "”?\n\nIts " + std::to_string(posts)
            + (posts == 1 ? " post is" : " posts are") + " removed from Summit, starred ones too.").c_str(),
            "Unfollow");
        auto* answer = new BMessage(kUnfollowAnswer);
        answer->AddString("id", id.c_str());
        alert->Go(new BInvoker(answer, this));
    } else if (action == "settings") {
        int interval = -1;
        try { interval = std::stoi(link->Field("interval")); } catch (...) {}
        const auto title = link->Field("title"), folder = link->Field("folder");
        const bool notify = link->Field("notify") == "1";
        store->Update(id, [&](FeedSubscription& feed) {
            if (!title.empty()) feed.title = title.substr(0, 300);
            feed.folder = folder.substr(0, 200);
            feed.notify = notify;
            if (interval >= 0 && interval != feed.interval) {
                feed.interval = std::min(interval, 7 * 24 * 60);
                feed.nextCheck = interval ? feed.lastChecked + int64_t(interval) * 60 : 0;
            }
        });
        Feeds().Changed(false);
        fStatus->SetText("Saved the feed's settings.");
    } else if (action == "save") {
        for (const auto& post : store->Posts(link->Field("feed")))
            if (post.id == link->Field("post") && !post.link.empty()) {
                AddToReadingList(post.link, post.title, nullptr);
                break;
            }
    } else if (action == "import") {
        if (!fFeedsImportPanel) {
            BMessenger target(this);
            fFeedsImportPanel = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target, nullptr, B_FILE_NODE, false,
                new BMessage(kFeedsImportChosen));
            fFeedsImportPanel->Window()->SetTitle("Summit: Import Feeds (OPML)");
        }
        fFeedsImportPanel->Show();
    } else if (action == "export") {
        if (!fFeedsExportPanel) {
            BMessenger target(this);
            fFeedsExportPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, new BMessage(kFeedsExportChosen));
            fFeedsExportPanel->Window()->SetTitle("Summit: Export Feeds (OPML)");
            BPath home;
            // The name before the folder: the panel looks at it then to enable Save.
            fFeedsExportPanel->SetSaveText("feeds.opml");
            if (find_directory(B_USER_DIRECTORY, &home) == B_OK) fFeedsExportPanel->SetPanelDirectory(home.Path());
        }
        fFeedsExportPanel->SetSaveText("feeds.opml");
        fFeedsExportPanel->Show();
    } else if (action == "raw") {
        const auto feedURL = link->Field("url");
        if (feedURL != previewed || !PrepareTabNavigation(tab)) return true;
        fFeedRawShown[tab.id].insert(feedURL);
        tab.view->LoadURL(feedURL.c_str());
    }
    return true;
}
}
#endif
