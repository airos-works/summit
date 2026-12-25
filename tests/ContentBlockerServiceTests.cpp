// ContentBlockerService on a fake engine (#346): what the shared service asks
// of a platform (air/OS, Android) when it starts. Separate processes, as starts
// of the browser (the service is a singleton that starts once):
//   summit_content_blocker_service_tests RESOURCES STATE first
//     a fresh profile: the built-in lists are converted and compiled, and the
//     compiled lists are put in use; Off takes them out of use.
//   summit_content_blocker_service_tests RESOURCES STATE second
//     the same profile again: the lists compiled before are looked up and put
//     in use, and nothing is compiled.
//   summit_content_blocker_service_tests RESOURCES STATE start-off
//     the cached profile starts with blocking off, opens a private session,
//     then enables Aggressive.
//   summit_content_blocker_service_tests RESOURCES STATE race
//     change settings during a list read and a download.
//   summit_content_blocker_service_tests RESOURCES STATE prepared
//     a new profile beside STATE starts with copies of STATE's compiled lists
//     (Windows Setup's, #599): nothing compiled, its pages wait until they are
//     in use (ListsReady), and a compile cut short in its store is removed.
//   summit_content_blocker_service_tests RESOURCES STATE damaged
//     the same with a list damaged behind its header: compiled again (#802).
//   summit_content_blocker_service_tests RESOURCES STATE updated
//     a profile whose compiled lists an update left in the old folder starts
//     with copies of STATE's; the user's own filters, added list and choices
//     are kept, and compiled right after.
//   summit_content_blocker_service_tests RESOURCES STATE too-large|refused|ends|after-end
//     lists that need more memory than there is (#1000), in a profile beside
//     STATE with an added list: the device's limit leaves that list out; an
//     engine that refuses it gets the others; the process ends during the
//     compile, and the next start does not try the same lists again, until
//     the list is turned off and on.
// RESOURCES is resources/content-blocker; STATE a directory the test owns.

#include "core/ContentBlockerService.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <thread>

using namespace summit;
namespace fs = std::filesystem;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

struct Record {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<std::string> compiled, lookedUp, removed;
    std::vector<std::vector<std::string>> active;
    std::vector<std::string> fetched;
    std::map<std::string, size_t> reads;
    std::vector<std::string> hosts;
    size_t publications = 0, leftoverChecks = 0;
    std::atomic<size_t> announced = 0;
    bool holdCompile = false, holdLookUp = false;
    bool ownFilter = false, addedList = false;
    bool refuseAdded = false, endAtAdded = false;
    bool defer = false, stallRead = false, reading = false, downloading = false, timedOut = false;
};

// The engine's side: compiles into a marker file per list (the source's size
// as the compiled size) and answers later on a thread of its own, as an engine
// answers on its main thread.
class FakePlatform final : public ContentBlockerPlatform {
public:
    FakePlatform(fs::path resources, Record& record) : fResources(std::move(resources)), fRecord(record) { }

    bool Supported() const override { return true; }

    void Compile(const std::string& store, const std::string& identifier, const std::string& sourcePath, uint64_t request) override
    {
        {
            std::lock_guard lock(fRecord.lock);
            fRecord.compiled.push_back(identifier);
            fRecord.changed.notify_all();
        }
        std::thread([=, &record = fRecord] {
            {
                std::unique_lock lock(record.lock);
                if (!record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return !record.holdCompile; }))
                    record.timedOut = true;
            }
            std::error_code code;
            const auto size = fs::file_size(sourcePath, code);
            bool added = false, refused = false;
            {
                std::ifstream in(sourcePath, std::ios::binary);
                std::stringstream text;
                text << in.rdbuf();
                std::lock_guard lock(record.lock);
                if (text.view().find("zqownfilter") != std::string_view::npos) record.ownFilter = true;
                added = text.view().find("zqaddedlist") != std::string_view::npos;
                if (added && record.endAtAdded) std::_Exit(0); // As when the system ends Summit.
                refused = added && record.refuseAdded;
                if (added && !refused) record.addedList = true;
                record.changed.notify_all();
            }
            if (refused) {
                ContentBlockerService::Shared().EngineAnswered(request, "too large", 0, 0);
                return;
            }
            std::ofstream(fs::path(store) / ("ContentRuleList-" + identifier)) << size;
            ContentBlockerService::Shared().EngineAnswered(request, code ? "no source" : "", code ? 0 : int64_t(size), 0.01);
        }).detach();
    }

    void LookUp(const std::string& store, const std::string& identifier, uint64_t request) override
    {
        {
            std::lock_guard lock(fRecord.lock);
            fRecord.lookedUp.push_back(identifier);
            fRecord.changed.notify_all();
        }
        std::thread([=, &record = fRecord] {
            {
                std::unique_lock lock(record.lock);
                if (!record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return !record.holdLookUp; }))
                    record.timedOut = true;
            }
            const bool found = fs::exists(fs::path(store) / ("ContentRuleList-" + identifier));
            ContentBlockerService::Shared().EngineAnswered(request, found ? "" : "not found", 0, 0);
        }).detach();
    }

    void Remove(const std::string& store, const std::string& identifier) override
    {
        std::error_code code;
        fs::remove(fs::path(store) / ("ContentRuleList-" + identifier), code);
        std::lock_guard lock(fRecord.lock);
        fRecord.removed.push_back(identifier);
    }

    void SetActive(const std::vector<std::string>& identifiers) override
    {
        std::lock_guard lock(fRecord.lock);
        fRecord.active.push_back(identifiers);
        fRecord.changed.notify_all();
    }

    bool UncloaksTrackers() const override { return true; }
    bool TrackerHostsAfterFirstLoad() const override { return fRecord.defer; }
    void TrackerHostsFollow() override { ++fRecord.announced; }
    void SetCloakedTrackerHosts(const std::vector<std::string>& hosts) override
    {
        std::lock_guard lock(fRecord.lock);
        fRecord.hosts = hosts;
        ++fRecord.publications;
        fRecord.changed.notify_all();
    }

    // As Android's assets: NAME.txt, .json or .js.
    std::string BuiltInText(const std::string& name) override
    {
        {
            std::unique_lock lock(fRecord.lock);
            ++fRecord.reads[name];
            if (name == "easylist" && fRecord.stallRead) {
                fRecord.reading = true;
                fRecord.changed.notify_all();
                if (!fRecord.changed.wait_for(lock, std::chrono::seconds(10), [&] { return !fRecord.stallRead; }))
                    fRecord.timedOut = true;
            }
        }
        for (const char* extension : { ".txt", ".json", ".js" }) {
            std::ifstream file(fResources / (name + extension), std::ios::binary);
            if (!file) continue;
            std::ostringstream text;
            text << file.rdbuf();
            return text.str();
        }
        return { };
    }

    std::vector<std::string> Languages() override { return { "en" }; }
    fs::path PreparedLists() const override { return fPrepared; }
    std::string StoreName() const override { return fStore; }
    bool LinkPrepared() const override { return fLink; }
    void RemoveLeftovers() override
    {
        std::lock_guard lock(fRecord.lock);
        ++fRecord.leftoverChecks;
    }
    uint64_t LargestListText() const override { return fLargest; }
    uint64_t fLargest = 0;
    fs::path fPrepared;
    std::string fStore = "Store";
    bool fLink = false;

    Download Fetch(const std::string& url, const std::string&, const std::string&, bool, const std::atomic<bool>&, std::string& error) override
    {
        std::unique_lock lock(fRecord.lock);
        fRecord.fetched.push_back(url);
        if (url == "https://lists.example/custom") {
            fRecord.downloading = true;
            fRecord.changed.notify_all();
            if (!fRecord.changed.wait_for(lock, std::chrono::seconds(10), [&] { return !fRecord.downloading; }))
                fRecord.timedOut = true;
            return { 200, "||download.example^\n", "", "" };
        }
        error = "offline (test)";
        return { };
    }

private:
    fs::path fResources;
    Record& fRecord;
};

// A group compiled again takes the other of its two names, "summit-b-hiding"
// after "summit-hiding" (#1000): the same list.
bool Has(const std::vector<std::string>& lists, const std::string& prefix)
{
    for (const auto& list : lists) {
        if (list.starts_with(prefix)) return true;
        const size_t other = list.find("-b-");
        if (other != std::string::npos && (list.substr(0, other) + list.substr(other + 2)).starts_with(prefix)) return true;
    }
    return false;
}

// Each group is put in use as soon as it is ready (the trackers first, the
// cookie notices last): every default group's lists are in use.
bool Complete(const std::vector<std::string>& lists)
{
    return (Has(lists, "summit-network-") || Has(lists, "summit-b-network-")) && (Has(lists, "summit-hiding") || Has(lists, "summit-b-hiding")) && Has(lists, "summit-cname-network-")
        && Has(lists, "summit-cookies-network-") && Has(lists, "summit-cookies-hiding") && Has(lists, "summit-annoyances-network-");
}

// The set of lists in use, once a complete one (or, withLists false, an empty
// one) came after the given count of sets.
bool WaitForActive(Record& record, bool withLists, size_t after, std::chrono::seconds timeout, std::vector<std::string>& lists)
{
    std::unique_lock lock(record.lock);
    const bool came = record.changed.wait_for(lock, timeout, [&] {
        return record.active.size() > after && (withLists ? Complete(record.active.back()) : record.active.back().empty());
    });
    if (came) lists = record.active.back();
    return came;
}

void CheckHosts(Record& record, const fs::path& resources, bool deferred)
{
    auto& service = ContentBlockerService::Shared();
    // Wait through the key check of the last group, so a second read
    // during validation would be observed too.
    const auto checked = [&] {
        for (const auto& state : service.Lists())
            if (state.list.name == contentblocker::kEmbedsList) return state.rules != 0;
        return false;
    };
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!checked() && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    Expect(checked(), "warm list metadata ready");
    if (deferred) {
        {
            std::lock_guard lock(record.lock);
            Expect(record.publications == 0, "no tracker hosts before the first page");
        }
        service.PageLoadStarted();
    }
    std::vector<std::string> texts;
    std::unique_lock lock(record.lock);
    Expect(record.announced == (deferred ? 1u : 0u), "the engine is told once that the tracker hosts follow");
    Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return record.publications != 0; }), "tracker hosts sent");
    for (const auto& list : contentblocker::Catalogue()) {
        if (!list.defaultOn || !list.bundled) continue;
        const auto group = contentblocker::GroupOf(list.category);
        const bool tracker = group == contentblocker::Group::Main || group == contentblocker::Group::Cname;
        Expect(record.reads[list.name] == (deferred && tracker ? 2 : 1), "warm reads of " + list.name);
        if (tracker) {
            std::ifstream file(resources / (list.name + ".txt"), std::ios::binary);
            texts.emplace_back(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
    }
    Expect(record.hosts == contentblocker::BlockedHosts({ texts.begin(), texts.end() }), "all and only Main and Cname tracker hosts");
    lock.unlock();
    Expect(service.WhyBlocked("https://google-analytics.com/a", "summit-network-1").list == "easyprivacy", "warm host index");
}

void CheckRace(Record& record, const fs::path& state)
{
    auto& service = ContentBlockerService::Shared();
    record.stallRead = true;
    service.Start(state, contentblocker::Level::Standard);
    std::unique_lock lock(record.lock);
    Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return record.reading; }), "warm read in progress");
    lock.unlock();
    Expect(service.CurrentStatus().active, "compiled protection active while a list read is stalled");
    service.SetMyFilters("||mine.example^\n");
    lock.lock();
    record.stallRead = false;
    record.changed.notify_all();
    Expect(record.changed.wait_for(lock, std::chrono::seconds(60), [&] { return record.publications > 0; }), "rebuilt after edit");
    Expect(record.publications == 1 && Has(record.compiled, "summit-network-"), "discarded stale read and compiled My filters");
    lock.unlock();
    std::string error;
    const auto custom = service.AddList("https://lists.example/custom", error);
    Expect(!custom.empty(), "custom download scheduled");
    lock.lock();
    Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return record.downloading; }), "download in progress");
    lock.unlock();
    const auto path = state / "local.txt";
    std::ofstream(path) << "||local.example^\n";
    const auto file = service.AddListFile(path, error);
    service.SetListEnabled("easyprivacy", false);
    const auto temporary = state / "my-filters.txt.new";
    fs::create_directory(temporary);
    Expect(!service.AddMyFilter("example.com##.promo"), "report a failed picker save");
    Expect(service.MyFilters() == "||mine.example^\n", "failed save preserves existing rules");
    fs::remove(temporary);
    Expect(service.AddMyFilter("@@||except.example^$document"), "save succeeds after retry");
    lock.lock();
    record.downloading = false;
    record.changed.notify_all();
    Expect(record.changed.wait_for(lock, std::chrono::seconds(60), [&] { return record.publications > 1; }), "updated lists indexed");
    Expect(!record.timedOut, "settings and status stayed responsive during reads and downloads");
    for (const auto* host : { "local.example", "download.example" })
        Expect(std::binary_search(record.hosts.begin(), record.hosts.end(), host), std::string("tracker hosts include ") + host);
    lock.unlock();
    Expect(!file.empty() && service.WhyBlocked("https://local.example/a", "summit-network-1").list == file, "file list identified");
    Expect(service.WhyBlocked("https://download.example/a", "summit-network-1").list == custom, "downloaded list identified");
    Expect(service.WhyBlocked("https://google-analytics.com/a", "summit-network-1").list != "easyprivacy", "disabled list removed");
    Expect(service.MyFilters() == "||mine.example^\n@@||except.example^$document\n", "both edits preserved");
    // Update for one list: fetched at once, though it is not due, and alone.
    lock.lock();
    record.fetched.clear();
    lock.unlock();
    service.UpdateNow(custom);
    lock.lock();
    Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return record.downloading; }), "a list updated by hand before it is due");
    Expect(record.fetched == std::vector<std::string> { "https://lists.example/custom" }, "only the list that was asked for");
    // Two more asked for meanwhile: both are fetched next, not the last alone.
    record.fetched.clear();
    lock.unlock();
    service.UpdateNow("easylist");
    service.UpdateNow(custom);
    lock.lock();
    record.downloading = false;
    record.changed.notify_all();
    Expect(record.changed.wait_for(lock, std::chrono::seconds(60), [&] { return record.downloading; }), "the last list asked for meanwhile");
    Expect(record.fetched.size() > 1 && record.fetched.back() == "https://lists.example/custom"
        && std::count(record.fetched.begin(), record.fetched.end(), record.fetched.back()) == 1, "the first list asked for meanwhile");
    record.downloading = false;
    record.changed.notify_all();
    lock.unlock();
    service.Stop();
}
// What a compile ahead leaves (#747): the groups' keys, and the lists without
// their source, in the engine's file format.
void CheckFinishPrepared(const fs::path& folder)
{
    std::error_code code;
    fs::remove_all(folder, code);
    fs::create_directories(folder / "Store");
    fs::create_directories(folder / "Lists");
    const auto write = [](const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; };
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string { std::istreambuf_iterator<char>(in), { } };
    };
    const auto list = [](uint64_t source, uint64_t actions, uint64_t rest) {
        std::string file(4, '\0');
        file[0] = 22;
        for (uint64_t size : { source, actions, rest, uint64_t(0), uint64_t(0), uint64_t(0), uint64_t(0) })
            for (int byte = 0; byte < 8; ++byte) file += static_cast<char>(size >> (8 * byte));
        file += std::string(4, '\0') + std::string(source, 's') + std::string(actions, 'a') + std::string(rest, 'r');
        return file;
    };
    write(folder / "settings.json", R"({"groups":{"summit":{"key":"k","identifiers":["one"]}},"choices":{"x":true}})");
    write(folder / "my-filters.txt", "x");
    write(folder / "Store" / "ContentRuleList-one", list(1000, 20, 300));
    write(folder / "Store" / "ContentRuleList-odd", "not a list");
    write(folder / "Store" / "ContentRuleListab.tmp", "x");
    Expect(ContentBlockerService::FinishPrepared(folder), "finish: usable");
    Expect(read(folder / "Store" / "ContentRuleList-one") == list(0, 20, 300), "finish: the source dropped, the rest as it was");
    Expect(read(folder / "Store" / "ContentRuleList-odd") == "not a list", "finish: an unknown file left alone");
    Expect(!fs::exists(folder / "Store" / "ContentRuleListab.tmp") && !fs::exists(folder / "Lists") && !fs::exists(folder / "my-filters.txt"), "finish: nothing else kept");
    const auto settings = read(folder / "settings.json");
    Expect(settings.find("groups") != std::string::npos && settings.find("choices") == std::string::npos, "finish: only the groups");
    Expect(settings.find("ContentRuleList-one") != std::string::npos, "finish: a hash for each file");
    Expect(ContentBlockerService::FinishPrepared(folder) && read(folder / "Store" / "ContentRuleList-one") == list(0, 20, 300), "finish: twice changes nothing");
    write(folder / "settings.json", "{}");
    Expect(!ContentBlockerService::FinishPrepared(folder), "finish: nothing compiled");
    fs::remove_all(folder, code);
}
// A new profile with the lists compiled ahead (Windows Setup, #599).
// Prepared lists are linked where the platform says so, else copied (#797).
void CheckLinkPrepared(Record& record)
{
    const auto root = fs::temp_directory_path() / ("summit-link-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto file = root / "prepared" / "Store" / "ContentRuleList-one";
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "one";
    std::ofstream(root / "prepared" / "settings.json") << "{}";
    const auto read = [](const fs::path& path) {
        std::ifstream in(path);
        return std::string(std::istreambuf_iterator<char>(in), { });
    };
    FakePlatform platform(root, record);
    platform.fPrepared = root / "prepared";
    // Not every file system or sandbox has hard links (Haiku's BFS, Android's
    // app folders): a list is copied there.
    std::error_code code;
    fs::create_hard_link(file, root / "probe", code);
    const bool links = !code;
    std::string settings;
    for (bool link : { false, true }) {
        const auto store = root / (link ? "linked" : "copied");
        fs::create_directories(store);
        // Left by a start that was cut short.
        std::ofstream(store / "ContentRuleList-one") << "older";
        platform.fLink = link;
        Expect(platform.InstallPrepared(store, settings) && settings == "{}", "link: installed");
        Expect(read(store / "ContentRuleList-one") == "one", "link: the prepared list");
        Expect(fs::equivalent(file, store / "ContentRuleList-one") == (link && links), link && links ? "link: one file" : "link: a file of its own");
        // Again over the link itself, as after a second start cut short.
        Expect(platform.InstallPrepared(store, settings) && read(file) == "one", "link: twice");
        std::ofstream(store / "new") << "newer";
        fs::rename(store / "new", store / "ContentRuleList-one");
        Expect(read(store / "ContentRuleList-one") == "newer" && read(file) == "one", "link: a new list leaves the prepared one alone");
    }
    fs::remove_all(root, code);
}

void CheckPrepared(Record& record, FakePlatform& platform, const fs::path& state)
{
    auto& service = ContentBlockerService::Shared();
    const auto profile = fs::path(state.string() + "-prepared");
    std::error_code code;
    fs::remove_all(profile, code);
    fs::create_directories(profile / "Store");
    // A compile a quit cut short: the engine's temporary file in the store.
    // Windows' name, then the one on POSIX systems (#904).
    const std::array cutShort { profile / "Store" / "ContentRuleListab12cd34.tmp", profile / "Store" / "ContentRuleList-GsKowC" };
    for (const auto& file : cutShort) std::ofstream(file) << std::string(64, '\xff');
    platform.fPrepared = state;
    Expect(service.ListsReady(), "prepared: ready before the start (nothing to wait for)");
    record.holdLookUp = true;
    const auto started = std::chrono::steady_clock::now();
    service.Start(profile, contentblocker::Level::Standard);
    Expect(!service.ListsReady(), "prepared: pages wait from the start");
    {
        std::unique_lock lock(record.lock);
        Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return !record.lookedUp.empty(); }), "prepared: looked up");
        Expect(!service.ListsReady(), "prepared: pages wait while the lists are looked up");
        record.holdLookUp = false;
        record.changed.notify_all();
    }
    const auto until = started + std::chrono::seconds(30);
    while (!service.ListsReady() && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    Expect(service.ListsReady(), "prepared: lists ready");
    std::vector<std::string> lists;
    {
        std::lock_guard lock(record.lock);
        // The prepared profile has click to load on. Where that is not the
        // default, its group is left out (#802).
        auto active = record.active.empty() ? std::vector<std::string>() : record.active.back();
        const bool embeds = contentblocker::FindList(contentblocker::kEmbedsList)->defaultOn;
        Expect(Has(active, "summit-annoyances-network-") == embeds, "prepared: only groups with a list that is on");
        Expect(fs::exists(profile / "Store" / "ContentRuleList-summit-annoyances-network-1") == embeds, "prepared: no file of a group left out");
        if (!embeds) active.push_back("summit-annoyances-network-1");
        Expect(Complete(active), "prepared: every other group in use when ready");
        if (!record.active.empty()) lists = record.active.back();
        Expect(record.compiled.empty(), "prepared: nothing compiled");
        for (const auto& list : lists)
            Expect(std::find(record.lookedUp.begin(), record.lookedUp.end(), list) != record.lookedUp.end(), "prepared: " + list + " looked up");
    }
    std::printf("prepared: %zu lists in use after %.3f s\n", lists.size(), seconds);
    for (const auto& file : cutShort)
        Expect(!fs::exists(file), "prepared: the cut-short compile " + file.filename().string() + " removed");
    for (const auto& list : lists)
        Expect(fs::exists(profile / "Store" / ("ContentRuleList-" + list)), "prepared: " + list + " copied");
    std::string settings;
    {
        std::ifstream in(profile / "settings.json");
        std::stringstream text;
        text << in.rdbuf();
        settings = text.str();
    }
    Expect(settings.find("\"groups\"") != std::string::npos && settings.find("\"summit-embeds\": true") == std::string::npos
            && settings.find("\"summit-embeds\":true") == std::string::npos,
        "prepared: the groups saved, not the prepared profile's choices");
    Expect(!record.timedOut, "prepared: no wait timed out");
    service.Stop();
}

// Prepared lists of which one is damaged behind its header: the engine would
// not notice (#802).
void CheckDamagedPrepared(Record& record, FakePlatform& platform, const fs::path& state)
{
    const fs::path prepared = state.string() + "-damaged", profile = state.string() + "-damaged-profile";
    std::error_code code;
    fs::remove_all(prepared, code);
    fs::remove_all(profile, code);
    fs::copy(state, prepared, fs::copy_options::recursive);
    fs::create_directories(profile / "Store");
    Expect(ContentBlockerService::FinishPrepared(prepared), "damaged: prepared");
    const auto list = prepared / "Store" / "ContentRuleList-summit-cookies-hiding";
    Expect(fs::exists(list) && fs::file_size(list) > 0, "damaged: the list is there");
    {
        std::fstream file(list, std::ios::binary | std::ios::in | std::ios::out);
        file.seekg(-1, std::ios::end);
        const char last = static_cast<char>(file.get());
        file.seekp(-1, std::ios::end);
        file.put(static_cast<char>(last ^ 0x20));
    }
    platform.fPrepared = prepared;
    auto& service = ContentBlockerService::Shared();
    service.Start(profile, contentblocker::Level::Standard);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!service.ListsReady() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    Expect(service.ListsReady(), "damaged: lists ready");
    {
        // Compared once pages load, and compiled while the lists are in use.
        std::unique_lock lock(record.lock);
        Expect(record.compiled.empty(), "damaged: nothing holds the first page up");
        Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return Has(record.compiled, "summit-cookies-hiding"); }), "damaged: noticed");
    }
    std::this_thread::sleep_for(std::chrono::seconds(1));
    {
        std::lock_guard lock(record.lock);
        Expect(Has(record.compiled, "summit-cookies-hiding"), "damaged: compiled again");
        Expect(!Has(record.compiled, "summit-network-"), "damaged: only its group");
        Expect(!record.active.empty() && Has(record.active.back(), "summit-cookies-hiding") && Has(record.active.back(), "summit-network-"), "damaged: every group in use after it");
        for (const auto& active : record.active)
            if (!active.empty()) Expect(Has(active, "summit-cookies-hiding"), "damaged: in use meanwhile");
    }
    service.Stop();
    fs::remove_all(prepared, code);
    fs::remove_all(profile, code);
}

void CheckUpdated(Record& record, FakePlatform& platform, const fs::path& state)
{
    auto& service = ContentBlockerService::Shared();
    const auto profile = fs::path(state.string() + "-updated");
    std::error_code code;
    fs::remove_all(profile, code);
    fs::create_directories(profile / "Lists");
    fs::create_directories(profile / "Store");
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    };
    std::ofstream(profile / "Store" / "ContentRuleList-summit-network-1") << "old";
    std::ofstream(profile / "my-filters.txt", std::ios::binary) << "/zqownfilter-banner.js\n";
    std::ofstream(profile / "Lists" / "custom-1.txt") << "! Title: Added\n/zqaddedlist-banner.js\n";
    std::string choices;
    for (const auto& list : contentblocker::Catalogue())
        if (contentblocker::GroupOf(list.category) == contentblocker::Group::CookieNotices) choices += (choices.empty() ? "\"" : ",\"") + list.name + "\":false";
    std::ofstream(profile / "settings.json") << R"({"version":2,"lastCheck":"x","lists":{"x":{"etag":5}},"groups":{"summit":{"key":"old","networkRules":"many","identifiers":["summit-network-1","summit-hiding"]},"summit-cname":{"key":"old","identifiers":["summit-cname-network-1"]},"summit-cookies":{"key":"old","identifiers":["summit-cookies-network-1","summit-cookies-hiding"]}},"custom":[{"name":"custom-1","title":"Added","url":5,"enabled":"yes","file":true}],"choices":{)" << choices << "}}";
    platform.fPrepared = state;
    platform.fStore = "Compiled";
    record.holdCompile = true;
    service.Start(profile, contentblocker::Level::Standard);
    const auto own = [&] { return !record.active.empty() && Has(record.active.back(), "summit-own-"); };
    {
        std::unique_lock lock(record.lock);
        Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return !record.compiled.empty(); }), "updated: something compiled");
        Expect(Has(record.compiled, "summit-own-") && !record.active.empty() && Has(record.active.back(), "summit-network-"), "updated: the user's filters and added list first, the package's lists in use meanwhile");
        Expect(!service.ListsReady(), "updated: pages wait for the user's filters");
        record.holdCompile = false;
        record.changed.notify_all();
        Expect(record.changed.wait_for(lock, std::chrono::seconds(30), own), "updated: the user's filters in use");
        Expect(record.ownFilter && record.addedList && Has(record.active.back(), "summit-network-"), "updated: with the added list, beside the package's lists");
        // What is compiled next is the profile's own lists.
        record.holdCompile = true;
        record.ownFilter = record.addedList = false;
        record.compiled.clear();
    }
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!service.ListsReady() && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    Expect(service.ListsReady(), "updated: ready with the package's lists");
    {
        std::unique_lock lock(record.lock);
        Expect(!record.active.empty() && Has(record.active.back(), "summit-network-") && Has(record.active.back(), "summit-hiding"), "updated: the package's lists in use");
        // Each saved group was looked for, not only the first missing one.
        for (const char* group : { "summit-network-1", "summit-cname-network-1", "summit-cookies-network-1" })
            Expect(Has(record.lookedUp, group), std::string("updated: ") + group + " looked for");
        Expect(!record.active.empty() && !Has(record.active.back(), "summit-cookies-"), "updated: not the group that is turned off");
    }
    // At once, not after the start's usual delay (15 s). Timed to the start of
    // the conversion: with the sanitizers that alone can take ten seconds.
    bool begun = false;
    for (const auto soon = std::chrono::steady_clock::now() + std::chrono::seconds(10); !begun && std::chrono::steady_clock::now() < soon;) {
        begun = !service.CurrentStatus().activity.empty();
        if (!begun) {
            std::lock_guard lock(record.lock);
            begun = !record.compiled.empty();
        }
        if (!begun) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    Expect(begun, "updated: the profile's own lists converted at once");
    {
        std::unique_lock lock(record.lock);
        Expect(record.changed.wait_for(lock, std::chrono::seconds(60), [&] { return !record.compiled.empty(); }), "updated: the profile's own lists compiled");
        Expect(Has(record.active.back(), "summit-network-") && own(), "updated: the package's lists and the user's filters in use during the compile");
        record.holdCompile = false;
        record.changed.notify_all();
    }
    Expect(!fs::exists(profile / "Compiled" / "ContentRuleList-summit-cookies-network-1"), "updated: no file of the group that is turned off");
    {
        std::unique_lock lock(record.lock);
        Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return record.ownFilter && record.addedList && Has(record.compiled, "summit-csp"); }), "updated: the user's filters and added list compiled");
        const size_t sets = record.active.size();
        Expect(record.changed.wait_for(lock, std::chrono::seconds(30), [&] { return record.active.size() > sets || !Has(record.lookedUp, "summit-csp"); }), "updated: then in use");
        Expect(record.changed.wait_for(lock, std::chrono::seconds(60), [&] { return !own(); }), "updated: the user's filters by themselves dropped once all is compiled");
        Expect(Has(record.active.back(), "summit-network-") && Has(record.active.back(), "summit-csp"), "updated: the profile's own lists in use after it");
    }
    service.Stop();
    for (const auto& entry : fs::directory_iterator(profile / "Compiled"))
        Expect(entry.path().filename().string().rfind("ContentRuleList-summit-own-", 0) != 0, "updated: no file of theirs left");
    Expect(read(profile / "settings.json").find("summit-own") == std::string::npos, "updated: not in the settings either");
    const auto settings = read(profile / "settings.json");
    Expect(settings.find("custom-1") != std::string::npos && settings.find(": false") != std::string::npos, "updated: the added list and the choices kept");
    Expect(read(profile / "my-filters.txt") == "/zqownfilter-banner.js\n" && read(profile / "Lists" / "custom-1.txt").find("zqaddedlist") != std::string::npos, "updated: the user's files untouched");
    Expect(read(profile / "Store" / "ContentRuleList-summit-network-1") == "old" && read(profile / "Compiled" / "ContentRuleList-summit-network-1") != "old", "updated: the old folder not used");
    Expect(!record.timedOut, "updated: no wait timed out");
}

// Lists that need more memory than there is (#1000).
void CheckLimits(Record& record, FakePlatform& platform, const fs::path& profile, const std::string& phase)
{
    if (phase != "after-end") {
        fs::remove_all(profile);
        fs::create_directories(profile / "Lists");
        std::ofstream(profile / "settings.json") << R"({"choices":{"summit-embeds":true},"custom":[{"name":"custom-1","title":"Added","url":"","enabled":true,"file":true}]})";
        std::ofstream list(profile / "Lists" / "custom-1.txt");
        list << "! Title: Added\n";
        for (int i = 0; i < 2000; ++i) list << "/zqaddedlist-banner" << i << ".js\n";
    }
    auto& service = ContentBlockerService::Shared();
    auto leftOut = [&] {
        for (const auto& state : service.Lists())
            if (state.list.name == "custom-1") return state.leftOut;
        return std::string("no such list");
    };
    auto othersLeftOut = [&] {
        size_t count = 0;
        for (const auto& state : service.Lists()) count += state.list.name != "custom-1" && !state.leftOut.empty();
        return count;
    };
    // The store holds the lists in use and nothing else.
    auto storeIs = [&](std::vector<std::string> lists) {
        std::vector<std::string> files;
        for (const auto& entry : fs::directory_iterator(profile / "Store")) files.push_back(entry.path().filename().string().substr(std::string("ContentRuleList-").size()));
        std::sort(files.begin(), files.end());
        std::sort(lists.begin(), lists.end());
        return files == lists;
    };
    auto idle = [&] {
        for (int i = 0; i < 600 && !service.CurrentStatus().activity.empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    };
    platform.fLargest = phase == "too-large" ? 1 : 0;
    record.refuseAdded = phase == "refused";
    record.endAtAdded = phase == "ends";
    service.Start(profile, contentblocker::Level::Standard);
    std::vector<std::string> lists;
    Expect(WaitForActive(record, true, 0, std::chrono::seconds(300), lists), phase + ": the other lists are in use");
    if (phase == "ends") {
        Expect(false, "ends: the process ended before");
        return;
    }
    idle();
    Expect(!record.addedList, phase + ": the list that is left out is not compiled");
    Expect(leftOut().find(phase == "too-large" ? "memory" : "could not be prepared") != std::string::npos, phase + ": the reason is told: " + leftOut());
    Expect(!othersLeftOut(), phase + ": no list that is on from the start is left out");
    Expect(service.CurrentStatus().active && service.CurrentStatus().networkRules > 10000, phase + ": status");
    Expect(storeIs(lists), phase + ": only the lists in use are in the store");
    if (phase == "after-end") {
        // Turned off and on: the user asks for another try.
        const size_t compiled = record.compiled.size(), before = record.active.size();
        service.SetListEnabled("custom-1", false);
        idle();
        Expect(record.compiled.size() == compiled, "after-end: turning it off compiles nothing");
        service.SetListEnabled("custom-1", true);
        {
            std::unique_lock lock(record.lock);
            Expect(record.changed.wait_for(lock, std::chrono::seconds(120), [&] { return record.addedList && record.active.size() > before && Complete(record.active.back()); }), "after-end: turned on again, it is compiled");
        }
        idle();
        Expect(leftOut().empty(), "after-end: and in use: " + leftOut());
        std::lock_guard lock(record.lock);
        lists = record.active.back();
        Expect(Complete(lists) && std::any_of(lists.begin(), lists.end(), [](const auto& list) { return list == "summit-b-hiding"; }), "after-end: under new names");
        Expect(storeIs(lists), "after-end: the old ones are gone");
    }
    service.Stop();
    std::ifstream saved(profile / "settings.json");
    std::stringstream text;
    text << saved.rdbuf();
    Expect(text.view().find("\"attempt\":") == std::string_view::npos, phase + ": no attempt left after an end in order");
    std::printf("%s: %s\n", phase.c_str(), failures ? "failed" : "ok");
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::cerr << "usage: " << argv[0] << " RESOURCES STATE first|second|start-off|race|prepared|damaged|updated|too-large|refused|ends|after-end\n";
        return 2;
    }
    const fs::path resources = argv[1], state = argv[2];
    const std::string phase = argv[3];
    if (phase == "first") {
        std::error_code code;
        fs::remove_all(state, code);
        // Match the shipping platforms, where click-to-load is on and all
        // four groups have compiled lists to reactivate after Off.
        fs::create_directories(state);
        std::ofstream(state / "settings.json") << R"({"choices":{"summit-embeds":true}})";
    }

    Record record;
    auto& service = ContentBlockerService::Shared();
    auto platform = std::make_unique<FakePlatform>(resources, record);
    auto& fake = *platform;
    service.SetPlatform(std::move(platform));
    if (phase == "prepared") {
        CheckFinishPrepared(state.string() + "-finish");
        CheckLinkPrepared(record);
        CheckPrepared(record, fake, state);
        return failures ? 1 : 0;
    }
    if (phase == "too-large" || phase == "refused" || phase == "ends" || phase == "after-end") {
        CheckLimits(record, fake, state.string() + (phase == "after-end" ? "-ends" : "-" + phase), phase);
        return failures ? 1 : 0;
    }
    if (phase == "damaged") {
        CheckDamagedPrepared(record, fake, state);
        return failures ? 1 : 0;
    }
    if (phase == "updated") {
        CheckUpdated(record, fake, state);
        return failures ? 1 : 0;
    }
    if (phase == "race") {
        auto copy = fs::path(state.string() + "-race");
        fs::remove_all(copy);
        fs::copy(state, copy, fs::copy_options::recursive);
        CheckRace(record, copy);
        return failures ? 1 : 0;
    }
    const auto started = std::chrono::steady_clock::now();
    std::vector<std::string> lists;
    if (phase == "start-off") {
        record.defer = true;
        service.Start(state, contentblocker::Level::Off);
        Expect(WaitForActive(record, false, 0, std::chrono::seconds(30), lists), "start-off: no active lists");
        service.SetPrivateSessions(true);
        Expect(WaitForActive(record, true, 1, std::chrono::seconds(30), lists), "Off with a private session uses lists");
        CheckHosts(record, resources, true);
        service.SetPrivateSessions(false);
        Expect(WaitForActive(record, false, 2, std::chrono::seconds(30), lists), "closing last private session stops blocking");
        service.SetLevel(contentblocker::Level::Aggressive);
    } else if (phase == "first") {
        record.defer = record.holdCompile = true;
        service.Start(state, contentblocker::Level::Standard);
        std::unique_lock lock(record.lock);
        Expect(record.changed.wait_for(lock, std::chrono::seconds(60), [&] { return !record.compiled.empty(); }), "cold compilation started");
        Expect(!record.publications, "defer the cold tracker list until a page starts");
        service.PageLoadStarted();
        Expect(record.changed.wait_for(lock, std::chrono::seconds(15), [&] { return record.publications; }), "publish during the first compile");
        Expect(record.announced == 1, "the engine is told once that the first hosts follow");
        Expect(!record.timedOut && std::binary_search(record.hosts.begin(), record.hosts.end(), "2o7.net"), "cold list includes CNAME targets");
        record.holdCompile = false;
        record.changed.notify_all();
    } else
        service.Start(state, contentblocker::Level::Standard);

    const bool active = WaitForActive(record, true, 0, std::chrono::seconds(300), lists);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    Expect(active, phase + ": lists put in use");
    Expect(Has(lists, "summit-network-"), phase + ": the network lists are in use");
    Expect(Has(lists, "summit-hiding"), phase + ": the hiding list is in use");
    Expect(Has(lists, "summit-cookies-"), phase + ": the cookie notice lists are in use");

    {
        std::lock_guard lock(record.lock);
        std::printf("%s: %zu lists in use after %.1f s; %zu compiled, %zu looked up, %zu downloads tried\n", phase.c_str(), lists.size(),
            seconds, record.compiled.size(), record.lookedUp.size(), record.fetched.size());
        if (phase == "first") {
            Expect(!record.compiled.empty(), "first: lists compiled");
            for (const auto& list : lists)
                Expect(std::find(record.compiled.begin(), record.compiled.end(), list) != record.compiled.end(),
                    "first: " + list + " in use was compiled");
        } else {
            Expect(record.compiled.empty(), phase + ": nothing compiled again");
            for (const auto& list : lists)
                Expect(std::find(record.lookedUp.begin(), record.lookedUp.end(), list) != record.lookedUp.end(),
                    phase + ": " + list + " in use was looked up");
        }
        // Downloads wait (ten minutes after start): none on the start's path.
        Expect(record.fetched.empty(), phase + ": no download at start");
    }

    const auto status = service.CurrentStatus();
    Expect(status.active, phase + ": status says active");
    Expect(status.networkRules > 10000, phase + ": the network rules are counted");
    if (phase == "second") CheckHosts(record, resources, false);
    if (phase == "second") {
        // Pages the lists block whole (#636): the bundled Badware risks list
        // has ||vlc.de^$doc; its exceptions and the user's choices win.
        const auto block = service.PageBlockedBy("https://www.vlc.de/download", BrowsingKind::Ordinary);
        Expect(block.list == "ublock-badware" && block.dangerous && !block.title.empty(), "badware page blocked: " + block.list);
        Expect(service.PageBlockedBy("https://www.videolan.org/", BrowsingKind::Ordinary).empty(), "a page not on the lists");
        Expect(service.PageBlockedBy("https://grab.onelink.me/x?af_dp=grab%3A%2F%2Fopen%3Fa", BrowsingKind::Ordinary).empty(), "an exception wins");
        service.SetPageAllowed("https://vlc.de/", BrowsingKind::Private);
        Expect(!service.PageBlockedBy("https://vlc.de/", BrowsingKind::Ordinary).empty(), "a private visit anyway is not a normal one's");
        Expect(service.PageBlockedBy("https://vlc.de/", BrowsingKind::Private).empty(), "a private visit anyway");
        Expect(!service.PageBlockedBy("https://vlc.de/", BrowsingKind::Tor).empty(), "nor a Tor window's");
        Expect(!service.PageBlockedBy("https://vlc.de/", std::nullopt).empty(), "it counts for nobody else");
        service.SetPageAllowed("https://audacity.de/", BrowsingKind::Tor);
        service.WindowsClosed(BrowsingKind::Tor);
        Expect(!service.PageBlockedBy("https://audacity.de/", BrowsingKind::Tor).empty() && service.PageBlockedBy("https://vlc.de/", BrowsingKind::Private).empty(),
            "gone with the Tor windows, the private one stays");
        service.SetPrivateSessions(true);
        service.SetPrivateSessions(false);
        Expect(!service.PageBlockedBy("https://vlc.de/", BrowsingKind::Private).empty(), "forgotten when private sessions end");
        service.SetPageAllowed("https://www.vlc.de/x", BrowsingKind::Ordinary);
        Expect(service.PageBlockedBy("https://vlc.de/", BrowsingKind::Ordinary).empty(), "visit anyway remembered");
        Expect(!service.PageBlockedBy("https://vlc.de/", BrowsingKind::Private).empty() && !service.PageBlockedBy("https://vlc.de/", BrowsingKind::Tor).empty(),
            "for ordinary windows only");
        std::string settings;
        {
            std::ifstream in(state / "settings.json");
            std::stringstream text;
            text << in.rdbuf();
            settings = text.str();
        }
        Expect(settings.find("\"pagesAllowed\"") != std::string::npos && settings.find("\"vlc.de\"") != std::string::npos,
            "visit anyway saved with the profile");
        service.SetPageAllowed("https://vlc.de/", BrowsingKind::Ordinary, false);
        Expect(!service.PageBlockedBy("https://vlc.de/", BrowsingKind::Ordinary).empty(), "forgotten");
        service.SetPageAllowed("https://vlc.de/", BrowsingKind::Ordinary);
        service.SetPageAllowed("https://audacity.de/", BrowsingKind::Ordinary);
        service.ForgetSite("vlc.de");
        Expect(!service.PageBlockedBy("https://vlc.de/", BrowsingKind::Ordinary).empty() && service.PageBlockedBy("https://audacity.de/", BrowsingKind::Ordinary).empty(),
            "Forget This Site forgets its visit anyway only");
        service.ForgetSite("audacity.de");
        service.PassPageBriefly("http://vlc.de/");
        Expect(service.PageBlockedBy("https://vlc.de/", std::nullopt).empty() && service.PageBlockedBy("http://www.vlc.de/a", std::nullopt).empty()
                && !service.PageBlockedBy("https://audacity.de/", std::nullopt).empty(), "a site passed for a while");
        service.SetPageSitesOff({ "audacity.de" });
        Expect(service.PageBlockedBy("https://audacity.de/", std::nullopt).empty(), "blocker off for the site");
        service.SetPageSitesOff({ });
        service.SetLevel(contentblocker::Level::Off);
        Expect(service.PageBlockedBy("https://audacity.de/", BrowsingKind::Ordinary).empty() && !service.PageBlockedBy("https://audacity.de/", BrowsingKind::Private).empty(),
            "Off: private sessions only");
        service.SetLevel(contentblocker::Level::Standard);
        const auto started = std::chrono::steady_clock::now();
        for (int i = 0; i < 10000; ++i) service.PageBlockedBy("https://www.example" + std::to_string(i) + ".com/articles/a-page?id=1", BrowsingKind::Ordinary);
        std::printf("page check: %.2f us a navigation\n",
            std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - started).count() / 10000);
        // Web fonts (#639): a blocked font file is the fonts list's, only
        // while fonts are blocked; it is not one of the Filter Lists.
        const std::string font = "https://fonts.gstatic.com/s/roboto/v1/a.WOFF2?v=2";
        Expect(service.WhyBlocked(font, "summit-annoyances-network-1").title == "Annoyance lists", "fonts allowed: not the fonts list");
        service.SetWebFonts("third-party", { { "example.com", "allow" } });
        Expect(service.WhyBlocked(font, "summit-annoyances-network-1").list == contentblocker::kFontsList
                && service.WhyBlocked("https://fonts.gstatic.com/a.css", "summit-annoyances-network-1").title == "Annoyance lists",
            "blocked font file named");
        const auto shown = service.Lists();
        Expect(std::none_of(shown.begin(), shown.end(), [](const auto& state) { return state.list.name == contentblocker::kFontsList; }),
            "fonts not in Filter Lists");
        service.SetWebFonts("allow", { });
        Expect(service.WhyBlocked(font, "summit-annoyances-network-1").title == "Annoyance lists", "fonts allowed again");
    }

    if (phase == "first") {
        // Off: nothing in use; Standard again: the same lists, not compiled again.
        size_t before, compiledBefore;
        {
            std::lock_guard lock(record.lock);
            before = record.active.size();
            Expect(record.publications == 1, "cold tracker list published once");
            compiledBefore = record.compiled.size();
        }
        service.SetLevel(contentblocker::Level::Off);
        std::vector<std::string> none;
        Expect(WaitForActive(record, false, before, std::chrono::seconds(30), none), "first: Off takes the lists out of use");
        {
            std::lock_guard lock(record.lock);
            before = record.active.size();
        }
        service.SetLevel(contentblocker::Level::Standard);
        std::vector<std::string> again;
        Expect(WaitForActive(record, true, before, std::chrono::seconds(60), again), "first: Standard puts them back");
        Expect(again == lists, "first: the same lists come back");
        std::lock_guard lock(record.lock);
        Expect(record.compiled.size() == compiledBefore, "first: nothing compiled for Off and back");
    }

    service.Stop();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::printf("%s: ok\n", phase.c_str());
    return 0;
}
