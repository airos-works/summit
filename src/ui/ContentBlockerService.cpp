#include "ContentBlockerService.h"
#include "Messages.h"
#include "SafeBrowsingService.h"
#include "core/Profile.h"
#include <WebKit/WebKitView.h>
#include <AppFileInfo.h>
#include <Application.h>
#include <Button.h>
#include <File.h>
#include <LayoutBuilder.h>
#include <Looper.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <Resources.h>
#include <Roster.h>
#include <StringView.h>
#include <TextControl.h>
#include <interface/ColumnListView.h>
#include <interface/ColumnTypes.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>

using nlohmann::json;

namespace summit {
namespace {
using contentblocker::Level;

// summit-network-1, -2...: the network rules in parts (Options::partBlocks).
constexpr std::string_view kNetworkList = "summit-network";
constexpr const char* kHidingList = "summit-hiding";
// A list that does not say when it expires is checked every 4 days, as
// EasyList asks; none more often than daily or less than fortnightly.
constexpr int64 kDefaultExpiry = 4 * 86400;
// The first check waits until the windows of the start have loaded.
constexpr int64 kFirstCheckDelay = 10 * 60;
constexpr int64 kRetryInterval = 60 * 60;
// Compiling the lists takes seconds on a fast computer, longer on a board.
constexpr auto kEngineTimeout = std::chrono::minutes(15);

int64 Now() { return int64(std::time(nullptr)); }

// "152,158".
std::string Count(size_t value)
{
    std::string text = std::to_string(value);
    for (int i = int(text.size()) - 3; i > 0; i -= 3) text.insert(size_t(i), ",");
    return text;
}

std::string When(int64 when)
{
    static const char* const months[] = {"January", "February", "March", "April", "May", "June", "July", "August",
        "September", "October", "November", "December"};
    const time_t time = static_cast<time_t>(when);
    struct tm local {};
    if (!localtime_r(&time, &local)) return "";
    char text[80];
    std::snprintf(text, sizeof(text), "%d %s %d, %02d:%02d", local.tm_mday, months[local.tm_mon], local.tm_year + 1900,
        local.tm_hour, local.tm_min);
    return text;
}

bool ReadFile(const std::filesystem::path& path, std::string& text)
{
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = buffer.str();
    return bool(in) || in.eof();
}

bool WriteFile(const std::filesystem::path& path, std::string_view text)
{
    const auto temporary = path.string() + ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.write(text.data(), std::streamsize(text.size()));
        if (!out) return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}

// The application's executable, for the lists built into it.
std::string ApplicationPath()
{
    app_info info;
    if (!be_app || be_app->GetAppInfo(&info) != B_OK) return { };
    BPath path(&info.ref);
    return path.InitCheck() == B_OK ? path.Path() : "";
}

std::string gApplicationPath;

constexpr uint32 kLevelChosen = 'cblv', kUpdate = 'cbup', kRefresh = 'cbrf', kSiteEdited = 'cbse', kSiteAdd = 'cbsa',
    kSiteSelected = 'cbss', kSiteRemove = 'cbsr';

const char* LevelHint(Level level)
{
    switch (level) {
    case Level::Off:
        return "Nothing is blocked. Extensions such as uBlock Origin still work.";
    case Level::Standard:
        return "Trackers and ads from other sites are blocked; a site's own content is not.";
    case Level::Aggressive:
        return "A site's own trackers and ads are blocked too, and ad spaces are hidden everywhere. Some pages may break.";
    }
    return "";
}
}

// The engine's answers arrive here.
class ContentBlockerService::Replies : public BLooper {
public:
    explicit Replies(ContentBlockerService& service)
        : BLooper("content blocker")
        , fService(service)
    {
    }
    void MessageReceived(BMessage* message) override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        if (message->what == B_WEBKIT_CONTENT_RULE_LIST_READY) {
            fService.EngineAnswered(message);
            return;
        }
#endif
        BLooper::MessageReceived(message);
    }

private:
    ContentBlockerService& fService;
};

ContentBlockerService& ContentBlockerService::Shared()
{
    // Never destroyed: the updater thread may run until the process ends.
    static auto* service = new ContentBlockerService;
    return *service;
}

void ContentBlockerService::Start(const std::filesystem::path& directory, Level level)
{
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
    std::unique_lock lock(fMutex);
    if (fStarted) return;
    // SUMMIT_CONTENT_BLOCKER=0: none at all (for comparisons).
    if (const char* setting = std::getenv("SUMMIT_CONTENT_BLOCKER"); setting && !std::strcmp(setting, "0")) return;
    fStarted = true;
    fDirectory = directory;
    fLevel = level;
    gApplicationPath = ApplicationPath();
    std::error_code code;
    std::filesystem::create_directories(fDirectory / "Lists", code);
    std::filesystem::create_directories(fDirectory / "Store", code);
    LoadSettings();
    fReplies = new Replies(*this);
    fReplies->Run();
    lock.unlock();
    fThread = std::thread([this] { Run(); });
#else
    (void)directory;
    (void)level;
#endif
}

void ContentBlockerService::Stop()
{
    {
        std::lock_guard lock(fMutex);
        if (!fStarted) return;
        fStopping = true;
    }
    fWake.notify_all();
    if (fThread.joinable()) fThread.join();
    if (fReplies && fReplies->Lock()) fReplies->Quit();
    fReplies = nullptr;
}

void ContentBlockerService::SetLevel(Level level)
{
    if (fLevel.exchange(level) == level) return;
    {
        std::lock_guard lock(fMutex);
        fLevelChanged = true;
    }
    fWake.notify_all();
}

void ContentBlockerService::UpdateNow()
{
    {
        std::lock_guard lock(fMutex);
        fUpdateRequested = true;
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

ContentBlockerService::Status ContentBlockerService::CurrentStatus() const
{
    Status status;
    status.level = fLevel.load();
    std::lock_guard lock(fMutex);
    status.active = fActive && fCompiledLevel == status.level;
    status.activity = fActivity;
    status.lastCheck = fLastCheck;
    status.networkRules = fNetworkRules;
    status.hidingRules = fHidingRules;
    status.compiledBytes = fCompiledBytes;
    status.convertSeconds = fConvertSeconds;
    status.compileSeconds = fCompileSeconds;
    status.error = fError;
    for (const auto& list : contentblocker::DefaultLists()) {
        ListStatus item { list.name, list.title, "", "built-in", 0 };
        if (auto info = fInfo.find(list.name); info != fInfo.end()) item.version = info->second.version;
        if (auto source = fSources.find(list.name); source != fSources.end() && source->second.updated) {
            item.source = "downloaded";
            item.updated = source->second.updated;
        }
        status.lists.push_back(std::move(item));
    }
    return status;
}

std::string ContentBlockerService::StatusJSON() const
{
    const Status status = CurrentStatus();
    json lists = json::array();
    for (const auto& list : status.lists)
        lists.push_back({{"name", list.name}, {"title", list.title}, {"version", list.version}, {"source", list.source},
            {"updated", list.updated}});
    json sites = SitesOff();
    return json({{"level", contentblocker::LevelName(status.level)}, {"active", status.active}, {"activity", status.activity},
        {"lastCheck", status.lastCheck}, {"networkRules", status.networkRules}, {"hidingRules", status.hidingRules},
        {"compiledBytes", status.compiledBytes}, {"convertSeconds", status.convertSeconds},
        {"compileSeconds", status.compileSeconds}, {"error", status.error}, {"lists", lists}, {"sitesOff", sites}}).dump();
}

void ContentBlockerService::LoadSettings()
{
    std::ifstream in(fDirectory / "settings.json");
    if (!in) return;
    const json settings = json::parse(in, nullptr, false);
    if (!settings.is_object()) return;
    fLastCheck = settings.value("lastCheck", int64(0));
    fError = settings.value("lastError", std::string());
    if (const auto compiled = settings.find("compiled"); compiled != settings.end() && compiled->is_object()) {
        fCompiledKey = compiled->value("key", std::string());
        fCompiledLevel = contentblocker::ParseLevel(compiled->value("level", std::string())).value_or(Level::Off);
        if (const auto identifiers = compiled->find("identifiers"); identifiers != compiled->end() && identifiers->is_array())
            for (const auto& identifier : *identifiers)
                if (identifier.is_string() && (identifier.get<std::string>().starts_with(kNetworkList) || identifier == kHidingList))
                    fCompiled.push_back(identifier);
        fNetworkRules = compiled->value("networkRules", size_t(0));
        fHidingRules = compiled->value("hidingRules", size_t(0));
        fCompiledBytes = compiled->value("bytes", int64(0));
        fConvertSeconds = compiled->value("convertSeconds", 0.0);
        fCompileSeconds = compiled->value("compileSeconds", 0.0);
    }
    if (const auto lists = settings.find("lists"); lists != settings.end() && lists->is_object()) {
        for (const auto& list : contentblocker::DefaultLists()) {
            const auto saved = lists->find(list.name);
            if (saved == lists->end() || !saved->is_object()) continue;
            Source source;
            source.etag = saved->value("etag", std::string());
            source.lastModified = saved->value("lastModified", std::string());
            source.updated = saved->value("updated", int64(0));
            source.expires = saved->value("expires", int64(0));
            fSources[list.name] = source;
        }
    }
}

void ContentBlockerService::SaveSettings()
{
    json lists = json::object();
    for (const auto& [name, source] : fSources)
        lists[name] = {{"etag", source.etag}, {"lastModified", source.lastModified}, {"updated", source.updated},
            {"expires", source.expires}};
    const json settings = {{"lastCheck", fLastCheck}, {"lastError", fError}, {"lists", lists},
        {"compiled", {{"key", fCompiledKey}, {"level", contentblocker::LevelName(fCompiledLevel)}, {"identifiers", fCompiled},
            {"networkRules", fNetworkRules}, {"hidingRules", fHidingRules}, {"bytes", fCompiledBytes},
            {"convertSeconds", fConvertSeconds}, {"compileSeconds", fCompileSeconds}}}};
    WriteFile(fDirectory / "settings.json", settings.dump(2) + "\n");
}

std::string ContentBlockerService::ListText(const contentblocker::FilterList& list, std::string& source) const
{
    std::string text;
    // SUMMIT_CONTENT_BLOCKER_LISTS=folder: lists from there (tests).
    if (const char* folder = std::getenv("SUMMIT_CONTENT_BLOCKER_LISTS"); folder && *folder) {
        source = "test";
        ReadFile(std::filesystem::path(folder) / (std::string(list.name) + ".txt"), text);
        return text;
    }
    if (ReadFile(fDirectory / "Lists" / (std::string(list.name) + ".txt"), text) && contentblocker::LooksLikeFilterList(text)) {
        source = "downloaded";
        return text;
    }
    source = "built-in";
    text.clear();
    BFile file(gApplicationPath.c_str(), B_READ_ONLY);
    BResources resources;
    if (file.InitCheck() == B_OK && resources.SetTo(&file) == B_OK) {
        size_t size = 0;
        const std::string name = std::string("blocker-") + list.name;
        if (const void* data = resources.LoadResource('RAWT', name.c_str(), &size); data && size)
            text.assign(static_cast<const char*>(data), size);
    }
    return text;
}

void ContentBlockerService::EngineAnswered(BMessage* message)
{
    const uint64 request = message->GetUInt64("request", 0);
    Answer answer;
    if (const char* error = nullptr; message->FindString("error", &error) == B_OK) answer.error = error && *error ? error : "failed";
    answer.size = message->GetInt64("size", 0);
    answer.seconds = message->GetDouble("seconds", 0);
    {
        std::lock_guard lock(fMutex);
        fAnswers[request] = std::move(answer);
    }
    fWake.notify_all();
}

bool ContentBlockerService::WaitForEngine(std::unique_lock<std::mutex>& lock, uint64 request, std::string& error, int64* size, double* seconds)
{
    const bool answered = fWake.wait_for(lock, kEngineTimeout, [&] { return fStopping || fAnswers.count(request); });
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

void ContentBlockerService::Apply(const std::vector<std::string>& identifiers)
{
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
    BWebKitSetContentRuleLists(identifiers);
#else
    (void)identifiers;
#endif
}

bool ContentBlockerService::Rebuild(std::unique_lock<std::mutex>& lock)
{
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
    const Level level = fLevel.load();
    fActivity = "Preparing the lists…";
    lock.unlock();
    std::vector<std::string> texts;
    std::map<std::string, contentblocker::ListInfo> info;
    for (const auto& list : contentblocker::DefaultLists()) {
        std::string source;
        texts.push_back(ListText(list, source));
        info[list.name] = contentblocker::ParseListInfo(texts.back());
    }
    std::vector<std::string_view> views(texts.begin(), texts.end());
    const std::string key = contentblocker::ConversionKey(level, views);
    lock.lock();
    fInfo = info;
    if (key == fCompiledKey && fCompiledLevel == level && (fActive || UseCompiled(lock))) {
        // Nothing changed, or it was turned on again: what was compiled
        // for it is used.
        fActivity.clear();
        return true;
    }
    lock.unlock();
    const auto start = std::chrono::steady_clock::now();
    contentblocker::Converted converted = contentblocker::Convert(views, contentblocker::OptionsForLevel(level));
    texts.clear();
    views.clear();
    const double convertSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "Summit: content blocker (%s): %zu network rules, %zu hiding rules, %zu left out, converted in %.2f s\n",
        contentblocker::LevelName(level), converted.NetworkRules(), converted.hiding.rules, converted.stats.unsupported, convertSeconds);
    struct Part {
        std::string identifier;
        contentblocker::RuleList* list;
        std::filesystem::path path;
    };
    std::vector<Part> parts;
    for (size_t i = 0; i < converted.network.size(); ++i) {
        const std::string name = std::string(kNetworkList) + "-" + std::to_string(i + 1);
        if (converted.network[i].rules) parts.push_back({ name, &converted.network[i], fDirectory / (name + ".json") });
    }
    if (converted.hiding.rules) parts.push_back({ kHidingList, &converted.hiding, fDirectory / "hiding.json" });
    std::string error = parts.empty() ? "the lists have no rules" : "";
    for (auto& part : parts) {
        if (!WriteFile(part.path, part.list->json)) error = "could not write " + part.path.string();
        part.list->json = std::string();
    }
    lock.lock();
    if (!error.empty()) {
        fError = error;
        fActivity.clear();
        return false;
    }
    fActivity = "Compiling the lists…";
    std::vector<std::string> compiled;
    int64 bytes = 0;
    double compileSeconds = 0;
    for (auto& part : parts) {
        const uint64 request = fNextRequest++;
        lock.unlock();
        BWebKitCompileContentRuleList((fDirectory / "Store").c_str(), part.identifier.c_str(), part.path.c_str(), BMessenger(fReplies), request);
        lock.lock();
        int64 size = 0;
        double seconds = 0;
        std::string failure;
        const bool succeeded = WaitForEngine(lock, request, failure, &size, &seconds);
        std::error_code code;
        std::filesystem::remove(part.path, code);
        if (!succeeded) {
            error = std::string("the engine could not compile ") + part.identifier + ": " + failure;
            break;
        }
        std::fprintf(stderr, "Summit: content blocker: %s compiled in %.2f s, %lld bytes\n", part.identifier.c_str(), seconds, (long long)size);
        compiled.push_back(part.identifier);
        bytes += size;
        compileSeconds += seconds;
    }
    fActivity.clear();
    if (!error.empty()) {
        // The lists compiled before stay in use.
        fError = error;
        std::fprintf(stderr, "Summit: content blocker: %s\n", error.c_str());
        SaveSettings();
        return false;
    }
    fError.clear();
    const std::vector<std::string> previous = fCompiled;
    fCompiledKey = key;
    fCompiledLevel = level;
    fCompiled = compiled;
    fNetworkRules = converted.NetworkRules();
    fHidingRules = converted.hiding.rules;
    fCompiledBytes = bytes;
    fConvertSeconds = convertSeconds;
    fCompileSeconds = compileSeconds;
    SaveSettings();
    // The level may have changed while this one compiled.
    if (fLevel.load() == level) {
        Apply(compiled);
        fActive = true;
    }
    // Then the lists of an earlier version or with more parts go.
    for (const auto& old : previous) {
        if (std::find(compiled.begin(), compiled.end(), old) == compiled.end())
            BWebKitRemoveContentRuleList((fDirectory / "Store").c_str(), old.c_str());
    }
    return true;
#else
    (void)lock;
    return false;
#endif
}

bool ContentBlockerService::UpdateLists(bool all)
{
    bool changed = false;
    std::string errors;
    for (const auto& list : contentblocker::DefaultLists()) {
        Source source;
        {
            std::lock_guard lock(fMutex);
            source = fSources[list.name];
        }
        const auto path = fDirectory / "Lists" / (std::string(list.name) + ".txt");
        std::error_code code;
        const bool have = std::filesystem::exists(path, code);
        const int64 expires = std::clamp<int64>(source.expires ? source.expires : kDefaultExpiry, 86400, 14 * 86400);
        if (!all && have && Now() < source.updated + expires) continue;
        std::string reasons;
        bool done = false;
        for (const char* url : list.urls) {
            std::string failure;
            const bool first = url == list.urls.front();
            const auto download = DownloadBlockList(url, have && first ? source.etag : "", have && first ? source.lastModified : "",
                false, fStopping, failure);
            if (fStopping) return changed;
            if (failure.empty() && download.status == 304) {
                source.updated = Now();
                done = true;
                break;
            }
            if (failure.empty() && download.status != 200) failure = "HTTP status " + std::to_string(download.status);
            if (failure.empty() && !contentblocker::LooksLikeFilterList(download.body)) failure = "not a filter list";
            if (failure.empty() && !WriteFile(path, download.body)) failure = "could not save it";
            if (!failure.empty()) {
                reasons += (reasons.empty() ? "" : "; ") + std::string(url) + ": " + failure;
                continue;
            }
            const auto info = contentblocker::ParseListInfo(download.body);
            std::fprintf(stderr, "Summit: content blocker: %s updated from %s (%s)\n", list.name, url, info.version.c_str());
            source.etag = first ? download.etag : "";
            source.lastModified = first ? download.lastModified : "";
            source.updated = Now();
            source.expires = info.expires;
            changed = true;
            done = true;
            break;
        }
        if (!done) {
            errors += (errors.empty() ? "" : " ") + std::string(list.title) + " could not be downloaded (" + reasons + ").";
            // Try again in an hour, not at once.
            source.updated = Now() - std::clamp<int64>(source.expires ? source.expires : kDefaultExpiry, 86400, 14 * 86400) + kRetryInterval;
        }
        std::lock_guard lock(fMutex);
        fSources[list.name] = source;
    }
    std::lock_guard lock(fMutex);
    fLastCheck = Now();
    if (!errors.empty()) {
        fError = errors;
        std::fprintf(stderr, "Summit: content blocker: %s\n", errors.c_str());
    } else if (fError.find("could not be downloaded") != std::string::npos)
        fError.clear();
    SaveSettings();
    return changed;
}

bool ContentBlockerService::UseCompiled(std::unique_lock<std::mutex>& lock)
{
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
    if (fCompiled.empty() || fCompiledLevel != fLevel.load()) return false;
    const std::vector<std::string> compiled = fCompiled;
    for (const auto& identifier : compiled) {
        const uint64 request = fNextRequest++;
        lock.unlock();
        BWebKitLookUpContentRuleList((fDirectory / "Store").c_str(), identifier.c_str(), BMessenger(fReplies), request);
        lock.lock();
        std::string error;
        if (!WaitForEngine(lock, request, error)) {
            std::fprintf(stderr, "Summit: content blocker: %s not found (%s)\n", identifier.c_str(), error.c_str());
            return false;
        }
    }
    Apply(compiled);
    fActive = true;
    return true;
#else
    (void)lock;
    return false;
#endif
}

void ContentBlockerService::Run()
{
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
    std::unique_lock lock(fMutex);
    // What was compiled at an earlier start applies from the first page; the
    // check below then makes sure it was made from the lists Summit has.
    if (fLevel.load() != Level::Off) UseCompiled(lock);
    bool check = true;
    int64 next = Now() + kFirstCheckDelay;
    while (!fStopping) {
        if (check) {
            check = false;
            if (fLevel.load() == Level::Off) {
                if (fActive) Apply({ });
                fActive = false;
            } else
                Rebuild(lock);
            if (fStopping) break;
        }
        fWake.wait_for(lock, std::chrono::seconds(std::clamp<int64>(next - Now(), 1, 3600)), [&] {
            return fStopping || fUpdateRequested || fLevelChanged || Now() >= next;
        });
        if (fStopping) break;
        if (fLevelChanged) {
            fLevelChanged = false;
            check = true;
            continue;
        }
        if (!fUpdateRequested && Now() < next) continue;
        const bool all = std::exchange(fUpdateRequested, false);
        if (fLevel.load() == Level::Off && !all) {
            next = Now() + 3600;
            continue;
        }
        fActivity = "Updating the lists…";
        lock.unlock();
        const bool changed = UpdateLists(all);
        lock.lock();
        fActivity.clear();
        // The next list to expire.
        next = Now() + 14 * 86400;
        for (const auto& [name, source] : fSources)
            next = std::min(next, source.updated + std::clamp<int64>(source.expires ? source.expires : kDefaultExpiry, 86400, 14 * 86400));
        next = std::max(next, Now() + 600);
        if (changed) check = true;
    }
#endif
}

ContentBlockerPreferences::ContentBlockerPreferences(BMessenger owner)
    : BGroupView("content-blocker", B_VERTICAL, 6)
    , fOwner(owner)
{
    auto* menu = new BPopUpMenu("level");
    for (Level level : { Level::Off, Level::Standard, Level::Aggressive }) {
        auto* message = new BMessage(kLevelChosen);
        message->AddString("level", contentblocker::LevelName(level));
        const char* label = level == Level::Off ? "Off" : level == Level::Standard ? "Standard" : "Aggressive";
        menu->AddItem(new BMenuItem(label, message));
    }
    menu->SetRadioMode(true);
    fLevel = new BMenuField("content-blocking", "Block trackers and ads:", menu);
    auto hint = [](const char* name, const char* text) {
        auto* view = new BStringView(name, text);
        view->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
        return view;
    };
    fHint = hint("content-blocking-hint", "");
    fStatus = new BStringView("content-blocking-status", "");
    fDetails = hint("content-blocking-details", "");
    fUpdate = new BButton("content-blocking-update", "Update Now", new BMessage(kUpdate));
    fSites = new BColumnListView("content-blocking-sites", B_NAVIGABLE, B_FANCY_BORDER, true);
    fSites->AddColumn(new BStringColumn("Site", 440, 80, 800, B_TRUNCATE_MIDDLE), 0);
    fSites->SetSelectionMessage(new BMessage(kSiteSelected));
    fSites->SetSelectionMode(B_SINGLE_SELECTION_LIST);
    fSites->SetSortingEnabled(false);
    fSites->SetExplicitMinSize(BSize(470, 70));
    fSiteInput = new BTextControl("content-blocking-site", "Site:", "", new BMessage(kSiteAdd));
    fSiteInput->SetModificationMessage(new BMessage(kSiteEdited));
    fSiteAdd = new BButton("content-blocking-add", "Add", new BMessage(kSiteAdd));
    fSiteAdd->SetEnabled(false);
    fSiteRemove = new BButton("content-blocking-remove", "Remove", new BMessage(kSiteRemove));
    fSiteRemove->SetEnabled(false);
    BLayoutBuilder::Group<>(this)
        .AddGroup(B_HORIZONTAL, 0)
            .Add(fLevel)
            .AddGlue()
        .End()
        .Add(fHint)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fStatus)
            .AddGlue()
            .Add(fUpdate)
        .End()
        .Add(fDetails)
        .AddStrut(2)
        .Add(new BStringView("content-blocking-sites-title", "Sites where blocking is off:"))
        .Add(fSites)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fSiteInput)
            .Add(fSiteAdd)
            .Add(fSiteRemove)
        .End()
        .Add(hint("content-blocking-sites-hint", "Pages of these sites load everything: add a site that does not work."));
}

ContentBlockerPreferences::~ContentBlockerPreferences() = default;

void ContentBlockerPreferences::AttachedToWindow()
{
    BGroupView::AttachedToWindow();
    fLevel->Menu()->SetTargetForItems(this);
    fUpdate->SetTarget(this);
    fSites->SetTarget(this);
    fSiteInput->SetTarget(this);
    fSiteAdd->SetTarget(this);
    fSiteRemove->SetTarget(this);
    ShowStatus();
    BMessage refresh(kRefresh);
    fRefresh = std::make_unique<BMessageRunner>(BMessenger(this), &refresh, 1000000);
}

void ContentBlockerPreferences::DetachedFromWindow()
{
    fRefresh.reset();
    BGroupView::DetachedFromWindow();
}

void ContentBlockerPreferences::ShowStatus()
{
    auto& service = ContentBlockerService::Shared();
    const auto status = service.CurrentStatus();
    const std::string level = contentblocker::LevelName(status.level);
    for (int32 i = 0; auto* item = fLevel->Menu()->ItemAt(i); ++i)
        if (item->Message() && level == item->Message()->GetString("level", "") && !item->IsMarked()) item->SetMarked(true);
    fHint->SetText(LevelHint(status.level));
    std::string text, details;
    if (!status.activity.empty())
        text = status.activity;
    else if (status.level == Level::Off)
        text = "";
    else if (status.active)
        text = Count(status.networkRules + status.hidingRules) + " rules in use";
    else
        text = "The lists are not in use yet.";
    std::string titles;
    int64 updated = 0;
    for (const auto& list : status.lists) {
        titles += (titles.empty() ? "" : ", ") + list.title;
        updated = std::max(updated, list.updated);
    }
    details = "Lists: " + titles + (updated ? ", updated " + When(updated) : " (built into Summit)") + ".";
    if (!status.error.empty()) details = status.error;
    fStatus->SetText(text.c_str());
    fDetails->SetText(details.c_str());
    fUpdate->SetEnabled(status.activity.empty());
    const auto sites = service.SitesOff();
    const std::vector<std::string> entries(sites.begin(), sites.end());
    if (entries != fSiteEntries) {
        fSites->Clear();
        fSiteEntries = entries;
        for (const auto& site : fSiteEntries) {
            auto* row = new BRow();
            row->SetField(new BStringField(site.c_str()), 0);
            fSites->AddRow(row);
        }
        fSiteRemove->SetEnabled(false);
    }
}

void ContentBlockerPreferences::AddSite()
{
    const std::string site = CrossSiteCookieSite(fSiteInput->Text());
    if (site.empty()) return;
    BMessage change(kSitePermissionChange);
    change.AddString("permission", "content-blocker");
    change.AddString("origin", site.c_str());
    change.AddInt32("state", 0);
    fOwner.SendMessage(&change);
    fSiteInput->SetText("");
    fSiteAdd->SetEnabled(false);
}

void ContentBlockerPreferences::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kLevelChosen: {
        BMessage changed(kPreferencesChanged);
        changed.AddString("content_blocking", message->GetString("level", "standard"));
        fOwner.SendMessage(&changed);
        if (auto level = contentblocker::ParseLevel(message->GetString("level", ""))) fHint->SetText(LevelHint(*level));
        break;
    }
    case kUpdate:
        ContentBlockerService::Shared().UpdateNow();
        fUpdate->SetEnabled(false);
        fStatus->SetText("Updating the lists…");
        break;
    case kRefresh:
        ShowStatus();
        break;
    case kSiteEdited:
        fSiteAdd->SetEnabled(!CrossSiteCookieSite(fSiteInput->Text()).empty());
        break;
    case kSiteAdd:
        AddSite();
        break;
    case kSiteSelected:
        fSiteRemove->SetEnabled(fSites->CurrentSelection() != nullptr);
        break;
    case kSiteRemove: {
        auto* row = fSites->CurrentSelection();
        const auto index = row ? fSites->IndexOf(row) : -1;
        if (index < 0 || static_cast<size_t>(index) >= fSiteEntries.size()) break;
        BMessage change(kSitePermissionChange);
        change.AddString("permission", "content-blocker");
        change.AddString("origin", fSiteEntries[index].c_str());
        change.AddInt32("state", -1);
        fOwner.SendMessage(&change);
        break;
    }
    default:
        BGroupView::MessageReceived(message);
    }
}
} // namespace summit
