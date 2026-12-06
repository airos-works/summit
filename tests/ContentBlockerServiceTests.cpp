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
//     the cached profile starts with blocking off, then enables Aggressive.
// RESOURCES is resources/content-blocker; STATE a directory the test owns.

#include "core/ContentBlockerService.h"
#include <algorithm>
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
        }
        std::thread([=] {
            std::error_code code;
            const auto size = fs::file_size(sourcePath, code);
            std::ofstream(fs::path(store) / identifier) << size;
            ContentBlockerService::Shared().EngineAnswered(request, code ? "no source" : "", code ? 0 : int64_t(size), 0.01);
        }).detach();
    }

    void LookUp(const std::string& store, const std::string& identifier, uint64_t request) override
    {
        {
            std::lock_guard lock(fRecord.lock);
            fRecord.lookedUp.push_back(identifier);
        }
        std::thread([=] {
            const bool found = fs::exists(fs::path(store) / identifier);
            ContentBlockerService::Shared().EngineAnswered(request, found ? "" : "not found", 0, 0);
        }).detach();
    }

    void Remove(const std::string& store, const std::string& identifier) override
    {
        std::error_code code;
        fs::remove(fs::path(store) / identifier, code);
        std::lock_guard lock(fRecord.lock);
        fRecord.removed.push_back(identifier);
    }

    void SetActive(const std::vector<std::string>& identifiers) override
    {
        std::lock_guard lock(fRecord.lock);
        fRecord.active.push_back(identifiers);
        fRecord.changed.notify_all();
    }

    // As Android's assets: NAME.txt, .json or .js.
    std::string BuiltInText(const std::string& name) override
    {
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

    Download Fetch(const std::string& url, const std::string&, const std::string&, bool, const std::atomic<bool>&, std::string& error) override
    {
        std::lock_guard lock(fRecord.lock);
        fRecord.fetched.push_back(url);
        error = "offline (test)";
        return { };
    }

private:
    fs::path fResources;
    Record& fRecord;
};

bool Has(const std::vector<std::string>& lists, const std::string& prefix)
{
    for (const auto& list : lists)
        if (list.rfind(prefix, 0) == 0) return true;
    return false;
}

// Each group is put in use as soon as it is ready (the trackers first, the
// cookie notices last): every default group's lists are in use.
bool Complete(const std::vector<std::string>& lists)
{
    return Has(lists, "summit-network-") && Has(lists, "summit-hiding") && Has(lists, "summit-cname-network-")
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
} // namespace

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::cerr << "usage: " << argv[0] << " RESOURCES STATE first|second|start-off\n";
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
    service.SetPlatform(std::make_unique<FakePlatform>(resources, record));
    const auto started = std::chrono::steady_clock::now();
    std::vector<std::string> lists;
    if (phase == "start-off") {
        service.Start(state, contentblocker::Level::Off);
        Expect(WaitForActive(record, false, 0, std::chrono::seconds(30), lists), "start-off: no active lists");
        service.SetLevel(contentblocker::Level::Aggressive);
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

    if (phase == "first") {
        // Off: nothing in use; Standard again: the same lists, not compiled again.
        size_t before, compiledBefore;
        {
            std::lock_guard lock(record.lock);
            before = record.active.size();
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
