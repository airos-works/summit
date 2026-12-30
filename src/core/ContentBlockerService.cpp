#include "EnergySaver.h"
#include "LogText.h"
#include "core/ContentBlockerService.h"
#include "NetworkSettings.h"
#include "OwnConnections.h"
#include "core/DamagedFile.h"
#include "core/ListsManifest.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <sstream>

using nlohmann::json;

namespace summit {
namespace {
using contentblocker::Category;
using contentblocker::FilterList;
using contentblocker::Group;
using contentblocker::Level;

// A list's own "! Expires:" is honoured, within these bounds; a list that
// does not say is checked every 4 days, as EasyList asks.
constexpr int64_t kDefaultExpiry = 4 * 86400;
constexpr int64_t kShortestExpiry = 4 * 3600;
constexpr int64_t kLongestExpiry = 14 * 86400;
// Differential updates are tried no more often than this.
constexpr int64_t kShortestDiffExpiry = 3600;
// The first download waits until the windows of the start have loaded; a
// conversion at the start (a new version of Summit, lists changed while it
// was not running) waits a little too, unless nothing is in use.
constexpr int64_t kFirstCheckDelay = 10 * 60;
constexpr int64_t kStartRebuildDelay = 15;
// When a new profile compares its prepared lists with their hashes.
constexpr int64_t kPreparedCheckDelay = 6;
constexpr int64_t kRetryInterval = 60 * 60;
// Compiling the lists takes seconds on a fast computer, longer on a board.
constexpr auto kEngineTimeout = std::chrono::minutes(15);

// The groups, in the order the engine applies them (ContentBlocker.h).
struct GroupSpec {
    Group group;
    // Generic hiding by rule alone: lists whose point it is.
    bool genericHiding;
};
// Lists' names are used in turn with and without this after the group's name,
// so that a new one never replaces the one in use before it is complete
// (#1000). Not at the end: the engine goes by "-hiding" and "-aggressive".
constexpr const char* kAlternate = "-b";
// Not a group of lists: see CompileOwnFirst().
constexpr const char* kOwnFirst = "summit-own";
constexpr GroupSpec kGroups[] = {
    { Group::Main, false },
    { Group::Cname, false },
    { Group::CookieNotices, true },
    { Group::Annoyances, true },
};

int64_t Now() { return int64_t(std::time(nullptr)); }

// Assigning an empty string keeps the memory with the GNU C++ library.
void Free(std::string& text) { std::string().swap(text); }

bool ReadFile(const std::filesystem::path& path, std::string& text)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = std::move(buffer).str();
    return bool(in) || in.eof();
}

bool WriteFile(const std::filesystem::path& path, std::string_view text)
{
    const auto temporary = path.string() + ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(text.data(), std::streamsize(text.size()));
        out.close();
        if (!out) return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}

// Rules in a list's text, as Preferences shows them: lines that are not
// comments or blank.
size_t CountRules(std::string_view text)
{
    size_t rules = 0;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (line.empty() || line.front() == '!' || line.front() == '[' || line.front() == '\r') continue;
        if (line.front() == '#' && line.find("##") != 0 && line.find("#@#") != 0) continue;
        ++rules;
    }
    return rules;
}

int64_t Expiry(int64_t expires)
{
    return std::clamp<int64_t>(expires ? expires : kDefaultExpiry, kShortestExpiry, kLongestExpiry);
}

// "https://example.com/lists/x.txt" -> "example.com".
std::string HostOf(const std::string& url)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return url;
    const size_t start = scheme + 3, end = url.find_first_of("/?#:", start);
    return url.substr(start, end == std::string::npos ? std::string::npos : end - start);
}
}

ContentBlockerService& ContentBlockerService::Shared()
{
    // Never destroyed: the updater thread may run until the process ends.
    static auto* service = new ContentBlockerService;
    return *service;
}

void ContentBlockerService::SetPlatform(std::unique_ptr<ContentBlockerPlatform> platform)
{
    std::lock_guard lock(fMutex);
    if (!fPlatform) fPlatform = std::move(platform);
}

std::string ContentBlockerService::BuiltInText(const std::string& name)
{
    // The platform is set once, before anything uses it, and never replaced.
    auto* platform = Shared().fPlatform.get();
    return platform ? platform->BuiltInText(name) : std::string();
}

void ContentBlockerService::Start(const std::filesystem::path& directory, Level level)
{
    std::unique_lock lock(fMutex);
    if (fStarted || !fPlatform || !fPlatform->Supported()) return;
    // SUMMIT_CONTENT_BLOCKER=0: none at all (for comparisons).
    if (const char* setting = std::getenv("SUMMIT_CONTENT_BLOCKER"); setting && !std::strcmp(setting, "0")) return;
    fStarted = true;
    fDirectory = directory;
    fLevel = level;
    std::error_code code;
    fNewProfile = !std::filesystem::exists(fDirectory / "settings.json", code);
    std::filesystem::create_directories(fDirectory / "Lists", code);
    std::filesystem::create_directories(Store(), code);
    LoadSettings();
    fListsReady = false;
    lock.unlock();
    fThread = std::thread([this] { Run(); });
}

std::filesystem::path ContentBlockerService::Store() const
{
    return fDirectory / fPlatform->StoreName();
}

void ContentBlockerService::Stop()
{
    {
        std::lock_guard lock(fMutex);
        if (!fStarted) return;
        fStopping = true;
        fListsReady = true;
    }
    fWake.notify_all();
    if (fThread.joinable()) fThread.join();
}

void ContentBlockerService::SetLevel(Level level)
{
    if (fLevel.exchange(level) == level) return;
    {
        // Standard and Aggressive use the same lists (the engine chooses per
        // page): only Off and back changes what is in use.
        std::lock_guard lock(fMutex);
        fListsChanged = true;
    }
    fWake.notify_all();
}

void ContentBlockerService::SetPrivateSessions(bool open)
{
    if (!open) {
        // Visit anyway in a private window lasts as long as its session.
        WindowsClosed(BrowsingKind::Private);
        WindowsClosed(BrowsingKind::Tor);
    }
    if (fPrivateSessions.exchange(open) == open || fLevel.load() != Level::Off) return;
    {
        // At Off: the lists come into use or go.
        std::lock_guard lock(fMutex);
        fListsChanged = true;
    }
    fWake.notify_all();
}

bool ContentBlockerService::ListsWanted() const
{
    return fLevel.load() != Level::Off || fPrivateSessions.load();
}

void ContentBlockerService::UpdateNow(const std::string& name)
{
    {
        std::lock_guard lock(fMutex);
        fUpdateRequested = true;
        if (name.empty()) fUpdateAll = true;
        else fUpdateOnly.insert(name);
    }
    fWake.notify_all();
}

void ContentBlockerService::SetSitesOff(const std::set<std::string>& sites)
{
    std::lock_guard lock(fMutex);
    fSitesOff = sites;
}

std::set<std::string> ContentBlockerService::SitesOff() const
{
    std::lock_guard lock(fMutex);
    return fSitesOff;
}

std::vector<FilterList> ContentBlockerService::EnabledLists() const
{
    // Called with fMutex held.
    std::vector<FilterList> lists;
    for (const auto& list : contentblocker::Catalogue()) {
        // Web fonts (#639): only while the user blocks some.
        if (list.name == contentblocker::kFontsList) {
            if (FontsBlocked()) lists.push_back(list);
            continue;
        }
        auto choice = fChoices.find(list.name);
        if (choice != fChoices.end() ? choice->second : list.defaultOn) lists.push_back(list);
    }
    for (const auto& custom : fCustom) {
        if (!custom.enabled) continue;
        FilterList list;
        list.name = custom.name;
        list.title = custom.title;
        if (!custom.file) list.urls = { custom.url };
        list.category = Category::Custom;
        lists.push_back(std::move(list));
    }
    return lists;
}

std::vector<FilterList> ContentBlockerService::UsedLists() const
{
    std::vector<FilterList> lists = EnabledLists();
    std::erase_if(lists, [&](const auto& list) { return fLeftOut.count(list.name) > 0; });
    return lists;
}

uint64_t ContentBlockerService::LargestText(const std::string& prefix) const
{
    const uint64_t device = fPlatform->LargestListText();
    const auto learnt = fTextLimits.find(prefix);
    if (learnt == fTextLimits.end()) return device;
    return device ? std::min(device, learnt->second) : learnt->second;
}

std::vector<ContentBlockerService::ListState> ContentBlockerService::Lists() const
{
    std::lock_guard lock(fMutex);
    std::vector<ListState> states;
    auto fill = [&](ListState& state) {
        const std::string& name = state.list.name;
        if (auto info = fInfo.find(name); info != fInfo.end()) {
            state.version = info->second.version;
            state.homepage = info->second.homepage;
        }
        if (state.homepage.empty()) state.homepage = state.list.homepage;
        if (auto source = fSources.find(name); source != fSources.end()) {
            state.updated = source->second.updated;
            state.error = source->second.error;
        }
        std::error_code code;
        const bool downloaded = std::filesystem::exists(fDirectory / "Lists" / (name + ".txt"), code);
        state.source = state.list.generated ? "built-in" : downloaded ? (state.list.urls.empty() ? "file" : "downloaded")
            : state.list.bundled ? "built-in" : "none";
        if (auto left = fLeftOut.find(name); left != fLeftOut.end() && state.enabled)
            state.leftOut = left->second == LeftOut::Device ? "Not in use: this device does not have the memory for all the lists. Turn off lists you do not need."
                : "Not in use: all the lists together could not be prepared. Turn off lists you do not need, or turn this one off and on to try again.";
        else if (auto rules = fListRules.find(name); rules != fListRules.end() && state.enabled) state.rules = rules->second;
    };
    for (const auto& list : contentblocker::Catalogue()) {
        // Web fonts are chosen in Preferences and the shield panel (#639).
        if (list.name == contentblocker::kFontsList) continue;
        ListState state;
        state.list = list;
        auto choice = fChoices.find(list.name);
        state.enabled = choice != fChoices.end() ? choice->second : list.defaultOn;
        fill(state);
        states.push_back(std::move(state));
    }
    for (const auto& custom : fCustom) {
        ListState state;
        state.list.name = custom.name;
        state.list.title = custom.title;
        if (!custom.file) state.list.urls = { custom.url };
        state.list.category = Category::Custom;
        state.list.licence = "As its publisher states";
        state.enabled = custom.enabled;
        fill(state);
        states.push_back(std::move(state));
    }
    return states;
}

void ContentBlockerService::TryAgain(const std::string& name)
{
    const auto left = fLeftOut.find(name);
    if (left == fLeftOut.end()) return;
    if (left->second == LeftOut::Attempt) fTextLimits.clear();
    fLeftOut.erase(left);
}

void ContentBlockerService::SetListEnabled(const std::string& name, bool enabled)
{
    {
        std::lock_guard lock(fMutex);
        bool changed = false;
        if (enabled) TryAgain(name);
        if (const FilterList* list = contentblocker::FindList(name)) {
            const bool was = fChoices.count(name) ? fChoices[name] : list->defaultOn;
            if (enabled == list->defaultOn)
                fChoices.erase(name);
            else
                fChoices[name] = enabled;
            changed = was != enabled;
        } else {
            for (auto& custom : fCustom) {
                if (custom.name == name && custom.enabled != enabled) {
                    custom.enabled = enabled;
                    changed = true;
                }
            }
        }
        if (!changed) return;
        SaveSettings();
        fListsChanged = true;
    }
    fWake.notify_all();
}

std::string ContentBlockerService::AddList(const std::string& url, std::string& error)
{
    std::string address = url;
    while (!address.empty() && std::isspace(static_cast<unsigned char>(address.back()))) address.pop_back();
    while (!address.empty() && std::isspace(static_cast<unsigned char>(address.front()))) address.erase(0, 1);
    if (address.rfind("https://", 0) != 0 && address.rfind("http://", 0) != 0) {
        error = "The address must start with https:// (or http://).";
        return { };
    }
    if (address.size() > 2048 || HostOf(address).empty()) {
        error = "That is not an address Summit can download.";
        return { };
    }
    const std::string name = contentblocker::CustomListName(address);
    {
        std::lock_guard lock(fMutex);
        for (const auto& list : contentblocker::Catalogue()) {
            if (std::find(list.urls.begin(), list.urls.end(), address) != list.urls.end()) {
                error = list.title + " is in the catalogue: turn it on there.";
                return { };
            }
        }
        for (const auto& custom : fCustom) {
            if (custom.name == name) {
                error = "This list is already added.";
                return { };
            }
        }
        fCustom.push_back({ name, HostOf(address), address, true, false });
        SaveSettings();
        // Downloaded now; converted when it arrives.
        fUpdateRequested = true;
        fUpdateOnly.insert(name);
    }
    fWake.notify_all();
    return name;
}

std::string ContentBlockerService::AddListFile(const std::filesystem::path& file, std::string& error)
{
    std::string text;
    if (!ReadFile(file, text)) {
        error = "Summit could not read the file.";
        return { };
    }
    if (!contentblocker::LooksLikeFilterList(text, true)) {
        error = "The file is not a filter list or hosts file.";
        return { };
    }
    const std::string name = contentblocker::CustomListName("file://" + file.string());
    {
        std::lock_guard lock(fMutex);
        if (!WriteFile(fDirectory / "Lists" / (name + ".txt"), text)) {
            error = "Summit could not keep a copy of the file.";
            return { };
        }
        const auto info = contentblocker::ParseListInfo(text);
        auto found = std::find_if(fCustom.begin(), fCustom.end(), [&](const Custom& custom) { return custom.name == name; });
        if (found == fCustom.end())
            fCustom.push_back({ name, info.title.empty() ? file.filename().string() : info.title, file.string(), true, true });
        else
            found->enabled = true;
        fInfo[name] = info;
        fSources[name].updated = Now();
        SaveSettings();
        fListsChanged = true;
    }
    fWake.notify_all();
    return name;
}

void ContentBlockerService::RemoveList(const std::string& name)
{
    {
        std::lock_guard lock(fMutex);
        auto found = std::find_if(fCustom.begin(), fCustom.end(), [&](const Custom& custom) { return custom.name == name; });
        if (found == fCustom.end()) return;
        fCustom.erase(found);
        fSources.erase(name);
        fInfo.erase(name);
        fListRules.erase(name);
        std::error_code code;
        std::filesystem::remove(fDirectory / "Lists" / (name + ".txt"), code);
        SaveSettings();
        fListsChanged = true;
    }
    fWake.notify_all();
}

std::string ContentBlockerService::MyFilters() const
{
    std::lock_guard lock(fMutex);
    std::string text;
    ReadFile(fDirectory / "my-filters.txt", text);
    return text;
}

void ContentBlockerService::SetMyFilters(const std::string& text)
{
    {
        std::lock_guard lock(fMutex);
        std::string old;
        ReadFile(fDirectory / "my-filters.txt", old);
        if (old == text) return;
        WriteFile(fDirectory / "my-filters.txt", text);
        fListsChanged = true;
    }
    fWake.notify_all();
}

bool ContentBlockerService::AddMyFilter(const std::string& rule)
{
    {
        std::lock_guard lock(fMutex);
        const auto path = fDirectory / "my-filters.txt";
        std::string text;
        std::error_code error;
        if (!ReadFile(path, text) && (std::filesystem::exists(path, error) || error))
            return false;
        if (!text.empty() && text.back() != '\n') text += '\n';
        text += rule + "\n";
        if (!WriteFile(path, text)) return false;
        fListsChanged = true;
    }
    fWake.notify_all();
    return true;
}

const contentblocker::Resources& ContentBlockerService::Resources()
{
    std::call_once(fResourcesOnce, [this] {
        const auto scriptlets = BuiltInText("scriptlets"), redirects = BuiltInText("redirects");
        const auto procedural = BuiltInText("procedural"), generic = BuiltInText("generic");
        fResourcesKey = contentblocker::ConversionKey({ scriptlets, redirects, procedural, generic });
        fResources = std::make_unique<contentblocker::Resources>(contentblocker::ParseResources(scriptlets, redirects, procedural, generic));
    });
    return *fResources;
}

std::vector<std::pair<size_t, std::string>> ContentBlockerService::Problems(const std::string& text)
{
    auto& service = Shared();
    contentblocker::Options options = contentblocker::OptionsForLevel(Level::Standard);
    options.resources = &service.Resources();
    std::vector<std::pair<size_t, std::string>> problems;
    size_t number = 0;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        ++number;
        const std::string reason = contentblocker::WhyNotApplied(std::string_view(text).substr(at, end - at), options);
        if (!reason.empty()) problems.emplace_back(number, reason);
        at = end + 1;
    }
    return problems;
}

bool ContentBlockerService::SwitchOn(const std::string& name) const
{
    std::lock_guard lock(fMutex);
    const auto lists = contentblocker::ListsForSwitch(name);
    if (lists.empty()) return false;
    for (const auto* list : lists) {
        auto choice = fChoices.find(list->name);
        if (!(choice != fChoices.end() ? choice->second : list->defaultOn)) return false;
    }
    return true;
}

void ContentBlockerService::SetSwitch(const std::string& name, bool on)
{
    for (const auto* list : contentblocker::ListsForSwitch(name)) SetListEnabled(list->name, on);
}

std::vector<std::string> ContentBlockerService::EmbedSites() const
{
    std::lock_guard lock(fMutex);
    return { fEmbedSites.begin(), fEmbedSites.end() };
}

bool ContentBlockerService::EmbedsAllowed(const std::string& site) const
{
    std::lock_guard lock(fMutex);
    return fEmbedSites.contains(site);
}

bool ContentBlockerService::FontsBlocked() const
{
    // Called with fMutex held.
    if (fWebFonts != "allow") return true;
    return std::any_of(fFontSites.begin(), fFontSites.end(), [](const auto& entry) { return entry.second != "allow"; });
}

void ContentBlockerService::SetWebFonts(const std::string& global, const std::map<std::string, std::string>& sites)
{
    {
        std::lock_guard lock(fMutex);
        const std::string value = global == "third-party" ? global : "allow";
        if (fWebFonts == value && fFontSites == sites) return;
        fWebFonts = value;
        fFontSites = sites;
        // Before Start: the first conversion uses them.
        if (!fStarted) return;
        fListsChanged = true;
    }
    fWake.notify_all();
}

void ContentBlockerService::SetEmbedsAllowed(const std::string& site, bool allowed)
{
    if (site.empty() || site.size() > 253 || site.find_first_of("|,$#/ \n") != std::string::npos) return;
    {
        std::lock_guard lock(fMutex);
        // "Always Ask" forgets this session's single frames too.
        const size_t frames = allowed ? 0 : std::erase_if(fEmbedFrames, [&](const auto& frame) { return frame.first == site; });
        const bool changed = allowed ? fEmbedSites.insert(site).second : fEmbedSites.erase(site) > 0;
        if (!changed && !frames) return;
        if (changed) SaveSettings();
        ++fEmbedChanges;
        fListsChanged = true;
    }
    fWake.notify_all();
}

bool ContentBlockerService::AllowEmbedFrame(const std::string& site, const std::string& address)
{
    if (site.empty() || site.size() > 253 || site.find_first_of("|,$#/ \n") != std::string::npos
        || !contentblocker::EmbedAddressUsable(address))
        return false;
    {
        std::lock_guard lock(fMutex);
        if (fEmbedFrames.size() >= 1000) fEmbedFrames.clear();
        if (!fEmbedFrames.emplace(site, address).second) return true;
        ++fEmbedChanges;
        fListsChanged = true;
    }
    fWake.notify_all();
    return true;
}

bool ContentBlockerService::WaitForEmbedRules(std::chrono::milliseconds timeout)
{
    std::unique_lock lock(fMutex);
    const uint64_t wanted = fEmbedChanges;
    return fWake.wait_for(lock, timeout, [&] { return fStopping || fEmbedApplied >= wanted; }) && !fStopping;
}

std::vector<FilterList> ContentBlockerService::RegionalOffer() const
{
    std::lock_guard lock(fMutex);
    std::vector<FilterList> offer;
    if (fRegionalAnswered) return offer;
    const auto languages = fPlatform ? fPlatform->Languages() : std::vector<std::string>();
    if (languages.empty()) return offer;
    for (const auto* list : contentblocker::RegionalListsFor(languages.front())) {
        auto choice = fChoices.find(list->name);
        if (!(choice != fChoices.end() && choice->second)) offer.push_back(*list);
    }
    return offer;
}

void ContentBlockerService::AnswerRegionalOffer(bool accept)
{
    const auto offer = RegionalOffer();
    {
        std::lock_guard lock(fMutex);
        fRegionalAnswered = true;
        SaveSettings();
    }
    if (accept)
        for (const auto& list : offer) SetListEnabled(list.name, true);
}

ContentBlockerService::PageBlock ContentBlockerService::PageBlockedBy(const std::string& url, std::optional<BrowsingKind> kind) const
{
    // Private and Tor sessions block at Standard at least (#463).
    if (fLevel.load() == Level::Off && !(kind ? *kind != BrowsingKind::Ordinary : fPrivateSessions.load())) return { };
    if (url.rfind("http://", 0) != 0 && url.rfind("https://", 0) != 0) return { };
    std::shared_ptr<const contentblocker::DocumentBlocks> pages;
    {
        std::lock_guard pageLock(fPageMutex);
        pages = fPages;
    }
    if (!pages) return { };
    const std::string list = pages->ListFor(url);
    if (list.empty()) return { };
    {
        // The user's choices, only for a page that is blocked (the site's
        // registrable domain costs more than the lookup).
        const std::string site = CrossSiteCookieSite(url);
        std::lock_guard pageLock(fPageMutex);
        const auto passed = fPagesPassed.find(site);
        if ((passed != fPagesPassed.end() && passed->second > std::chrono::steady_clock::now()) || fPageSitesOff.count(site)
            || (kind.value_or(BrowsingKind::Ordinary) == BrowsingKind::Ordinary ? fPagesAllowed.count(site) : fPagesAllowedHere[*kind].count(site)))
            return { };
    }
    return PageBlockOf(list);
}

ContentBlockerService::PageBlock ContentBlockerService::PageBlockOf(const std::string& name) const
{
    PageBlock block;
    block.list = name;
    if (block.list == "my-filters")
        block.title = "My filters";
    else if (const FilterList* list = contentblocker::FindList(block.list)) {
        block.title = list->title;
        block.dangerous = list->category == Category::Security;
    } else {
        std::lock_guard lock(fMutex);
        for (const auto& custom : fCustom)
            if (custom.name == block.list) block.title = custom.title;
    }
    if (block.title.empty()) block.title = block.list;
    return block;
}

void ContentBlockerService::WindowsClosed(BrowsingKind kind)
{
    std::lock_guard pageLock(fPageMutex);
    fPagesAllowedHere.WindowsClosed(kind);
}

void ContentBlockerService::SetPageAllowed(const std::string& url, BrowsingKind kind, bool allowed)
{
    const std::string site = CrossSiteCookieSite(url);
    if (site.empty()) return;
    std::lock_guard lock(fMutex);
    bool changed = false;
    {
        std::lock_guard pageLock(fPageMutex);
        if (!allowed) {
            for (const auto one : kBrowsingKinds) fPagesAllowedHere[one].erase(site);
            changed = fPagesAllowed.erase(site) > 0;
        } else if (kind != BrowsingKind::Ordinary)
            fPagesAllowedHere[kind].insert(site);
        else
            changed = fPagesAllowed.size() < 10000 && fPagesAllowed.insert(site).second;
    }
    if (changed && !fDirectory.empty()) SaveSettings();
}

void ContentBlockerService::ForgetSite(const std::string& site)
{
    if (site.empty()) return;
    const auto ofSite = [&](const std::string& host) { return host == site || RegistrableDomain(host) == site; };
    std::vector<std::string> embeds;
    {
        std::lock_guard lock(fMutex);
        std::copy_if(fEmbedSites.begin(), fEmbedSites.end(), std::back_inserter(embeds), ofSite);
        size_t pages = 0;
        {
            std::lock_guard pageLock(fPageMutex);
            for (const auto one : kBrowsingKinds) std::erase_if(fPagesAllowedHere[one], ofSite);
            pages = std::erase_if(fPagesAllowed, ofSite);
        }
        if (pages && !fDirectory.empty()) SaveSettings();
    }
    for (const auto& host : embeds) SetEmbedsAllowed(host, false);
}

void ContentBlockerService::PassPageBriefly(const std::string& url)
{
    const std::string site = CrossSiteCookieSite(url);
    if (site.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard pageLock(fPageMutex);
    std::erase_if(fPagesPassed, [&](const auto& entry) { return entry.second <= now; });
    fPagesPassed[site] = now + std::chrono::seconds(30);
}

void ContentBlockerService::SetPageSitesOff(std::set<std::string> sites)
{
    std::lock_guard pageLock(fPageMutex);
    fPageSitesOff = std::move(sites);
}

std::string ContentBlockerService::PageBlockExplanation(const PageBlock& block, const std::string& host)
{
    if (block.list == "my-filters")
        return host + " is blocked by one of your own filters (My filters). Summit stopped the page before it loaded.";
    if (block.dangerous)
        return host + " is on the " + block.title + " list as dangerous: sites that spread malware, scams or fake downloads. "
            "Summit stopped the page before it loaded.";
    return "This page on " + host + " is on the " + block.title + " list as a page of advertising or tracking networks "
        "(redirects, pop-ups, fake prizes). Summit stopped it before it loaded.";
}

ContentBlockerService::Why ContentBlockerService::WhyBlocked(const std::string& url, const std::string& identifier) const
{
    Why why;
    auto set = [&](const std::string& name) {
        if (const FilterList* list = contentblocker::FindList(name)) {
            why.list = list->name;
            why.title = list->title;
            why.category = list->category;
        } else {
            std::lock_guard lock(fMutex);
            for (const auto& custom : fCustom) {
                if (custom.name == name) {
                    why.list = custom.name;
                    why.title = custom.title;
                    why.category = Category::Custom;
                }
            }
        }
    };
    const std::string host = HostOf(url);
    if (identifier.rfind("summit-cname-", 0) == 0)
        set("brave-firstparty-cname");
    else {
        // A list of the group whose rules blocked it first (a host in
        // EasyPrivacy and a cookie notice list was blocked by the one whose
        // compiled list said so), else any.
        const Group group = identifier.rfind("summit-cookies-", 0) == 0 ? Group::CookieNotices
            : identifier.rfind("summit-annoyances-", 0) == 0 ? Group::Annoyances : Group::Main;
        std::string name;
        {
            std::lock_guard lock(fMutex);
            name = fHosts.ListFor(host, [&](const std::string& candidate) {
                if (const FilterList* list = contentblocker::FindList(candidate)) return contentblocker::GroupOf(list->category) == group;
                return group == Group::Main;
            });
            if (name.empty() && !identifier.empty()) name = fHosts.ListFor(host);
        }
        if (!name.empty())
            set(name);
        else if (identifier.rfind("summit-cookies-", 0) == 0) {
            why.title = "Cookie notice lists";
            why.category = Category::CookieNotices;
        } else if (identifier.rfind("summit-annoyances-", 0) == 0) {
            // A font file while the user blocks web fonts (#639): the
            // event does not say the request's type, its address does.
            std::string path = url.substr(0, url.find_first_of("?#"));
            std::ranges::transform(path, path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool fontFile = std::ranges::any_of(std::initializer_list<std::string_view> { ".woff2", ".woff", ".ttf", ".otf", ".eot" },
                [&](std::string_view suffix) { return path.ends_with(suffix); });
            bool fonts = false;
            if (fontFile) {
                std::lock_guard lock(fMutex);
                fonts = FontsBlocked();
            }
            if (fonts)
                set(std::string(contentblocker::kFontsList));
            else {
                why.title = "Annoyance lists";
                why.category = Category::Annoyances;
            }
        } else
            why.title = "Filter lists";
    }
    why.tracker = why.category == Category::Privacy || why.category == Category::CloakedTrackers;
    return why;
}

std::string ContentBlockerService::RuleFor(const std::string& name, const std::string& url) const
{
    FilterList list;
    if (const FilterList* found = contentblocker::FindList(name))
        list = *found;
    else
        list.name = name;
    return contentblocker::MatchingRule(ListText(list), url);
}

ContentBlockerService::Status ContentBlockerService::CurrentStatus() const
{
    Status status;
    status.level = fLevel.load();
    std::lock_guard lock(fMutex);
    status.active = fActive;
    status.activity = fActivity;
    status.lastCheck = fLastCheck;
    for (const auto& [prefix, compiled] : fCompiled) {
        status.networkRules += compiled.networkRules;
        status.hidingRules += compiled.hidingRules;
        status.scriptlets += compiled.scriptlets;
        status.compiledBytes += compiled.bytes;
    }
    status.convertSeconds = fConvertSeconds;
    status.compileSeconds = fCompileSeconds;
    status.error = fError;
    return status;
}

std::string ContentBlockerService::StatusJSON() const
{
    const Status status = CurrentStatus();
    json lists = json::array();
    for (const auto& list : Lists()) {
        if (!list.enabled) continue;
        lists.push_back({ { "name", list.list.name }, { "title", list.list.title }, { "version", list.version }, { "source", list.source },
            { "updated", list.updated }, { "rules", list.rules }, { "error", list.error }, { "leftOut", list.leftOut } });
    }
    json groups = json::object();
    {
        std::lock_guard lock(fMutex);
        for (const auto& [prefix, compiled] : fCompiled)
            groups[prefix] = { { "identifiers", compiled.identifiers }, { "networkRules", compiled.networkRules },
                { "hidingRules", compiled.hidingRules }, { "scriptlets", compiled.scriptlets }, { "bytes", compiled.bytes } };
    }
    json sites = SitesOff();
    return json({ { "level", contentblocker::LevelName(status.level) }, { "active", status.active }, { "activity", status.activity },
        { "lastCheck", status.lastCheck }, { "networkRules", status.networkRules }, { "hidingRules", status.hidingRules },
        { "scriptlets", status.scriptlets }, { "compiledBytes", status.compiledBytes }, { "convertSeconds", status.convertSeconds },
        { "compileSeconds", status.compileSeconds }, { "error", status.error }, { "lists", lists }, { "groups", groups },
        { "sitesOff", sites } }).dump();
}

// settings.json's "groups" (or a prepared copy's, #599) into the compiled lists.
template<typename Groups> static void ReadGroups(const json& groups, Groups& into)
{
    if (!groups.is_object()) return;
    for (const auto& [prefix, saved] : groups.items()) {
        if (!saved.is_object()) continue;
        typename Groups::mapped_type compiled;
        compiled.key = damaged::Value(saved, "key", std::string());
        if (const auto identifiers = saved.find("identifiers"); identifiers != saved.end() && identifiers->is_array())
            for (const auto& identifier : *identifiers)
                if (identifier.is_string() && identifier.get<std::string>().rfind(prefix + "-", 0) == 0)
                    compiled.identifiers.push_back(identifier);
        compiled.networkRules = damaged::Value(saved, "networkRules", size_t(0));
        compiled.hidingRules = damaged::Value(saved, "hidingRules", size_t(0));
        compiled.scriptlets = damaged::Value(saved, "scriptlets", size_t(0));
        compiled.bytes = damaged::Value(saved, "bytes", int64_t(0));
        into[prefix] = std::move(compiled);
    }
}

void ContentBlockerService::LoadSettings()
{
    const auto read = damaged::Read(fDirectory / "settings.json");
    fSettingsUnreadable = read.unreadable;
    const json& settings = read.value;
    if (!settings.is_object()) return;
    fLastCheck = damaged::Value(settings, "lastCheck", int64_t(0));
    fError = damaged::Value(settings, "lastError", std::string());
    fRegionalAnswered = damaged::Value(settings, "regionalAnswered", false);
    fConvertSeconds = damaged::Value(settings, "convertSeconds", 0.0);
    fCompileSeconds = damaged::Value(settings, "compileSeconds", 0.0);
    if (const auto groups = settings.find("groups"); groups != settings.end())
        ReadGroups(*groups, fCompiled);
    if (const auto limits = settings.find("textLimits"); limits != settings.end() && limits->is_object())
        for (const auto& [prefix, bytes] : limits->items())
            if (bytes.is_number_unsigned()) fTextLimits[prefix] = bytes;
    if (const auto keys = settings.find("failedKeys"); keys != settings.end() && keys->is_object())
        for (const auto& [prefix, key] : keys->items())
            if (key.is_string()) fFailedKeys[prefix] = key;
    if (const auto keys = settings.find("triedKeys"); keys != settings.end() && keys->is_object())
        for (const auto& [prefix, key] : keys->items())
            if (key.is_string()) fTriedKeys[prefix] = key;
    if (const auto left = settings.find("leftOut"); left != settings.end() && left->is_object())
        for (const auto& [name, reason] : left->items())
            if (reason.is_string()) fLeftOut[name] = reason == "device" ? LeftOut::Device : LeftOut::Attempt;
    if (const auto attempt = settings.find("attempt"); attempt != settings.end() && attempt->is_object()) {
        // Summit ended while it prepared these lists. Not all of them again:
        // two thirds at most. With nothing to leave out, once more and then
        // only other ones.
        const std::string prefix = damaged::Value(*attempt, "group", std::string());
        const uint64_t bytes = damaged::Value(*attempt, "bytes", uint64_t(0));
        if (!fPlatform->MayHaveFailed())
            ;
        else if (damaged::Value(*attempt, "optional", false) && bytes)
            fTextLimits[prefix] = std::max<uint64_t>(bytes / 3 * 2, 1);
        else if (const auto key = damaged::Value(*attempt, "key", std::string()); fTriedKeys[prefix] != key)
            fTriedKeys[prefix] = key;
        else {
            fTriedKeys.erase(prefix);
            fFailedKeys[prefix] = key;
        }
        fBrokenOff = prefix;
        std::fprintf(stderr, "Summit: content blocker: Summit ended while it prepared %s (%llu bytes of lists)\n", log::Plain(prefix), (unsigned long long)bytes);
    }
    if (const auto choices = settings.find("choices"); choices != settings.end() && choices->is_object())
        for (const auto& [name, enabled] : choices->items())
            if (enabled.is_boolean() && contentblocker::FindList(name)) fChoices[name] = enabled;
    if (const auto embeds = settings.find("embedSites"); embeds != settings.end() && embeds->is_array())
        for (const auto& site : *embeds)
            if (site.is_string() && fEmbedSites.size() < 10000) fEmbedSites.insert(site.get<std::string>());
    if (const auto pages = settings.find("pagesAllowed"); pages != settings.end() && pages->is_array()) {
        std::lock_guard pageLock(fPageMutex);
        for (const auto& site : *pages)
            if (site.is_string() && fPagesAllowed.size() < 10000) fPagesAllowed.insert(site.get<std::string>());
    }
    if (const auto custom = settings.find("custom"); custom != settings.end() && custom->is_array()) {
        for (const auto& item : *custom) {
            if (!item.is_object()) continue;
            Custom list { damaged::Value(item, "name", std::string()), damaged::Value(item, "title", std::string()), damaged::Value(item, "url", std::string()),
                damaged::Value(item, "enabled", true), damaged::Value(item, "file", false) };
            if (list.name.rfind("custom-", 0) == 0) fCustom.push_back(std::move(list));
        }
    }
    if (const auto lists = settings.find("lists"); lists != settings.end() && lists->is_object()) {
        for (const auto& [name, saved] : lists->items()) {
            if (!saved.is_object()) continue;
            Source source;
            source.etag = damaged::Value(saved, "etag", std::string());
            source.lastModified = damaged::Value(saved, "lastModified", std::string());
            source.updated = damaged::Value(saved, "updated", int64_t(0));
            source.expires = damaged::Value(saved, "expires", int64_t(0));
            source.error = damaged::Value(saved, "error", std::string());
            fSources[name] = source;
        }
    }
}

void ContentBlockerService::SaveSettings()
{
    // Called with fMutex held.
    if (fSettingsUnreadable) return;
    json lists = json::object();
    for (const auto& [name, source] : fSources)
        lists[name] = { { "etag", source.etag }, { "lastModified", source.lastModified }, { "updated", source.updated },
            { "expires", source.expires }, { "error", source.error } };
    json groups = json::object();
    for (const auto& [prefix, compiled] : fCompiled)
        groups[prefix] = { { "key", compiled.key }, { "identifiers", compiled.identifiers }, { "networkRules", compiled.networkRules },
            { "hidingRules", compiled.hidingRules }, { "scriptlets", compiled.scriptlets }, { "bytes", compiled.bytes } };
    json choices = json::object();
    for (const auto& [name, enabled] : fChoices) choices[name] = enabled;
    json custom = json::array();
    for (const auto& list : fCustom)
        custom.push_back({ { "name", list.name }, { "title", list.title }, { "url", list.url }, { "enabled", list.enabled }, { "file", list.file } });
    json settings = { { "version", 2 }, { "lastCheck", fLastCheck }, { "lastError", fError }, { "lists", lists }, { "groups", groups },
        { "choices", choices }, { "custom", custom }, { "regionalAnswered", fRegionalAnswered }, { "convertSeconds", fConvertSeconds },
        { "compileSeconds", fCompileSeconds }, { "embedSites", fEmbedSites } };
    {
        std::lock_guard pageLock(fPageMutex);
        settings["pagesAllowed"] = fPagesAllowed;
    }
    if (!fTextLimits.empty()) settings["textLimits"] = fTextLimits;
    if (!fFailedKeys.empty()) settings["failedKeys"] = fFailedKeys;
    if (!fTriedKeys.empty()) settings["triedKeys"] = fTriedKeys;
    if (!fLeftOut.empty()) {
        json left = json::object();
        for (const auto& [name, reason] : fLeftOut) left[name] = reason == LeftOut::Device ? "device" : "attempt";
        settings["leftOut"] = left;
    }
    if (fAttempt)
        settings["attempt"] = { { "group", fAttempt->group }, { "key", fAttempt->key }, { "bytes", fAttempt->bytes }, { "optional", fAttempt->optional } };
    WriteFile(fDirectory / "settings.json", settings.dump(2, ' ', false, json::error_handler_t::replace) + "\n");
}

std::string ContentBlockerService::ListText(const FilterList& list) const
{
    // The directory and platform are fixed at startup. Only generated
    // lists need a snapshot of mutable settings. All reads, including
    // the platform resource callbacks, run without the service mutex.
    if (list.generated) {
        if (list.name == contentblocker::kFontsList) {
            std::unique_lock lock(fMutex);
            return contentblocker::FontRules(fWebFonts, fFontSites);
        }
        if (list.name != contentblocker::kEmbedsList) return { };
        std::unique_lock lock(fMutex);
        std::vector<std::string> sites(fEmbedSites.begin(), fEmbedSites.end());
        std::vector<std::pair<std::string, std::string>> frames(fEmbedFrames.begin(), fEmbedFrames.end());
        lock.unlock();
        return contentblocker::EmbedRules(sites, frames);
    }
    std::string text;
    if (const char* folder = std::getenv("SUMMIT_CONTENT_BLOCKER_LISTS"); folder && *folder) {
        if (ReadFile(std::filesystem::path(folder) / (list.name + ".txt"), text)) return text;
    }
    if (ReadFile(fDirectory / "Lists" / (list.name + ".txt"), text) && contentblocker::LooksLikeFilterList(text, !list.bundled))
        return text;
    return list.bundled ? BuiltInText(list.name) : std::string();
}

void ContentBlockerService::EngineAnswered(uint64_t request, const std::string& error, int64_t size, double seconds)
{
    Answer answer;
    answer.error = error;
    answer.size = size;
    answer.seconds = seconds;
    {
        std::lock_guard lock(fMutex);
        fAnswers[request] = std::move(answer);
    }
    fWake.notify_all();
}

bool ContentBlockerService::WaitForEngine(std::unique_lock<std::mutex>& lock, uint64_t request, std::string& error, int64_t* size, double* seconds)
{
    const auto deadline = std::chrono::steady_clock::now() + kEngineTimeout;
    // The first compile can take tens of seconds. Once the first page
    // starts, give the resolver the tracker hosts while WebKit compiles.
    // PageLoadStarted signals without holding fMutex, as in Run().
    while (!fStopping && !fAnswers.count(request) && fTrackerHostsPending && !fListsChanged && ListsWanted()) {
        if (fPageLoadStarted.load()) {
            SendDeferredTrackerHosts(lock);
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) break;
        fWake.wait_for(lock, std::chrono::seconds(1));
    }
    const bool answered = fWake.wait_until(lock, deadline, [&] { return fStopping || fAnswers.count(request); });
    if (fStopping) {
        error = "stopped";
        return false;
    }
    if (!answered) {
        error = "the engine did not answer";
        return false;
    }
    Answer answer = std::move(fAnswers[request]);
    fAnswers.erase(request);
    if (size) *size = answer.size;
    if (seconds) *seconds = answer.seconds;
    error = answer.error;
    return error.empty();
}

void ContentBlockerService::Apply()
{
    // Called with fMutex held.
    std::vector<std::string> identifiers;
    if (ListsWanted()) {
        for (const auto& spec : kGroups) {
            auto compiled = fCompiled.find(contentblocker::GroupPrefix(spec.group));
            if (compiled != fCompiled.end())
                identifiers.insert(identifiers.end(), compiled->second.identifiers.begin(), compiled->second.identifiers.end());
        }
        if (const auto own = fCompiled.find(kOwnFirst); own != fCompiled.end())
            identifiers.insert(identifiers.end(), own->second.identifiers.begin(), own->second.identifiers.end());
    }
    fPlatform->SetActive(identifiers);
    fActive = !identifiers.empty();
}

bool ContentBlockerService::RebuildGroup(std::unique_lock<std::mutex>& lock, const std::string& prefix, const std::vector<FilterList>& lists,
    bool myFilters, const contentblocker::Options& baseOptions, std::string& pageExceptions, ListTexts* checked)
{
    const uint64_t device = fPlatform->LargestListText();
    const uint64_t largest = LargestText(prefix);
    // The worker alone clears fListsChanged. If settings change while we
    // read, throw the snapshot away and let Run take the next one.
    lock.unlock();
    ListTexts local;
    auto& storage = checked ? *checked : local;
    std::vector<std::string_view> views;
    std::vector<bool> trusted;
    std::map<std::string, contentblocker::ListInfo> info;
    std::map<std::string, size_t> rules;
    std::string filters;
    if (myFilters) ReadFile(fDirectory / "my-filters.txt", filters);
    // Which lists fit (#1000): the ones that are on from the start whatever
    // their size, then the user's own, then the others in their order.
    std::map<std::string, LeftOut> leftOut;
    uint64_t textBytes = filters.size();
    bool optional = false;
    auto isOptional = [](const FilterList& list) { return !list.defaultOn && !list.generated; };
    for (const auto pass : { 0, 1, 2 }) {
        for (const auto& list : lists) {
            if (fStopping) break;
            if (pass != (!isOptional(list) ? 0 : list.category == Category::Custom ? 1 : 2)) continue;
            auto [it, inserted] = storage.try_emplace(list.name);
            if (inserted) it->second = ListText(list);
            const uint64_t size = it->second.size();
            if (pass && size && largest && textBytes + size > largest) {
                leftOut[list.name] = device && textBytes + size > device ? LeftOut::Device : LeftOut::Attempt;
                // Another group may not need it: only this service's index does.
                storage.erase(it);
                continue;
            }
            textBytes += size;
            optional |= pass && size;
        }
    }
    for (const auto& list : lists) {
        const auto it = storage.find(list.name);
        if (it == storage.end()) continue;
        const auto& text = it->second;
        if (text.empty()) continue;
        info[list.name] = contentblocker::ParseListInfo(text);
        rules[list.name] = CountRules(text);
        views.push_back(text);
        trusted.push_back(list.trusted);
    }
    if (const auto own = contentblocker::SummitRules(prefix); !own.empty() && !views.empty()) {
        views.push_back(own);
        trusted.push_back(false);
    }
    if (myFilters) {
        if (!filters.empty()) {
            views.push_back(filters);
            trusted.push_back(false);
        }
        pageExceptions.clear();
        for (auto text : views) pageExceptions += contentblocker::PageExceptions(text);
    } else if (!views.empty() && !pageExceptions.empty()) {
        views.push_back(pageExceptions);
        trusted.push_back(false);
    }
    contentblocker::Options options = baseOptions;
    std::string key;
    if (!views.empty()) {
        options.systemWebKit = fPlatform->UsesSystemWebKit();
        if (!options.systemWebKit)
            options.resources = &Resources();
        std::vector<std::string_view> keyParts { prefix, options.genericHiding ? "generic" : "",
            options.systemWebKit ? std::string_view("system-webkit-1") : std::string_view(fResourcesKey) };
        keyParts.insert(keyParts.end(), views.begin(), views.end());
        key = contentblocker::ConversionKey(keyParts);
    }
    lock.lock();
    if (fStopping || fListsChanged) return false;
    for (auto& [name, value] : info) fInfo[name] = std::move(value);
    for (auto& [name, value] : rules) fListRules[name] = value;
    for (const auto& list : lists) {
        const auto left = leftOut.find(list.name);
        if (left == leftOut.end())
            fLeftOut.erase(list.name);
        else
            fLeftOut[list.name] = left->second;
    }
    const auto current = fCompiled.find(prefix);
    if (views.empty() && current == fCompiled.end()) return true;
    if (current != fCompiled.end() && !key.empty() && key == current->second.key && !current->second.identifiers.empty()) return true;
    if (checked) return false;
    std::vector<std::string> previous;
    if (current != fCompiled.end()) previous = current->second.identifiers;
    if (const auto failed = fFailedKeys.find(prefix); failed != fFailedKeys.end()) {
        // The same lists again would end the same way; the ones compiled
        // before stay in use.
        if (failed->second == key) {
            if (previous.empty()) fError = "The lists could not be prepared on this device. Summit tries again when a list changes.";
            return false;
        }
        fFailedKeys.erase(failed);
    }
    if (views.empty()) {
        fCompiled.erase(current);
        Apply();
        for (const auto& old : previous) fPlatform->Remove(Store().string(), old);
        return true;
    }

    fActivity = "Converting the lists…";
    // Converting needs as much memory as compiling. If Summit does not
    // survive this, the next start finds it.
    fAttempt = Attempt { prefix, key, textBytes, optional };
    SaveSettings();
    // Every way out of here has the lock.
    struct AttemptEnd {
        ContentBlockerService& service;
        ~AttemptEnd()
        {
            service.fAttempt.reset();
            service.SaveSettings();
        }
    } attemptEnd { *this };
    lock.unlock();
    const auto start = std::chrono::steady_clock::now();
    struct Part {
        std::string identifier;
        std::filesystem::path path;
    };
    // Not the names in use: until all parts are compiled the old ones stay
    // whole, whatever happens.
    const std::string names = prefix + (!previous.empty() && !previous.front().starts_with(prefix + kAlternate + "-") ? kAlternate : "");
    std::vector<Part> parts;
    std::string error;
    const contentblocker::Converted converted = contentblocker::Convert(views, options, trusted, [&](const std::string& name, contentblocker::RuleList& list) {
        const std::string identifier = names + '-' + name;
        parts.push_back({ identifier, fDirectory / (identifier + ".json") });
        if (!WriteFile(parts.back().path, list.json)) error = "could not write " + parts.back().path.string();
        Free(list.json);
    });
    views.clear();
    local.clear();
    Free(filters);
    const double convertSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "Summit: content blocker (%s): %zu network rules, %zu hiding, %zu aggressive, %zu csp, %zu scriptlets, %zu left out, converted in %.2f s\n",
        log::Plain(prefix), converted.NetworkRules(), converted.hiding.rules, converted.aggressive.rules, converted.csp.rules,
        converted.stats.scriptlets, converted.stats.unsupported, convertSeconds);
    if (parts.empty()) error = "the lists have no rules";
    fPlatform->ReturnFreeMemory();
    lock.lock();
    if (fListsChanged || fStopping) {
        for (const auto& part : parts) {
            std::error_code code;
            std::filesystem::remove(part.path, code);
        }
        fActivity.clear();
        return false;
    }
    if (!error.empty()) {
        fError = error;
        fActivity.clear();
        return false;
    }
    fActivity = "Compiling the lists…";
    std::vector<std::string> compiled;
    int64_t bytes = 0;
    double compileSeconds = 0;
    for (auto& part : parts) {
        const uint64_t request = fNextRequest++;
        lock.unlock();
        fPlatform->Compile(Store().string(), part.identifier, part.path.string(), request);
        lock.lock();
        int64_t size = 0;
        double seconds = 0;
        std::string failure;
        const bool succeeded = WaitForEngine(lock, request, failure, &size, &seconds);
        std::error_code code;
        std::filesystem::remove(part.path, code);
        if (!succeeded) {
            error = "the engine could not compile " + part.identifier + ": " + failure;
            break;
        }
        std::fprintf(stderr, "Summit: content blocker: %s compiled in %.2f s, %lld bytes\n", log::Plain(part.identifier), seconds, (long long)size);
        compiled.push_back(part.identifier);
        bytes += size;
        compileSeconds += seconds;
    }
    fActivity.clear();
    if (!error.empty()) {
        // The lists compiled before stay in use.
        for (const auto& part : compiled) fPlatform->Remove(Store().string(), part);
        if (fStopping) return false;
        // Not the same again: fewer lists, or no try until the lists change.
        if (optional)
            fTextLimits[prefix] = std::max<uint64_t>(textBytes / 3 * 2, 1);
        else
            fFailedKeys[prefix] = key;
        fError = error;
        std::fprintf(stderr, "Summit: content blocker: %s\n", log::Plain(error));
        SaveSettings();
        return false;
    }
    fTriedKeys.erase(prefix);
    Compiled& done = fCompiled[prefix];
    done.key = key;
    done.identifiers = compiled;
    done.networkRules = converted.NetworkRules();
    done.hidingRules = converted.hiding.rules + converted.aggressive.rules;
    done.scriptlets = converted.stats.scriptlets;
    done.bytes = bytes;
    fConvertSeconds += convertSeconds;
    fCompileSeconds += compileSeconds;
    Apply();
    // Then the lists with more parts than now, or of a list kind it no
    // longer has, go.
    for (const auto& old : previous) {
        if (std::find(compiled.begin(), compiled.end(), old) == compiled.end())
            fPlatform->Remove(Store().string(), old);
    }
    return true;
}

// The user's filters and added lists by themselves, beside the package's lists
// until all is compiled again (#903). An exception in them reaches the other
// lists only then: a list's exceptions are its own.
void ContentBlockerService::CompileOwnFirst(std::unique_lock<std::mutex>& lock)
{
    std::vector<FilterList> added;
    for (const auto& list : EnabledLists())
        if (list.category == contentblocker::Category::Custom) added.push_back(list);
    fListsChanged = false; // The whole rebuild follows.
    std::string pageExceptions;
    RebuildGroup(lock, kOwnFirst, added, true, contentblocker::OptionsForLevel(Level::Standard), pageExceptions, nullptr);
    // Saved, so that a start after a quit in between finds and drops it.
    if (fCompiled.count(kOwnFirst)) SaveSettings();
}

void ContentBlockerService::DropOwnFirst()
{
    const auto own = fCompiled.find(kOwnFirst);
    if (own == fCompiled.end()) return;
    const auto identifiers = own->second.identifiers;
    fCompiled.erase(own);
    Apply();
    for (const auto& identifier : identifiers) fPlatform->Remove(Store().string(), identifier);
}

bool ContentBlockerService::Rebuild(std::unique_lock<std::mutex>& lock, ListTexts* checkOnly)
{
    if (fStopping || (checkOnly && fListsChanged)) return false;
    fListsChanged = false;
    const uint64_t embedChanges = fEmbedChanges;
    const std::vector<FilterList> enabled = EnabledLists();
    bool succeeded = true;
    const bool cold = !checkOnly && fIndexedKey.empty() && fPlatform->UncloaksTrackers() && fPlatform->TrackerHostsAfterFirstLoad();
    if (cold) {
        fTrackerHostsPending = true;
        if (fPageLoadStarted.load()) SendDeferredTrackerHosts(lock);
        if (fStopping || fListsChanged) return false;
    }
    if (!checkOnly) fConvertSeconds = fCompileSeconds = 0;
    // The main group comes first (kGroups): its page exceptions go to the others.
    std::string pageExceptions;
    for (const auto& spec : kGroups) {
        if (fStopping) return false;
        std::vector<FilterList> lists;
        for (const auto& list : enabled)
            if (contentblocker::GroupOf(list.category) == spec.group) lists.push_back(list);
        contentblocker::Options options = contentblocker::OptionsForLevel(Level::Standard);
        options.genericHiding = spec.genericHiding;
        const std::string prefix = contentblocker::GroupPrefix(spec.group);
        for (;;) {
            const uint64_t largest = LargestText(prefix);
            if (RebuildGroup(lock, prefix, lists, spec.group == Group::Main, options, pageExceptions, checkOnly)) break;
            // The engine refused them, and fewer may do.
            if (!checkOnly && !fStopping && !fListsChanged && LargestText(prefix) != largest) continue;
            succeeded = false;
            break;
        }
        if (fStopping || fListsChanged) return false;
    }
    if (checkOnly) {
        // A missing optional list still gets its delayed first download
        // even if the rest of its group matches what was compiled.
        for (const auto& list : enabled) {
            if (!list.bundled && !list.urls.empty() && !fLeftOut.count(list.name) && checkOnly->at(list.name).empty()) return false;
        }
        if (succeeded) {
            if (fCompiled.count(kOwnFirst)) {
                DropOwnFirst();
                SaveSettings();
            }
            fEmbedApplied = embedChanges;
            fWake.notify_all();
        }
        return succeeded;
    }
    // Turning blocking back on can reuse every group without compiling any
    // of them. The engine still needs the identifiers removed by Off.
    if (!fActive && !fCompiled.empty()) Apply();
    // Compiled lists are in the pages before the compile answers: a
    // placeholder's Load may go ahead now.
    fEmbedApplied = std::max(fEmbedApplied, embedChanges);
    fWake.notify_all();
    if (succeeded) {
        fError.clear();
        DropOwnFirst();
    }
    SaveSettings();
    IndexLists(lock, UsedLists(), nullptr, cold && !fTrackerHostsPending);
    lock.unlock();
    fPlatform->ReturnFreeMemory();
    lock.lock();
    return succeeded;
}

static bool ForTrackers(const FilterList& list)
{
    const Group group = contentblocker::GroupOf(list.category);
    return group == Group::Main || group == Group::Cname;
}

void ContentBlockerService::IndexLists(std::unique_lock<std::mutex>& lock, const std::vector<FilterList>& enabled, ListTexts* keep, bool sentTrackerHosts)
{
    // Identical rules from a different list still change WhyBlocked.
    std::string key = "lists:";
    for (const auto& list : enabled) key += list.name + ';';
    for (const auto& [prefix, compiled] : fCompiled) key += prefix + '=' + compiled.key + ';';
    if (!keep && key == fIndexedKey) return;
    lock.unlock();
    // On a warm start reuse these same buffers for the key check. On a
    // cold start release them before sending the tracker hosts.
    ListTexts local;
    auto& texts = keep ? *keep : local;
    std::vector<std::pair<std::string, std::string_view>> named;
    std::vector<std::string_view> views;
    for (const auto& list : enabled) {
        if (fStopping) break;
        const auto& text = texts.emplace(list.name, ListText(list)).first->second;
        named.emplace_back(list.name, text);
        if (ForTrackers(list)) views.push_back(text);
    }
    contentblocker::HostIndex index;
    index.Build(named);
    // Pages the lists block whole (#636), with My filters' rules and
    // exceptions last.
    std::string myFilters;
    ReadFile(fDirectory / "my-filters.txt", myFilters);
    named.emplace_back("my-filters", myFilters);
    auto pages = std::make_shared<contentblocker::DocumentBlocks>();
    pages->Build(named);
    const bool uncloaks = !sentTrackerHosts && fPlatform->UncloaksTrackers();
    const bool defer = uncloaks && fPlatform->TrackerHostsAfterFirstLoad() && !fPageLoadStarted.load();
    lock.lock();
    if (fStopping || fListsChanged || !ListsWanted()) return;
    fIndexedKey = std::move(key);
    fHosts = std::move(index);
    std::fprintf(stderr, "Summit: content blocker: ready (%zu lists; %zu hosts and %zu addresses blocked as pages)\n", enabled.size(),
        pages->Hosts(), pages->Patterns());
    {
        std::lock_guard pageLock(fPageMutex);
        fPages = std::move(pages);
    }
    fTrackerHostsPending = uncloaks;
    if (uncloaks && !defer) SendTrackerHosts(lock, views, local);
}

void ContentBlockerService::SendDeferredTrackerHosts(std::unique_lock<std::mutex>& lock)
{
    const auto enabled = UsedLists();
    lock.unlock();
    ListTexts texts;
    std::vector<std::string_view> views;
    for (const auto& list : enabled) {
        if (fStopping) break;
        if (ForTrackers(list))
            views.push_back(texts.emplace(list.name, ListText(list)).first->second);
    }
    lock.lock();
    if (!fStopping && !fListsChanged && ListsWanted()) SendTrackerHosts(lock, views, texts);
}

void ContentBlockerService::SendTrackerHosts(std::unique_lock<std::mutex>& lock, const std::vector<std::string_view>& views, ListTexts& discard)
{
    lock.unlock();
    const auto started = std::chrono::steady_clock::now();
    auto hosts = contentblocker::BlockedHosts(views);
    discard.clear();
    lock.lock();
    if (fStopping || fListsChanged || !ListsWanted()) return;
    fTrackerHostsPending = false;
    lock.unlock();
    fPlatform->SetCloakedTrackerHosts(hosts);
    std::fprintf(stderr, "Summit: content blocker: %zu tracker hosts for CNAME uncloaking (%.0f ms)\n", hosts.size(),
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    hosts.clear();
    lock.lock();
}

void ContentBlockerService::PageLoadStarted()
{
    // Without waiting for the lock: if the service's thread has it, it is
    // working and looks at the flag before it waits again, or (rarely) it is
    // about to wait and misses this, and looks 10 s later.
    if (!fPageLoadStarted.exchange(true)) {
        // Hosts sent before this end the wait at once.
        if (fPlatform && ListsWanted() && fPlatform->UncloaksTrackers() && fPlatform->TrackerHostsAfterFirstLoad()) fPlatform->TrackerHostsFollow();
        std::unique_lock lock(fMutex, std::try_to_lock);
        fWake.notify_all();
    }
}

bool ContentBlockerService::UpdateLists(bool all, const std::set<std::string>& only)
{
    // Summit's own connections (#625): the lists Summit has stay in use;
    // the Filter Lists status says why nothing is downloaded.
    if (!OwnConnectionAllowed("filter-lists")) {
        std::lock_guard lock(fMutex);
        fError = OwnConnectionOffText("filter-lists");
        return false;
    }
    ListMirror mirror(fDirectory);
    std::vector<FilterList> lists;
    std::map<std::string, Source> sources;
    {
        std::lock_guard lock(fMutex);
        lists = EnabledLists();
        sources = fSources;
    }
    bool changed = false;
    std::string errors;
    for (const auto& list : lists) {
        if (list.urls.empty() || (!all && !only.empty() && !only.contains(list.name))) continue;
        Source source = sources[list.name];
        const auto path = fDirectory / "Lists" / (list.name + ".txt");
        std::string current;
        const bool have = ReadFile(path, current) && contentblocker::LooksLikeFilterList(current, !list.bundled);
        if (!have) current.clear();
        const auto info = have ? contentblocker::ParseListInfo(current) : contentblocker::ListInfo();
        // A list asked for by name is fetched now, not when it is due.
        bool due = (!have && !list.bundled) || all || !only.empty() || Now() >= source.updated + Expiry(source.expires);
        // Keep the publisher's shorter check interval for lists offering
        // differential updates. For signed lists compare the local bytes to
        // the signed digest and fetch changes in full. Only custom
        // subscriptions can apply an unsigned patch.
        const bool custom = list.category == Category::Custom;
        if (have && !info.diffPath.empty()) {
            const int64_t diffExpires = std::max<int64_t>(info.diffExpires, kShortestDiffExpiry);
            const int64_t patchTime = contentblocker::DiffPatchTime(info.diffPath, diffExpires);
            const bool patchDue = patchTime && Now() >= patchTime && Now() >= source.updated + kShortestDiffExpiry;
            if (!custom)
                due = due || patchDue;
            else if (patchDue || due) {
                std::string text = current;
                contentblocker::ListInfo next = info;
                bool patched = false;
                for (int step = 0; step < 8 && !next.diffPath.empty(); ++step) {
                    const std::string patchURL = contentblocker::ResolveURL(list.urls.front(), next.diffPath);
                    const size_t hash = next.diffPath.find('#');
                    const std::string name = hash == std::string::npos ? list.name : next.diffPath.substr(hash + 1);
                    if (patchURL.empty()) break;
                    std::string failure;
                    const auto download = fPlatform->Fetch(patchURL, "", "", false, fStopping, failure);
                    if (fStopping) return changed;
                    if (!failure.empty() || download.status != 200) break;
                    auto result = contentblocker::ApplyDiffPatch(text, download.body, name);
                    if (!result) {
                        std::fprintf(stderr, "Summit: content blocker: %s: the patch %s did not apply\n", log::Plain(list.name), log::Address(patchURL));
                        break;
                    }
                    text = std::move(*result);
                    next = contentblocker::ParseListInfo(text);
                    patched = true;
                }
                if (patched && contentblocker::LooksLikeFilterList(text, !list.bundled) && WriteFile(path, text)) {
                    std::fprintf(stderr, "Summit: content blocker: %s patched to %s\n", log::Plain(list.name), log::Plain(next.version));
                    source.updated = Now();
                    source.expires = next.expires;
                    source.error.clear();
                    source.etag.clear();
                    source.lastModified.clear();
                    changed = true;
                    std::lock_guard lock(fMutex);
                    fSources[list.name] = source;
                    continue;
                }
                if (!due) {
                    // Unchanged since: checked again after Diff-Expires.
                    source.updated = std::max(source.updated, Now() - Expiry(source.expires) + diffExpires);
                    std::lock_guard lock(fMutex);
                    fSources[list.name] = source;
                    continue;
                }
            }
        }
        if (!due) continue;
        std::string reasons;
        bool done = false;
        for (const auto& url : list.urls) {
            std::string failure;
            const bool first = url == list.urls.front();
            const bool plainHTTP = url.rfind("http://", 0) == 0;
            ContentBlockerPlatform::Download download;
            const bool verified = !custom && mirror.Try(list.name, download, [&](const auto& address, auto& error) {
                return fPlatform->Fetch(address, "", "", false, fStopping, error);
            }, failure, url, { current });
            if (!verified)
                download = fPlatform->Fetch(url, have && first ? source.etag : "", have && first ? source.lastModified : "", plainHTTP,
                    fStopping, failure);
            if (fStopping) return changed;
            if (failure.empty() && download.status == 304) {
                if (verified) {
                    source.etag.clear();
                    source.lastModified.clear();
                }
                source.updated = Now();
                source.error.clear();
                done = true;
                break;
            }
            if (failure.empty() && download.status != 200) failure = "HTTP status " + std::to_string(download.status);
            // A captive portal's page, an error page or a truncated file
            // keeps the last good copy.
            if (failure.empty() && !contentblocker::LooksLikeFilterList(download.body, !list.bundled)) failure = "not a filter list";
            if (failure.empty() && !WriteFile(path, download.body)) failure = "could not save it";
            if (!failure.empty()) {
                reasons += (reasons.empty() ? "" : "; ") + url + ": " + failure;
                continue;
            }
            const auto fresh = contentblocker::ParseListInfo(download.body);
            std::fprintf(stderr, "Summit: content blocker: %s updated from %s (%s)\n", log::Plain(list.name),
                verified ? "signed list" : log::Address(url), log::Plain(fresh.version));
            source.etag = first ? download.etag : "";
            source.lastModified = first ? download.lastModified : "";
            source.updated = Now();
            source.expires = fresh.expires;
            source.error.clear();
            if (list.category == Category::Custom && !fresh.title.empty()) {
                std::lock_guard lock(fMutex);
                for (auto& custom : fCustom)
                    if (custom.name == list.name) custom.title = fresh.title;
            }
            changed = true;
            done = true;
            break;
        }
        if (!done) {
            source.error = reasons;
            errors += (errors.empty() ? "" : " ") + list.title + " could not be downloaded (" + reasons + ").";
            // Try again in an hour, not at once.
            source.updated = Now() - Expiry(source.expires) + kRetryInterval;
        }
        std::lock_guard lock(fMutex);
        fSources[list.name] = source;
    }
    std::lock_guard lock(fMutex);
    fLastCheck = Now();
    if (!errors.empty()) {
        fError = errors;
        std::fprintf(stderr, "Summit: content blocker: %s\n", log::Plain(errors));
    } else if (fError.find("could not be downloaded") != std::string::npos
        || fError.find("Summit's own connections") != std::string::npos)
        fError.clear();
    SaveSettings();
    return changed;
}

bool ContentBlockerService::UseCompiled(std::unique_lock<std::mutex>& lock)
{
    bool complete = true;
    for (auto group = fCompiled.begin(); group != fCompiled.end();) {
        bool found = !group->second.identifiers.empty();
        for (const auto& identifier : group->second.identifiers) {
            const uint64_t request = fNextRequest++;
            lock.unlock();
            fPlatform->LookUp(Store().string(), identifier, request);
            lock.lock();
            std::string error;
            if (!WaitForEngine(lock, request, error)) {
                if (fStopping) return false;
                std::fprintf(stderr, "Summit: content blocker: %s not found (%s)\n", log::Plain(identifier), log::Plain(error));
                found = false;
                break;
            }
        }
        if (found)
            ++group;
        else {
            group = fCompiled.erase(group);
            complete = false;
        }
    }
    Apply();
    return complete && fActive;
}

bool ContentBlockerPlatform::InstallPrepared(const std::filesystem::path& store, std::string& settings)
{
    const auto prepared = PreparedLists();
    if (prepared.empty() || !ReadFile(prepared / "settings.json", settings)) return false;
    size_t files = 0;
    std::error_code code;
    for (auto entry = std::filesystem::directory_iterator(prepared / "Store", code); !code && entry != std::filesystem::directory_iterator();
         entry.increment(code)) {
        if (entry->path().filename().string().rfind("ContentRuleList-", 0) != 0) continue;
        std::error_code link, copy;
        const auto target = store / entry->path().filename();
        // Nothing writes into a list in place (a new one replaces it by its
        // name): pages have the file itself mapped, and one file can serve the
        // package and the profiles.
        std::filesystem::remove(target, link);
        if (LinkPrepared()) {
            std::filesystem::create_hard_link(entry->path(), target, link);
            if (!link) {
                ++files;
                continue;
            }
        }
        if (!std::filesystem::copy_file(entry->path(), target, std::filesystem::copy_options::overwrite_existing, copy)) return false;
        ++files;
    }
    return !code && files;
}

// The engine looks at a list's header only. With damage behind it rules are
// missing, or every page's process crashes, so a prepared list's file has its
// hash in the settings beside it. A new profile compares them once its pages
// load, not before: that reads 45 MB (#797, #802).
static std::string PreparedHash(const std::filesystem::path& list)
{
    std::string data;
    if (!ReadFile(list, data)) return { };
    uint64_t hash = 0xcbf29ce484222325ull; // FNV-1a
    for (unsigned char byte : data) hash = (hash ^ byte) * 0x100000001b3ull;
    return contentblocker::HostTableHex(hash);
}

bool ContentBlockerService::UsePrepared(std::unique_lock<std::mutex>& lock)
{
    lock.unlock();
    const auto start = std::chrono::steady_clock::now();
    std::string text;
    const bool installed = fPlatform->InstallPrepared(Store(), text);
    const json saved = installed ? json::parse(text, nullptr, false) : json();
    const auto groups = saved.is_object() ? saved.find("groups") : saved.end();
    lock.lock();
    if (!saved.is_object() || groups == saved.end() || !groups->is_object() || groups->empty() || fStopping || !fCompiled.empty()) return false;
    // Only the compiled groups (keys and identifiers): the rest of the
    // profile's settings are its own. The lists are checked against this
    // profile's after the start.
    ReadGroups(*groups, fCompiled);
    // One archive serves every platform, but not every platform has a list of
    // every group on: Windows has no placeholders, so the embeds the group
    // blocks for them would just be missing there (#802).
    const auto enabled = EnabledLists();
    std::erase_if(fCompiled, [&](const auto& group) {
        if (std::any_of(enabled.begin(), enabled.end(), [&](const auto& list) { return group.first == contentblocker::GroupPrefix(contentblocker::GroupOf(list.category)); }))
            return false;
        std::error_code code;
        for (const auto& identifier : group.second.identifiers) std::filesystem::remove(Store() / ("ContentRuleList-" + identifier), code);
        return true;
    });
    if (const auto files = saved.find("files"); files != saved.end() && files->is_object())
        for (const auto& [name, group] : fCompiled)
            for (const auto& identifier : group.identifiers)
                if (const auto hash = files->find("ContentRuleList-" + identifier); hash != files->end() && hash->is_string())
                    fPrepared.push_back({ name, group.key, identifier, hash->get<std::string>() });
    SaveSettings();
    std::fprintf(stderr, "Summit: content blocker: prepared lists put in the profile in %.0f ms\n",
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    return !fCompiled.empty();
}

bool ContentBlockerService::PreparedDamaged(std::unique_lock<std::mutex>& lock)
{
    bool damaged = false;
    for (const auto& list : std::exchange(fPrepared, { })) {
        // Compiled anew since: another file.
        const auto group = fCompiled.find(list.group);
        if (group == fCompiled.end() || group->second.key != list.key) continue;
        lock.unlock();
        const bool good = PreparedHash(Store() / ("ContentRuleList-" + list.identifier)) == list.hash;
        lock.lock();
        if (fStopping) return false;
        if (good) continue;
        std::fprintf(stderr, "Summit: content blocker: the prepared %s is damaged\n", log::Plain(list.identifier));
        // Not what its inputs would give, so compiled; in use until then.
        if (const auto found = fCompiled.find(list.group); found != fCompiled.end()) found->second.key.clear();
        damaged = true;
    }
    return damaged;
}

// A compiled list's file (APIContentRuleListStore.cpp) starts with 64 bytes:
// the version (32 bits), the sizes of its parts (64 bits each: the source
// JSON, the actions, three tables) and unused fields, all little-endian and
// packed; then the parts. Without the source the file is a third smaller and
// the engine uses it as it is.
static bool DropSource(const std::filesystem::path& path)
{
    constexpr size_t kHeader = 64, kParts = 5;
    std::string data;
    if (!ReadFile(path, data) || data.size() < kHeader) return false;
    uint64_t sizes[kParts], total = kHeader;
    for (size_t part = 0; part < kParts; ++part) {
        uint64_t size = 0;
        for (size_t byte = 0; byte < 8; ++byte) size |= uint64_t(static_cast<unsigned char>(data[4 + part * 8 + byte])) << (8 * byte);
        if (size > data.size()) return false;
        sizes[part] = size;
        total += size;
    }
    if (total != data.size()) return false;
    if (!sizes[0]) return true;
    data.erase(kHeader, sizes[0]);
    data.replace(4, 8, 8, '\0');
    return WriteFile(path, data);
}

bool ContentBlockerService::FinishPrepared(const std::filesystem::path& directory)
{
    std::string text;
    const json saved = ReadFile(directory / "settings.json", text) ? json::parse(text, nullptr, false) : json();
    const auto groups = saved.is_object() ? saved.find("groups") : saved.end();
    if (!saved.is_object() || groups == saved.end() || !groups->is_object() || groups->empty()) return false;
    const json kept = *groups;
    std::error_code code;
    std::vector<std::filesystem::path> lists, others;
    for (auto entry = std::filesystem::directory_iterator(directory, code); !code && entry != std::filesystem::directory_iterator(); entry.increment(code))
        if (entry->path().filename() != "settings.json" && entry->path().filename() != "Store") others.push_back(entry->path());
    for (auto entry = std::filesystem::directory_iterator(directory / "Store", code); !code && entry != std::filesystem::directory_iterator(); entry.increment(code))
        (entry->path().filename().string().rfind("ContentRuleList-", 0) == 0 ? lists : others).push_back(entry->path());
    if (code) return false;
    for (const auto& path : others) std::filesystem::remove_all(path, code);
    // A list of an unknown make is left as it is: the engine decides.
    json files = json::object();
    for (const auto& path : lists) {
        DropSource(path);
        files[path.filename().string()] = PreparedHash(path);
    }
    return !lists.empty() && WriteFile(directory / "settings.json", json { { "groups", kept }, { "files", files } }.dump(1));
}

static void RemoveCutShortCompiles(const std::filesystem::path& store)
{
    // The engine compiles into a temporary file beside the lists
    // and renames it when done; a quit during a compile leaves it (#599). It is
    // called ContentRuleList and a random part, on POSIX systems a hyphen and
    // six letters or digits (#904). The lists are "ContentRuleList-summit...".
    const auto cutShort = [](const std::string& name) {
        constexpr std::string_view kStart = "ContentRuleList";
        if (name.rfind(kStart, 0) != 0) return false;
        const auto rest = std::string_view(name).substr(kStart.size());
        if (rest.empty() || rest.front() != '-') return true;
        return rest.size() == 7 && rest != "-summit" && std::all_of(rest.begin() + 1, rest.end(), [](unsigned char c) { return std::isalnum(c); });
    };
    std::error_code code;
    for (auto entry = std::filesystem::directory_iterator(store, code); !code && entry != std::filesystem::directory_iterator(); entry.increment(code)) {
        if (cutShort(entry->path().filename().string())) {
            std::error_code removal;
            std::filesystem::remove(entry->path(), removal);
        }
    }
}

void ContentBlockerService::Run()
{
    std::unique_lock lock(fMutex);
    bool restorePending = true;
    int64_t rebuildAt = Now();
    bool rebuild = true;
    // Old leftovers outside the store go later, off the start's way.
    bool leftoversRemoved = false;
    const int64_t leftoversAt = Now() + 2 * kStartRebuildDelay;
    const int64_t preparedAt = Now() + kPreparedCheckDelay;
    int64_t next = Now() + kFirstCheckDelay;
    // Nothing compiles yet: this service's own compiles go to this store.
    RemoveCutShortCompiles(Store());
    if (!fBrokenOff.empty()) {
        std::set<std::string> used;
        for (const auto& [prefix, compiled] : fCompiled)
            for (const auto& identifier : compiled.identifiers) used.insert("ContentRuleList-" + identifier);
        std::error_code code;
        for (auto entry = std::filesystem::directory_iterator(Store(), code); !code && entry != std::filesystem::directory_iterator(); entry.increment(code)) {
            const std::string name = entry->path().filename().string();
            std::error_code removal;
            if (name.rfind("ContentRuleList-" + fBrokenOff + "-", 0) == 0 && !used.count(name)) std::filesystem::remove(entry->path(), removal);
        }
        // What was learnt from it is kept even if nothing is prepared now.
        SaveSettings();
    }
    while (!fStopping) {
        // A new profile starts with the lists compiled ahead (#599).
        if (fNewProfile && ListsWanted()) {
            fNewProfile = false;
            UsePrepared(lock);
            if (fStopping) break;
        }
        // Load the saved lists into this engine on first use, including
        // when the browser started with blocking off (then when it is
        // turned on or a private or Tor session opens, #559).
        if (restorePending && ListsWanted()) {
            restorePending = false;
            bool complete = UseCompiled(lock);
            // After an update none of the profile's lists may be usable. The
            // package's block until its own are compiled again, at once then,
            // and beside them the user's filters and added lists.
            const bool updated = !complete && !fStopping && fCompiled.empty() && UsePrepared(lock);
            if (updated) {
                complete = UseCompiled(lock);
                // Before the first page: a page takes its site's level for the
                // lists there are when it loads.
                if (complete) CompileOwnFirst(lock);
                if (fStopping) break;
            }
            if (complete) {
                // Pages held for the lists (ListsReady) may load now.
                fListsReady = true;
                // Get protection and the shield index in place first.
                // Check the very same inputs before releasing them.
                ListTexts texts;
                IndexLists(lock, UsedLists(), &texts);
                rebuild = !Rebuild(lock, &texts);
                if (rebuild) fIndexedKey.clear();
                rebuildAt = Now() + (updated ? 0 : kStartRebuildDelay);
            }
        }
        if (fListsReady && !fPrepared.empty() && Now() >= preparedAt) {
            if (PreparedDamaged(lock)) {
                fIndexedKey.clear();
                rebuild = true;
                rebuildAt = Now();
            }
            if (fStopping) break;
        }
        if (rebuild && Now() >= rebuildAt) {
            rebuild = false;
            if (!ListsWanted()) {
                Apply();
                fListsChanged = false;
            } else {
                // Lists turned on that have no copy yet are fetched first.
                bool missing = false;
                for (const auto& list : EnabledLists()) {
                    std::error_code code;
                    if (!list.bundled && !list.urls.empty() && !std::filesystem::exists(fDirectory / "Lists" / (list.name + ".txt"), code))
                        missing = true;
                }
                if (missing && network::ScheduledUpdatesWait()) {
                    // Only Tor windows (#831): with the lists there are.
                    next = std::min(next, Now() + kScheduledConnectionWait);
                } else if (missing) {
                    fActivity = "Downloading the lists…";
                    lock.unlock();
                    UpdateLists(false, { });
                    lock.lock();
                    fActivity.clear();
                }
                Rebuild(lock);
            }
            // Compiled or not (a list that failed leaves the others in use).
            fListsReady = true;
            if (fStopping) break;
        }
        if (!ListsWanted()) fListsReady = true;
        if (fListsReady && !leftoversRemoved && Now() >= leftoversAt) {
            leftoversRemoved = true;
            lock.unlock();
            std::error_code code;
            if (fPlatform->StoreName() != "Store") std::filesystem::remove_all(fDirectory / "Store", code);
            fPlatform->RemoveLeftovers();
            lock.lock();
            if (fStopping) break;
        }
        if (fTrackerHostsPending && fPageLoadStarted.load() && !fListsChanged && ListsWanted()) {
            SendDeferredTrackerHosts(lock);
            if (fStopping) break;
        }
        int64_t wakeAt = rebuild ? std::min(next, rebuildAt) : next;
        // Not only on a later check: that can be hours away.
        if (fListsReady && !leftoversRemoved) wakeAt = std::min(wakeAt, leftoversAt);
        if (fListsReady && !fPrepared.empty()) wakeAt = std::min(wakeAt, preparedAt);
        // While hosts wait, PageLoadStarted() wakes this; in case it came
        // just before the wait, look again after 10 s. (Every second until
        // #621: a window left on a blank page woke this thread for good.)
        const bool waiting = fTrackerHostsPending && ListsWanted();
        const int64_t waitFor = std::clamp<int64_t>(wakeAt - Now(), 1, waiting ? 10 : 3600);
        fWake.wait_for(lock, std::chrono::seconds(waitFor), [&] {
            return fStopping || fUpdateRequested || fListsChanged || Now() >= wakeAt || (waiting && fPageLoadStarted.load());
        });
        if (fStopping) break;
        if (fListsChanged) {
            fListsChanged = false;
            rebuild = true;
            rebuildAt = Now();
            continue;
        }
        if (waiting && fPageLoadStarted.load()) continue;
        if (!fUpdateRequested && Now() < next) continue;
        const bool requested = std::exchange(fUpdateRequested, false);
        const auto only = std::exchange(fUpdateOnly, { });
        const bool all = std::exchange(fUpdateAll, false);
        if (!ListsWanted() && !requested) {
            next = Now() + 3600;
            continue;
        }
        if (network::ScheduledUpdatesWait() && !requested) {
            next = Now() + kScheduledConnectionWait;
            continue;
        }
        fActivity = "Updating the lists…";
        lock.unlock();
        const bool changed = UpdateLists(all, only);
        lock.lock();
        fActivity.clear();
        // The next list to expire (diff updates come in between).
        next = Now() + kLongestExpiry;
        for (const auto& [name, source] : fSources) next = std::min(next, source.updated + Expiry(source.expires));
        next = std::clamp(next, Now() + 600, Now() + 6 * 3600);
        // Less often while Energy Saver saves (#626), at least once a day.
        if (energy::SavingNow()) next = Now() + std::min<int64_t>((next - Now()) * energy::kBackgroundWorkFactor, 24 * 3600);
        if (changed) {
            rebuild = true;
            rebuildAt = Now();
        }
    }
}
} // namespace summit
