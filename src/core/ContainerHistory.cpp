#include "ContainerHistory.h"
#include "AddressField.h"
#include "AutoFill.h"
#include "LogText.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace summit {

namespace {
using json = nlohmann::json;
constexpr int kVersion = 1;
constexpr const char* kFields[] = { "version", "store", "ownHistory", "history", "typedRedirects" };

std::filesystem::path Previous(std::filesystem::path path)
{
    path += ".1";
    return path;
}

enum class Found { Nothing, Damaged, Locked, Whole };

Found Read(const std::filesystem::path& path, json& document)
{
    std::error_code error;
    if (!std::filesystem::exists(path, error)) return error ? Found::Locked : Found::Nothing;
    std::ifstream file(path, std::ios::binary);
    if (!file) return Found::Locked;
    const std::string text { std::istreambuf_iterator<char>(file), {} };
    if (file.bad()) return Found::Locked;
    document = json::parse(text, nullptr, false);
    return document.is_object() ? Found::Whole : Found::Damaged;
}

int64_t Version(const json& document)
{
    const auto found = document.find("version");
    return found != document.end() && found->is_number_integer() ? found->get<int64_t>() : 0;
}

std::string Store(const json& document)
{
    const auto found = document.find("store");
    return found != document.end() && found->is_string() ? found->get<std::string>() : std::string();
}

bool Own(const json& document)
{
    const auto found = document.find("ownHistory");
    return found != document.end() && found->is_boolean() && found->get<bool>();
}

// Read and written as a profile's, so that its limits and checks count.
bool Take(const json& document, Profile& records)
{
    json small { { "version", 1 }, { "windows", json::array() }, { "bookmarks", json::array() }, { "history", json::array() } };
    for (const char* field : { "history", "typedRedirects" })
        if (const auto found = document.find(field); found != document.end()) small[field] = *found;
    std::string error;
    auto read = Profile::FromJSON(small, error);
    if (!error.empty()) return false;
    Profile fresh;
    fresh.history = std::move(read.history);
    fresh.typedRedirects = std::move(read.typedRedirects);
    records = std::move(fresh);
    return true;
}

void DeleteFiles(const std::filesystem::path& own)
{
    std::error_code ignored;
    const auto forms = own.parent_path() / "form-history.json";
    for (const auto& file : { own, Previous(own), forms }) {
        std::filesystem::remove(file, ignored);
        RemoveUnfinishedFiles(file, 0);
    }
}
}

ContainerHistories::ContainerHistories(std::filesystem::path folder, const std::vector<uint32_t>& containers, bool writable)
    : fFolder(std::move(folder)), fWritable(writable)
{
    json list;
    std::map<std::string, std::string> noted;
    if (Read(fFolder / "own-history.json", list) == Found::Whole)
        if (const auto found = list.find("containers"); found != list.end() && found->is_object())
            for (const auto& [number, store] : found->items()) noted[number] = store.is_string() ? store.get<std::string>() : std::string();
    for (const auto container : containers) {
        if (!container) continue;
        if (const auto found = noted.find(std::to_string(container)); found != noted.end()) {
            fEntries[container].store = found->second;
            continue;
        }
        // The list was lost: the file says it as well.
        json document;
        auto state = Read(File(container), document);
        if (state != Found::Whole) state = Read(Previous(File(container)), document);
        if (state == Found::Whole && Own(document)) fEntries[container].store = Store(document);
    }
}

ContainerHistories::~ContainerHistories()
{
    if (!fThread.joinable()) return;
    Flush();
    {
        std::lock_guard lock(fMutex);
        fStop = true;
    }
    fChanged.notify_all();
    fThread.join();
}

void ContainerHistories::OnTrouble(std::function<void(const std::string&)> trouble)
{
    std::lock_guard lock(fMutex);
    fTrouble = std::move(trouble);
}

std::filesystem::path ContainerHistories::File(uint32_t container) const
{
    return fFolder / std::to_string(container) / "own.json";
}

std::vector<uint32_t> ContainerHistories::Containers() const
{
    std::vector<uint32_t> result;
    for (const auto& [container, entry] : fEntries) result.push_back(container);
    return result;
}

void ContainerHistories::Load(uint32_t container, Entry& entry) const
{
    entry.loaded = true;
    if (entry.forms) return; // it began in this run
    entry.forms = std::make_unique<FormHistory>(File(container).parent_path() / "form-history.json", fWritable);
    for (const auto& path : { File(container), Previous(File(container)) }) {
        json document;
        const auto state = Read(path, document);
        if (state == Found::Locked || (state == Found::Whole && Version(document) > kVersion)) {
            entry.keepFile = true;
            return;
        }
        if (state != Found::Whole || !Take(document, entry.records)) continue;
        if (const auto store = Store(document); !store.empty()) entry.store = store;
        for (const char* field : kFields) document.erase(field);
        if (!document.empty()) entry.other = document.dump(-1, ' ', false, json::error_handler_t::replace);
        break;
    }
    if (entry.store.empty()) entry.store = autofill::NewID();
}

ContainerHistories::Entry& ContainerHistories::Loaded(uint32_t container) const
{
    auto& entry = fEntries.at(container);
    if (!entry.loaded) Load(container, entry);
    return entry;
}

const Profile* ContainerHistories::Find(uint32_t container) const
{
    return Has(container) ? &Loaded(container).records : nullptr;
}

FormHistory* ContainerHistories::Forms(uint32_t container) const
{
    return Has(container) ? Loaded(container).forms.get() : nullptr;
}

std::string ContainerHistories::SaveList(const std::map<uint32_t, std::string>& stores) const
{
    if (!fWritable) return {};
    json document;
    Read(fFolder / "own-history.json", document);
    if (!document.is_object()) document = json::object();
    document["version"] = std::max<int64_t>(kVersion, Version(document));
    auto& list = document["containers"] = json::object();
    for (const auto& [container, store] : stores) list[std::to_string(container)] = store;
    try {
        std::filesystem::create_directories(fFolder);
        WriteProfileFile(fFolder / "own-history.json", document.dump(-1, ' ', false, json::error_handler_t::replace));
    } catch (const std::exception& error) {
        return error.what();
    }
    return {};
}

std::string ContainerHistories::TurnOn(uint32_t container)
{
    if (!container || Has(container)) return {};
    std::map<uint32_t, std::string> stores;
    for (const auto& [number, entry] : fEntries) stores[number] = entry.store;
    // One that was switched off keeps its store, and what a newer Summit put there.
    json document;
    Entry entry;
    if (Read(File(container), document) == Found::Whole) {
        if (Version(document) > kVersion) return "a newer version of Summit has its file";
        entry.store = Store(document);
        for (const char* field : kFields) document.erase(field);
        if (!document.empty()) entry.other = document.dump(-1, ' ', false, json::error_handler_t::replace);
    }
    if (entry.store.empty()) entry.store = autofill::NewID();
    stores[container] = entry.store;
    if (fWritable) {
        // The file first: the list alone is enough to have it.
        try {
            std::filesystem::create_directories(File(container).parent_path());
            Write(File(container), { entry.store, entry.other, {}, true });
        } catch (const std::exception& error) {
            return error.what();
        }
        if (auto error = SaveList(stores); !error.empty()) {
            std::error_code ignored;
            if (entry.other.empty()) std::filesystem::remove(File(container), ignored);
            else {
                document["version"] = kVersion;
                document["store"] = entry.store;
                try { WriteProfileFile(File(container), document.dump(-1, ' ', false, json::error_handler_t::replace)); } catch (const std::exception&) { }
            }
            return error;
        }
    }
    entry.loaded = true;
    entry.forms = std::make_unique<FormHistory>(File(container).parent_path() / "form-history.json", fWritable);
    entry.forms->Clear(0);
    fEntries.emplace(container, std::move(entry));
    return {};
}

// What is waiting for it is not written, and nothing is being written.
void ContainerHistories::Drop(uint32_t container)
{
    std::unique_lock lock(fMutex);
    fPending.erase(container);
    fChanged.wait(lock, [&] { return fWriting != container; });
    fPending.erase(container); // a failed one came back
    fChanged.notify_all();
}

std::string ContainerHistories::TurnOff(uint32_t container)
{
    if (!Has(container)) return {};
    auto& entry = Loaded(container);
    if (entry.keepFile) return "its file cannot be read";
    std::map<uint32_t, std::string> stores;
    for (const auto& [number, other] : fEntries) if (number != container) stores[number] = other.store;
    Drop(container);
    if (fWritable) {
        // Until the list is written the file says it still has its own.
        if (auto error = SaveList(stores); !error.empty()) {
            SaveSoon(container, false);
            return error;
        }
        const auto store = entry.store, other = entry.other;
        fEntries.erase(container);
        DeleteFiles(File(container));
        if (!other.empty()) {
            auto document = json::parse(other);
            document["version"] = kVersion;
            document["store"] = store;
            try { WriteProfileFile(File(container), document.dump()); } catch (const std::exception& error) { return error.what(); }
        }
        return {};
    }
    fEntries.erase(container);
    return {};
}

void ContainerHistories::Removed(uint32_t container)
{
    if (!Has(container)) return;
    Drop(container);
    fEntries.erase(container);
    if (!fWritable) return;
    DeleteFiles(File(container));
    // The engine deleted the folder; a save that was running may have made it again.
    std::error_code ignored;
    std::filesystem::remove(File(container).parent_path(), ignored);
    std::map<uint32_t, std::string> stores;
    for (const auto& [number, entry] : fEntries) stores[number] = entry.store;
    SaveList(stores); // its number is not used again: it may stay there
}

static bool MergeForms(const FormHistory& source, FormHistory& destination)
{
    std::vector<FormHistoryEntry> own, before;
    if (!source.Snapshot(own)) return false;
    if (own.empty()) return true;
    if (!destination.Snapshot(before)) return false;
    auto merged = before;
    for (const auto& value : own) {
        auto same = std::find_if(merged.begin(), merged.end(),
            [&](const auto& other) { return other.field == value.field && other.value == value.value; });
        if (same == merged.end()) {
            merged.push_back(value);
            continue;
        }
        same->uses = std::max(same->uses, value.uses);
        same->first = std::min(same->first, value.first);
        if (same->last < value.last) {
            same->last = value.last;
            same->host = value.host;
        }
    }
    // Decode has the limits.
    return destination.Replace(before, FormHistory::Decode(FormHistory::Encode(merged)));
}

bool ContainerHistories::Merge(uint32_t container, Profile& profile, FormHistory* forms) const
{
    if (!Has(container)) return true;
    const auto& entry = Loaded(container);
    // Replace also checks that the values reached disk. Keep the original
    // files available for another attempt if either history was unreadable,
    // a concurrent edit won, or the write failed.
    if (forms && !MergeForms(*entry.forms, *forms)) return false;
    profile.ImportHistory(entry.records.history);
    auto& known = profile.typedRedirects;
    for (const auto& redirect : entry.records.typedRedirects) {
        auto same = std::find_if(known.begin(), known.end(), [&](const auto& other) { return other.url == redirect.url; });
        if (same == known.end()) known.push_back(redirect);
        else if (same->visited < redirect.visited) *same = redirect;
    }
    std::stable_sort(known.begin(), known.end(), [](const auto& a, const auto& b) { return a.visited > b.visited; });
    if (known.size() > kMaxTypedRedirects) known.resize(kMaxTypedRedirects);
    return true;
}

bool ContainerHistories::Change(uint32_t container, const std::function<bool(Profile&)>& change, bool removal)
{
    if (!Has(container) || !change(Loaded(container).records)) return false;
    SaveSoon(container, removal);
    return true;
}

void ContainerHistories::Clear(const std::function<void(Profile&)>& removal, std::optional<uint32_t> only, std::optional<int64_t> formsSince)
{
    for (const auto container : Containers()) {
        if (only && *only != container) continue;
        auto& entry = Loaded(container);
        if (removal) {
            removal(entry.records);
            SaveSoon(container, true);
        }
        if (formsSince) entry.forms->Clear(*formsSince);
    }
}

void ContainerHistories::ForgetSite(const std::string& site)
{
    Clear([&](Profile& records) { records.ForgetSiteHistory(site); });
    for (const auto container : Containers()) Loaded(container).forms->ForgetSites({ site });
}

void ContainerHistories::SaveSoon(uint32_t container, bool scrub)
{
    const auto& entry = fEntries.at(container);
    if (!fWritable || entry.keepFile) return;
    Job job { entry.store, entry.other, entry.records, scrub };
    {
        std::lock_guard lock(fMutex);
        if (!fThread.joinable()) fThread = std::thread(&ContainerHistories::Run, this);
        auto& waiting = fPending[container];
        job.scrub |= waiting.scrub;
        waiting = std::move(job);
    }
    fChanged.notify_all();
}

std::string ContainerHistories::Flush()
{
    std::unique_lock lock(fMutex);
    if (!fPending.empty() || fWriting) {
        fFlush = true;
        fChanged.notify_all();
        fChanged.wait(lock, [&] { return !fFlush; });
    }
    return fError;
}

void ContainerHistories::Write(const std::filesystem::path& path, const Job& job)
{
    auto document = job.other.empty() ? json::object() : json::parse(job.other);
    const auto records = json::parse(job.records.Serialize());
    document["version"] = kVersion;
    document["store"] = job.store;
    document["ownHistory"] = true;
    for (const char* field : { "history", "typedRedirects" })
        document[field] = records.contains(field) ? records.at(field) : json::array();
    std::error_code ignored;
    // It may be lost: the container is there, so it is made again.
    std::filesystem::create_directories(path.parent_path());
    if (job.scrub) {
        // The file first, then the copy beside it gets the same: whenever
        // this ends, one of them is whole.
        RemoveUnfinishedFiles(path, 0);
        RemoveUnfinishedFiles(Previous(path), 0);
        try {
            WriteProfileFile(path, document.dump());
        } catch (const std::exception&) {
            // Deleting works on a full disk, and nothing is lost by it.
            if (job.records.history.empty() && job.records.typedRedirects.empty() && job.other.empty())
                for (const auto& file : { path, Previous(path) }) std::filesystem::remove(file, ignored);
            throw;
        }
        try {
            WriteProfileFile(Previous(path), document.dump());
        } catch (const std::exception&) {
            std::filesystem::remove(Previous(path), ignored);
        }
        return;
    }
    // A damaged one does not take the good copy's place.
    json old;
    if (Profile kept; Read(path, old) == Found::Whole && Take(old, kept)) std::filesystem::rename(path, Previous(path), ignored);
    WriteProfileFile(path, document.dump());
}

void ContainerHistories::Run()
{
    std::unique_lock lock(fMutex);
    for (;;) {
        const auto woken = [&] { return fFlush || fStop; };
        if (fWait.count()) fChanged.wait_until(lock, fRetry, woken);
        else fChanged.wait(lock, [&] { return woken() || !fPending.empty(); });
        if (fStop) return;
        // Coalesce a burst: a visit, its title...
        if (!fFlush && !fWait.count()) fChanged.wait_for(lock, std::chrono::seconds(1), woken);
        if (fStop) return;
        const bool flush = fFlush;
        std::vector<uint32_t> waiting;
        for (const auto& [container, job] : fPending) waiting.push_back(container);
        std::string error;
        for (const auto container : waiting) {
            auto job = fPending.extract(container);
            if (job.empty()) continue; // dropped meanwhile
            fWriting = container;
            lock.unlock();
            std::string failure;
            try {
                Write(File(container), job.mapped());
            } catch (const std::exception& problem) {
                failure = *problem.what() ? problem.what() : "unknown error";
            }
            lock.lock();
            fWriting = 0;
            if (!failure.empty()) {
                error = failure;
                if (auto [later, first] = fPending.try_emplace(container, job.mapped()); !first)
                    later->second.scrub |= job.mapped().scrub;
            }
            fChanged.notify_all();
        }
        const bool failed = !error.empty(), told = fWait.count() > 0;
        fWait = failed ? std::min(std::chrono::seconds(30), std::max(std::chrono::seconds(1), fWait * 2)) : std::chrono::seconds(0);
        fRetry = std::chrono::steady_clock::now() + fWait;
        fError = error;
        if (flush) fFlush = false;
        fChanged.notify_all();
        if (failed && !told) std::fprintf(stderr, "Summit: saving a container's history: %s\n", log::Private(error));
        if (fTrouble && failed != told) {
            const auto trouble = fTrouble;
            lock.unlock();
            trouble(error);
            lock.lock();
        }
    }
}

std::string MissingContainerText(const std::string& name)
{
    return (name.empty() ? std::string("This tab's container is missing") : "This device has no container \u201c" + DisplayText(name, 60) + "\u201d")
        + ": open the page without a container, or close the tab?";
}

std::string MissingContainersText(size_t missing, size_t pages)
{
    return (missing == pages ? pages == 1 ? std::string("This page is") : "All " + std::to_string(pages) + " pages are"
                             : std::to_string(missing) + " of the " + std::to_string(pages) + (missing == 1 ? " pages is" : " pages are"))
        + " in a container that this device doesn't have. Open " + (missing == 1 ? "it" : "them") + " without a container?";
}

std::string DeleteContainerText(bool ownHistory)
{
    return ownHistory ? "Its tabs close, and its cookies, website data and own history are deleted. Its downloads and the settings of its sites stay."
        : "Its tabs close, and its cookies and website data are deleted. Its pages in the history, its downloads and the settings of its sites stay.";
}

} // namespace summit
