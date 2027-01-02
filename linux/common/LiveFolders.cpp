#include "common/LiveFolders.h"

#include "common/Browser.h"
#include "common/Feeds.h"
#include "common/SiteRequest.h"
#include "core/Address.h"
#include "core/FeedPages.h"
#include "core/OwnConnections.h"
#include "core/TabOrganizer.h"

#include <algorithm>
#include <ctime>

namespace summit::desktop {
namespace live = summit::live;

namespace {
constexpr size_t kMostBytes = 2 * 1024 * 1024;
}

// A window's sidebar came to show, or shows another space. Later: windows
// are made and changed in steps.
void Browser::liveFoldersShown()
{
    if (!fProfile.liveFolders.empty())
        g_idle_add_once([](gpointer) {
            auto& browser = Browser::shared();
            if (!browser.fQuitting && browser.fLiveFolders)
                browser.fLiveFolders->shown();
        }, nullptr);
}

LiveFolders::LiveFolders(Browser& browser)
    : fBrowser(browser)
{
    schedule();
}

LiveFolders::~LiveFolders()
{
    *fAlive = false;
    if (fTimer)
        g_source_remove(fTimer);
}

const std::vector<live::Folder>& LiveFolders::folders() const { return fBrowser.profile().liveFolders; }

std::vector<live::Folder> LiveFolders::foldersFor(const Window& window) const
{
    std::vector<live::Folder> shown;
    if (window.isPrivate() || window.isTor() || !window.webApp().empty())
        return shown;
    for (const auto& folder : folders())
        if (folder.space.empty() || folder.space == window.activeSpace().id
            // Its space is gone: it shows everywhere rather than nowhere.
            || std::none_of(fBrowser.spaces().begin(), fBrowser.spaces().end(), [&](const auto& space) { return space.id == folder.space; }))
            shown.push_back(folder);
    return shown;
}

const live::State& LiveFolders::state(const std::string& id) const
{
    static const live::State never;
    auto found = fStates.find(id);
    return found == fStates.end() ? never : found->second;
}

std::string LiveFolders::message(const live::Folder& folder) const
{
    // A feed's folder asks nobody: it shows what the Feeds page has (#1368).
    if (folder.service != live::Service::Feed && !summit::OwnConnectionAllowed("live-folders"))
        return "Live folders are off in Preferences › Privacy.";
    const auto& now = state(folder.id);
    if (now.status == live::State::Status::Never)
        return "Loading…";
    if (auto text = live::Message(folder, now); !text.empty())
        return text;
    return now.rows.empty() ? "Nothing here." : "";
}

std::string LiveFolders::name(const live::Folder& folder) const
{
    return live::FolderName(folder, &fBrowser.feeds().store());
}

std::vector<std::pair<std::string, std::string>> LiveFolders::feeds() const
{
    std::vector<std::pair<std::string, std::string>> list;
    for (const auto& feed : fBrowser.feeds().store().Feeds())
        list.emplace_back(feed.id, feed.title.empty() ? feed.url : feed.title);
    return list;
}

void LiveFolders::readFeeds(bool again)
{
    for (const auto& folder : folders())
        if (folder.service == live::Service::Feed && (again || !fStates.contains(folder.id)))
            live::ReadFeed(folder, fStates[folder.id], fBrowser.feeds().store());
}

void LiveFolders::feedsChanged()
{
    if (std::none_of(folders().begin(), folders().end(), [](const auto& folder) { return folder.service == live::Service::Feed; }))
        return;
    readFeeds(true);
    tell();
}

std::string LiveFolders::save(live::Folder folder)
{
    const bool added = folder.id.empty();
    if (added) {
        g_autofree char* id = g_uuid_string_random();
        for (const char* c = id; *c; ++c)
            if (*c != '-')
                folder.id += *c;
    }
    folder = live::Cleaned(std::move(folder));
    if (auto wrong = live::Problem(folder); !wrong.empty())
        return wrong;
    auto& all = fBrowser.profile().liveFolders;
    if (added) {
        if (all.size() >= live::kMaxFolders)
            return "There can be " + std::to_string(live::kMaxFolders) + " live folders.";
        all.push_back(folder);
    } else {
        auto found = std::find_if(all.begin(), all.end(), [&](const auto& each) { return each.id == folder.id; });
        if (found == all.end())
            return "This folder was removed.";
        // Another list: not the old rows under its name.
        if (live::RequestURL(*found) != live::RequestURL(folder) || found->service != folder.service || found->query != folder.query
            || found->space != folder.space) {
            fStates.erase(folder.id);
            fAsking.erase(folder.id);
        }
        *found = folder;
    }
    fBrowser.saveSoon();
    changed();
    return {};
}

void LiveFolders::remove(const std::string& id)
{
    if (std::erase_if(fBrowser.profile().liveFolders, [&](const auto& folder) { return folder.id == id; }))
        fBrowser.saveSoon();
    changed();
}

void LiveFolders::setCollapsed(const std::string& id, bool collapsed)
{
    for (auto& folder : fBrowser.profile().liveFolders)
        if (folder.id == id && folder.collapsed != collapsed) {
            folder.collapsed = collapsed;
            fBrowser.saveSoon();
            tell();
            shown();
        }
}

void LiveFolders::refresh(const std::string& id)
{
    for (const auto& folder : folders())
        if (folder.id == id && folder.service == live::Service::Feed)
            return fBrowser.feeds().refresh(folder.query);
        else if (folder.id == id && live::Due(state(id), true, std::time(nullptr), true))
            return ask(folder);
}

void LiveFolders::open(Window& window, const std::string& url, bool background)
{
    if (url == summit::kFeedsPage)
        return fBrowser.feeds().show(window);
    // A post opened here is read there.
    auto& store = fBrowser.feeds().store();
    bool read = false;
    for (const auto& folder : folders())
        if (folder.service == live::Service::Feed)
            for (const auto& post : store.Posts(folder.query))
                if (!post.read && summit::WebActionURL(post.link) == url)
                    read |= store.SetRead(folder.query, post.id, true);
    if (read)
        fBrowser.feeds().storeChanged(false);
    std::vector<summit::LoadedTab> tabs;
    for (const auto& each : fBrowser.windows())
        if (!each->isPrivate() && each->webApp().empty())
            for (const auto& tab : each->tabs())
                if (!tab->unrecorded())
                    tabs.push_back({ static_cast<int64_t>(tab->id()), tab->url(), tab->container(), each.get() == &window, tab->lastUsed() });
    const uint32_t container = window.spaceContainer();
    const auto id = summit::FindOpenTab(tabs, url, container, summit::SwitchToOpen::Everywhere);
    if (id && !background)
        for (const auto& each : fBrowser.windows())
            if (auto* tab = each->find(static_cast<uint64_t>(id))) {
                if (const auto* group = each->group(tab->group()); group && group->collapsed)
                    each->updateGroup(group->id, std::nullopt, std::nullopt, false);
                each->select(*tab);
                if (each.get() != &window && each->delegate())
                    each->delegate()->presentWindow();
                return;
            }
    window.newTab(url, !background, nullptr, 0, container);
}

bool LiveFolders::visible(const live::Folder& folder) const
{
    const auto& profile = fBrowser.profile();
    if (folder.collapsed || !profile.verticalTabs || profile.verticalTabsCollapsed)
        return false;
    for (const auto& window : fBrowser.windows()) {
        if (window->covered() || !window->chromeShown().side)
            continue;
        const auto shown = foldersFor(*window);
        if (std::any_of(shown.begin(), shown.end(), [&](const auto& each) { return each.id == folder.id; }))
            return true;
    }
    return false;
}

void LiveFolders::shown()
{
    readFeeds(false);
    if (!summit::OwnConnectionAllowed("live-folders"))
        return;
    const auto now = std::time(nullptr);
    // A copy: ask() may be answered while the list changes.
    for (const auto& folder : std::vector<live::Folder>(folders()))
        if (folder.service != live::Service::Feed && live::Due(state(folder.id), visible(folder), now))
            ask(folder);
}

void LiveFolders::changed()
{
    auto gone = [this](const auto& each) {
        return std::none_of(folders().begin(), folders().end(), [&](const auto& folder) { return folder.id == each.first; });
    };
    std::erase_if(fStates, gone);
    std::erase_if(fAsking, gone);
    readFeeds(false);
    schedule();
    tell();
    shown();
}

// The timer runs only while there are folders that ask a site.
void LiveFolders::schedule()
{
    const bool none = std::all_of(folders().begin(), folders().end(), [](const auto& folder) { return folder.service == live::Service::Feed; });
    if (none == !fTimer)
        return;
    if (fTimer) {
        g_source_remove(std::exchange(fTimer, 0));
        return;
    }
    fTimer = g_timeout_add_seconds(30, +[](gpointer self) -> gboolean {
        static_cast<LiveFolders*>(self)->shown();
        return G_SOURCE_CONTINUE;
    }, this);
}

void LiveFolders::tell()
{
    for (const auto& window : fBrowser.windows())
        if (window->delegate())
            window->delegate()->liveFoldersChanged();
}

void LiveFolders::ask(const live::Folder& folder)
{
    if (fAsking.contains(folder.id) || !summit::OwnConnectionAllowed("live-folders"))
        return;
    uint32_t container = 0;
    for (const auto& space : fBrowser.spaces())
        if (!folder.space.empty() && space.id == folder.space)
            container = space.container;
    SiteQuestion question;
    question.url = live::RequestURL(folder);
    question.accept = "application/json";
    if (const char* agent = webkit_settings_get_user_agent(fBrowser.settings()))
        question.userAgent = agent;
    question.cookies = fBrowser.session(false, false, container);
    question.most = kMostBytes;
    question.seconds = 30;
    const auto request = fNextRequest++;
    fAsking[folder.id] = request;
    AskSite(question, [this, alive = std::weak_ptr<bool>(fAlive), folder, request](SiteAnswer answer) {
        if (const auto still = alive.lock(); !still || !*still)
            return;
        // Removed or changed since.
        auto asked = fAsking.find(folder.id);
        if (asked == fAsking.end() || asked->second != request)
            return;
        fAsking.erase(asked);
        auto& state = fStates[folder.id];
        const auto now = std::time(nullptr);
        if (answer.status)
            live::Read(folder, state, answer.status, answer.body, now);
        else
            live::Failed(state, now);
        tell();
    });
}

} // namespace summit::desktop
