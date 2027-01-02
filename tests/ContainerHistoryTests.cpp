// A container's own history (#1318): apart from the profile's in every case,
// also when its file is damaged, its folder lost or the disk full.
#include "core/ContainerHistory.h"
#include "core/Suggest.h"
#include "TestPosix.h"
#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <nlohmann/json.hpp>
#ifndef _WIN32
#include <sys/resource.h>
#endif

using namespace summit;
namespace fs = std::filesystem;

static unsigned checks = 0;
static void Check(bool value, const std::string& label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}
static std::string Text(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return { std::istreambuf_iterator<char>(file), {} };
}
static void Put(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
// Whether word is in any file under folder.
static bool Anywhere(const fs::path& folder, const std::string& word)
{
    for (const auto& entry : fs::recursive_directory_iterator(folder))
        if (entry.is_regular_file() && Text(entry.path()).find(word) != std::string::npos) return true;
    return false;
}
static bool Has(const Profile* profile, const std::string& url)
{
    return profile && std::any_of(profile->history.begin(), profile->history.end(), [&](const auto& page) { return page.url == url; });
}

int main()
{
    const auto home = MakeTestFolder("summit-container-history");
    Check(!home.empty(), "test folder");
    const auto folder = fs::path(home) / "containers";
    const std::vector<uint32_t> containers { 1, 2, 3 };
    constexpr int64_t now = 1700000000;
    const auto visit = [&](ContainerHistories& all, uint32_t container, const std::string& name, int64_t at) {
        return all.Change(container, [&](Profile& records) {
            return records.Visit({ "https://" + name + ".example/", "Page " + name }, at);
        });
    };
    const auto own = folder / "2" / "own.json";

    {
        ContainerHistories all(folder, containers, true);
        Check(all.Empty() && !all.Find(2) && !all.Forms(2) && !fs::exists(folder), "off at first, and nothing on the disk");
        Check(!visit(all, 2, "nowhere", now) && all.TurnOff(2).empty(), "without one nothing is recorded");
        Check(all.TurnOn(0).empty() && all.Empty(), "no container has none");
        Check(all.TurnOn(2).empty() && all.Containers() == std::vector<uint32_t> { 2 }, "on");
        Check(all.Find(2) && all.Find(2)->history.empty() && !all.Find(1) && !all.Find(0), "begins empty, the others stay as they were");
        Check(fs::exists(own) && fs::exists(folder / "own-history.json") && !fs::exists(folder / "1"), "its files");
        Check(visit(all, 2, "first", now) && visit(all, 2, "second", now + 10), "visits");
        Check(!all.Change(2, [](Profile&) { return false; }), "no change");
        all.Change(2, [](Profile& records) {
            return records.RememberTypedRedirect({ "https://typed.example/", "https://led.example/", "Led" }, now);
        });
        all.Forms(2)->Remember("first.example", { { "city", "Utopia" } }, now);
        const auto found = MatchAddress(all.Find(2)->history, {}, "seco", now + 20, 5, true);
        Check(found.pages.size() == 1 && found.pages[0].url == "https://second.example/", "suggested from it");
        Check(all.Flush().empty(), "saved");
        const auto document = nlohmann::json::parse(Text(own));
        Check(document.at("version") == 1 && document.at("ownHistory") == true && document.at("history").size() == 2
            && document.at("typedRedirects").size() == 1 && document.size() == 5 && !document.at("store").get<std::string>().empty(), "the file's form");
    }
    const auto saved = Text(own);
    {
        ContainerHistories all(folder, containers, true);
        Check(all.Has(2) && Has(all.Find(2), "https://first.example/") && all.Find(2)->typedRedirects.size() == 1, "there after a restart");
        Check(all.Forms(2)->Values("city", "").size() == 1, "forms too");
        Check(all.Find(2)->bookmarks.Count() == 0 && all.Find(2)->windows.empty(), "nothing else in it");
    }

    // What a newer Summit put there stays; its history is read.
    {
        auto document = nlohmann::json::parse(saved);
        document["ownPasswords"] = { { "never", { "https://a.example" } } };
        Put(own, document.dump());
        {
            ContainerHistories all(folder, containers, true);
            visit(all, 2, "third", now + 20);
        }
        const auto after = nlohmann::json::parse(Text(own));
        Check(after.at("ownPasswords") == document["ownPasswords"] && after.at("history").size() == 3 && after.at("store") == document["store"],
            "fields that are not known are kept");
        {
            ContainerHistories all(folder, containers, true);
            Check(all.TurnOff(2).empty() && !all.Has(2), "off");
        }
        const auto off = nlohmann::json::parse(Text(own));
        Check(off.at("ownPasswords") == document["ownPasswords"] && !off.contains("history") && !off.contains("ownHistory")
            && !Anywhere(folder, "first.example"), "off leaves only what is not the history's");
        {
            ContainerHistories all(folder, containers, true);
            Check(!all.Has(2) && all.TurnOn(2).empty() && all.Find(2)->history.empty(), "still off, and on again begins empty");
        }
        Check(nlohmann::json::parse(Text(own)).at("ownPasswords") == document["ownPasswords"], "and keeps it");
        // A format this version must not touch.
        document["version"] = 2;
        Put(own, document.dump());
        {
            ContainerHistories all(folder, containers, true);
            Check(all.Has(2) && all.Find(2)->history.empty() && visit(all, 2, "new", now) && Has(all.Find(2), "https://new.example/"),
                "a later format: its own, for the session");
            all.Clear([](Profile& records) { records.ClearHistory(); });
            Check(!all.TurnOff(2).empty() && all.Has(2), "not switched off");
        }
        Check(Text(own) == document.dump(), "and its file is left alone");
    }

    // Damaged: the copy before it, and without one empty, never the profile's.
    const std::string damages[] = { "", std::string(500, '\0'), saved.substr(0, saved.size() / 2), "[]", R"({"version":1,"history":7})" };
    for (const auto& damage : damages) {
        for (const bool copy : { true, false }) {
            fs::remove_all(folder);
            {
                ContainerHistories all(folder, containers, true);
                all.TurnOn(2);
            }
            Put(own, damage);
            if (copy) Put(folder / "2" / "own.json.1", saved);
            ContainerHistories all(folder, containers, true);
            Check(all.Has(2) && all.Find(2)->history.size() == (copy ? 2u : 0u), "a damaged file");
            visit(all, 2, "later", now + 30);
            Check(all.Flush().empty() && nlohmann::json::parse(Text(own)).at("history").size() == (copy ? 3u : 1u), "and it is whole again");
            Check(!copy || Text(folder / "2" / "own.json.1") == saved, "a damaged one never takes the copy's place");
        }
    }

    // The list lost or damaged: the file says it. Folder or file lost: the list does.
    for (const bool list : { true, false }) {
        fs::remove_all(folder);
        {
            ContainerHistories all(folder, containers, true);
            all.TurnOn(2);
            visit(all, 2, "first", now);
        }
        if (list) Put(folder / "own-history.json", "{");
        else fs::remove_all(folder / "2");
        {
            ContainerHistories all(folder, containers, true);
            Check(all.Containers() == std::vector<uint32_t> { 2 } && Has(all.Find(2), "https://first.example/") == list, "one of the two is enough");
            Check(visit(all, 2, "second", now) && all.Flush().empty() && fs::exists(own), "saved again");
            // Lost while Summit runs.
            fs::remove_all(folder / "2");
            Check(visit(all, 2, "third", now) && all.Flush().empty(), "the folder is made again");
        }
        Check(Has(ContainerHistories(folder, containers, true).Find(2), "https://third.example/"), "with everything");
    }

    // The container is deleted, also with a save waiting; an older version did it.
    {
        ContainerHistories all(folder, containers, true);
        all.TurnOn(3);
        visit(all, 3, "gone", now);
        visit(all, 2, "stays", now);
        fs::remove_all(folder / "3");
        all.Removed(3);
        Check(!all.Has(3) && !visit(all, 3, "gone", now) && all.Flush().empty() && !fs::exists(folder / "3") && !Anywhere(folder, "gone"),
            "a deleted container's is gone");
        Check(ContainerHistories(folder, { 1 }, true).Empty(), "one that is not there any more has none");
        Check(ContainerHistories(folder, containers, true).Containers() == std::vector<uint32_t> { 2 }, "but the others have");
    }

    // Clearing: in the copies too, of one or of all, and never the rest.
    {
        fs::remove_all(folder);
        ContainerHistories all(folder, containers, true);
        for (const uint32_t container : { 2, 3 }) {
            all.TurnOn(container);
            visit(all, container, "old", now - 100000);
            visit(all, container, "late", now);
            all.Flush();
            visit(all, container, "other", now - 100000);
            all.Forms(container)->Remember("late.example", { { "city", "Atlantis" } }, now);
            all.Flush();
        }
        Check(Anywhere(folder / "2", "late") && fs::exists(folder / "2" / "own.json.1"), "there before");
        all.Clear([](Profile& records) { records.ForgetVisitsSince(now - 1000); }, 2, now - 1000);
        Check(all.Flush().empty() && !Has(all.Find(2), "https://late.example/") && Has(all.Find(2), "https://old.example/")
            && Has(all.Find(3), "https://late.example/"), "a range of one");
        Check(!Anywhere(folder / "2", "late.example/") && Anywhere(folder / "3", "late.example/"), "and in its files");
        nlohmann::json copy = nlohmann::json::parse(Text(folder / "2" / "own.json.1"), nullptr, false);
        Check(copy.is_object() && copy.at("history").size() == all.Find(2)->history.size(), "a good copy stays beside the file");
        // One page: with a removal it leaves the copy too, and the other way round.
        visit(all, 2, "single", now - 100000);
        visit(all, 2, "stays", now - 100000);
        all.Flush();
        visit(all, 2, "stays", now - 99999);
        all.Flush();
        Check(Text(folder / "2" / "own.json.1").find("single.example") != std::string::npos, "the page is in the copy");
        Check(all.Change(2, [](Profile& records) { return records.RemoveSuggestion("https://single.example/"); }, true)
            && all.Flush().empty() && !Anywhere(folder / "2", "single.example"), "a removed page leaves the copy");
        for (const char* file : { "own.json", "own.json.1" })
            Check(Text(folder / "2" / file).find("stays.example") != std::string::npos, "and nothing else does");
        {
            // The file is lost in between: the copy has all but what was removed.
            fs::copy(folder / "2" / "own.json.1", folder / "2" / "own.json", fs::copy_options::overwrite_existing);
            Put(folder / "2" / "own.json", "{");
            ContainerHistories later(folder, containers, false);
            Check(Has(later.Find(2), "https://stays.example/") && !Has(later.Find(2), "https://single.example/"), "the copy takes its place");
        }
        // Writing fails: the good file stays, and the removal is made good.
        visit(all, 2, "single", now - 100000);
        all.Flush();
        fs::remove(folder / "2" / "own.json");
        fs::create_directory(folder / "2" / "own.json");
        all.Change(2, [](Profile& records) { return records.RemoveSuggestion("https://single.example/"); }, true);
        Check(!all.Flush().empty() && fs::is_regular_file(folder / "2" / "own.json.1"), "the good copy is kept while writing fails");
        fs::remove(folder / "2" / "own.json");
        Check(all.Flush().empty() && !Anywhere(folder / "2", "single.example") && Anywhere(folder / "2", "stays.example"), "then the page goes");
        all.ForgetSite("old.example");
        Check(all.Flush().empty() && !Anywhere(folder, "old.example") && Has(all.Find(2), "https://other.example/"), "a site, everywhere");
        all.Clear([](Profile& records) { records.ClearHistory(); }, std::nullopt, 0);
        Check(all.Flush().empty() && all.Find(2)->history.empty() && all.Find(3)->history.empty() && !Anywhere(folder, "other.example"), "all");
        Check(all.Forms(3)->Count() == 0 && all.Has(2) && all.Has(3), "they stay switched on");
    }
    Check(!Anywhere(folder, "Atlantis"), "no form value either");

    // Off with merging: every visit once, however often it is tried.
    {
        fs::remove_all(folder);
        ContainerHistories all(folder, containers, true);
        all.TurnOn(2);
        visit(all, 2, "both", now);
        visit(all, 2, "own", now + 5);
        all.Change(2, [](Profile& records) {
            return records.RememberTypedRedirect({ "https://typed.example/", "https://late.example/", "" }, now + 9);
        });
        all.Forms(2)->Remember("own.example", { { "city", "Utopia" }, { "q", "x" } }, now);
        Profile profile;
        profile.Visit({ "https://both.example/", "Both" }, now - 50);
        profile.RememberTypedRedirect({ "https://typed.example/", "https://early.example/", "" }, now);
        FormHistory forms(folder.parent_path() / "form-history.json", true);
        forms.Remember("a.example", { { "city", "Utopia" } }, now - 50);
        // Block the destination after loading it. A failed form write must
        // leave the original available for a retry before TurnOff deletes it.
        const auto shared = folder.parent_path() / "form-history.json";
        forms.Flush();
        fs::remove(shared);
        fs::create_directory(shared);
        Check(!all.Merge(2, profile, &forms) && !Has(&profile, "https://own.example/")
            && all.Forms(2)->Count() == 2 && all.Has(2), "failed merge keeps own history");
        fs::remove(shared);
        for (int time = 0; time < 2; ++time) Check(all.Merge(2, profile, &forms), "merge succeeds after retry");
        Check(FormHistory(shared, true).Count() == 2, "merged form values saved before switching off");
        Check(profile.history.size() == 2 && Has(&profile, "https://own.example/"), "merged");
        const auto both = std::find_if(profile.history.begin(), profile.history.end(), [](const auto& page) { return page.url == "https://both.example/"; });
        Check(both->visitTimes.size() == 2 && both->visited == now, "both visits, once");
        Check(profile.typedRedirects.size() == 1 && profile.typedRedirects[0].target == "https://late.example/", "the later one");
        Check(forms.Count() == 2 && all.Has(2) && Has(all.Find(2), "https://own.example/"), "the container still has its own");
        Check(all.TurnOff(2).empty() && !fs::exists(own) && !fs::exists(folder / "2" / "own.json.1") && !fs::exists(folder / "2" / "form-history.json"),
            "switched off, its files are gone");
        Check(!all.Find(2) && ContainerHistories(folder, containers, true).Empty(), "also after a restart");
    }

    // A profile that is not to be written.
    {
        ContainerHistories all(folder, containers, false);
        const auto before = std::distance(fs::recursive_directory_iterator(folder), {});
        Check(all.TurnOn(1).empty() && visit(all, 1, "session", now) && all.Flush().empty(), "for the session");
        Check(std::distance(fs::recursive_directory_iterator(folder), {}) == before, "nothing is written");
    }

#if !defined(_WIN32) && !defined(__HAIKU__) // no limit for a file's size there
    // A full disk: told once, nothing lost, saved when there is room again.
    {
        fs::remove_all(folder);
        struct rlimit limit, small;
        Check(!getrlimit(RLIMIT_FSIZE, &limit), "limit");
        small = limit;
        small.rlim_cur = 20;
        const auto old = std::signal(SIGXFSZ, SIG_IGN);
        std::mutex mutex;
        std::vector<std::string> told;
        {
            ContainerHistories all(folder, containers, true);
            all.OnTrouble([&](const std::string& error) { std::lock_guard lock(mutex); told.push_back(error); });
            setrlimit(RLIMIT_FSIZE, &small);
            Check(!all.TurnOn(3).empty() && !all.Has(3), "it can't be switched on");
            setrlimit(RLIMIT_FSIZE, &limit);
            all.TurnOn(2);
            visit(all, 2, "first", now);
            Check(all.Flush().empty(), "room at first");
            setrlimit(RLIMIT_FSIZE, &small);
            visit(all, 2, "second", now);
            Check(!all.Flush().empty() && !all.Flush().empty(), "full");
            Check(Has(all.Find(2), "https://second.example/") && Has(ContainerHistories(folder, containers, false).Find(2), "https://first.example/"),
                "what was saved before is still there");
            visit(all, 2, "third", now);
            Check(!all.TurnOff(2).empty() && all.Has(2) && Has(all.Find(2), "https://third.example/"), "it can't be switched off");
            all.Clear([](Profile& records) { records.ClearHistory(); });
            Check(!all.Flush().empty() && !Anywhere(folder, "first.example") && !Anywhere(folder, "second.example"), "clearing all works all the same");
            Check(ContainerHistories(folder, containers, false).Has(2), "and it is still its own");
            visit(all, 2, "fourth", now);
            all.Flush();
            setrlimit(RLIMIT_FSIZE, &limit);
            // By itself, without a new change.
            for (int i = 0; i < 400 && !Anywhere(folder, "fourth.example"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
            Check(Anywhere(folder, "fourth.example"), "saved when there is room");
            Check(all.Flush().empty(), "no trouble left");
        }
        std::signal(SIGXFSZ, old);
        Check(told.size() == 2 && !told[0].empty() && told[1].empty(), "told once, and once that it is over");
    }
    // A file that cannot be opened is left as it is.
    if (geteuid()) {
        const auto text = Text(own);
        fs::permissions(own, fs::perms::none);
        {
            ContainerHistories all(folder, containers, true);
            Check(all.Has(2) && all.Find(2)->history.empty(), "its own, though it can't be read");
            visit(all, 2, "fifth", now);
        }
        fs::permissions(own, fs::perms::owner_all);
        Check(Text(own) == text, "not written over");
    }
#endif
    fs::remove_all(folder.parent_path());
    std::cout << checks << " checks\n";
}
