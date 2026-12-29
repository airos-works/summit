#include "core/QuitClearing.h"
#include <cstdlib>
#include <iostream>
#include <iterator>

using namespace summit;
using quitclearing::Note;
using quitclearing::Pending;
#define CHECK(x) do { if (!(x)) { std::cerr << __FILE__ << ':' << __LINE__ << ": " #x "\n"; std::exit(1); } } while (0)

// How many starts the file says have tried it; -1: no file, or one that says nothing of it.
static int TriesOnDisk(const std::filesystem::path& path)
{
    auto json = quitclearing::ReadNote(path).value_or(nullptr);
    if (json.is_array() && !json.empty()) json = nlohmann::json(json.front());
    return json.is_object() ? json.value("tries", -1) : -1;
}

int main()
{
    const auto folder = std::filesystem::temp_directory_path() / ("summit-quit-" + std::to_string(std::rand()) + "-" + std::to_string(std::time(nullptr)));
    std::filesystem::create_directories(folder);
    const auto file = folder / "clear-on-quit.json";
    Profile profile;
    {
        // Nothing chosen: nothing left over, nothing written.
        Note note(file);
        CHECK(!note.Begin(profile));
        note.Keep(profile);
        CHECK(std::filesystem::is_empty(folder));
        note.End();
        CHECK(std::filesystem::is_empty(folder));
    }
    {
        // Form values are a choice of their own (#1321): history leaves them.
        profile.clearOnQuit = { "history" };
        CHECK(!summit::quitclearing::WorkOf(profile).Has("forms"));
        profile.clearOnQuit.clear();
        profile.clearFormsOnQuit = true;
        {
            Note note(file);
            CHECK(!note.Begin(profile) && std::filesystem::exists(file));
        }
        profile.clearFormsOnQuit = false;
        Note note(file);
        const auto left = note.Begin(profile);
        CHECK(left && left->choices == std::set<std::string> { "forms" });
        note.Cleared(profile);
        CHECK(std::filesystem::is_empty(folder));
    }
    profile.clearOnQuit = { "history", "cookies" };
    profile.siteShields["mail.example"].keepSignedIn = true;
    profile.siteShields["other.example"].keepSignedIn = false;
    {
        // Noted from the start on. Then a kill.
        Note note(file);
        CHECK(!note.Begin(profile) && std::filesystem::exists(file));
    }
    {
        // The next start finds it, also with other settings by now, and another
        // kill before it is done leaves it there.
        Profile changed;
        changed.clearOnQuit = { "cache" };
        for (int start = 0; start < 2; ++start) {
            Note note(file);
            const auto left = note.Begin(changed);
            CHECK(left && left->Has("history") && left->Has("cookies") && left->Has("cache") == (start == 1));
            CHECK(left->kept == std::set<std::string> { "mail.example" });
        }
        Note note(file);
        CHECK(note.Begin(changed));
        note.Cleared(changed);
        Note next(file);
        CHECK(next.Begin(changed)->choices == std::set<std::string> { "cache" });
        // Turned off while Summit runs: a kill clears nothing.
        next.Cleared({});
        CHECK(std::filesystem::is_empty(folder));
        next.Keep(changed);
        CHECK(std::filesystem::exists(file));
        // Quit: gone, and the last save does not bring it back.
        next.End();
        next.Keep(changed);
        CHECK(std::filesystem::is_empty(folder));
    }
    {
        // A damaged file, and one of an earlier version, clear nothing.
        for (const char* text : { "", "{\"choices\":", "[]", "{\"types\":3,\"kept\":[]}", "{\"choices\":\"history\"}", "{\"choices\":[1]}" }) {
            std::ofstream(file, std::ios::binary) << text;
            Note note(file);
            CHECK(!note.Begin({}));
            CHECK(std::filesystem::is_empty(folder));
        }
    }
    const auto asked = folder / "clear-at-start.json";
    Pending::Clearing everything, site, other, hour;
    everything.kinds = { "cookies", "cache" };
    everything.kept = { "mail.example" };
    everything.until = 1766603600;
    site.forget = other.forget = true;
    site.sites = { "a.example" };
    other.sites = { "b.example" };
    hour = { false, { "cookies" }, {}, {}, { "c.example" }, 1766600000, 1766603600 };
    {
        // Nothing asked for, nothing written. What is done is gone.
        Pending pending(asked);
        CHECK(pending.Left().empty() && std::filesystem::is_empty(folder));
        const auto number = pending.Started(everything);
        CHECK(std::filesystem::exists(asked) && pending.Left().empty());
        pending.Finished(number);
        pending.Finished(number);
        CHECK(std::filesystem::is_empty(folder));
    }
    {
        // Four were asked for, one was done. Then a kill.
        Pending pending(asked);
        pending.Started(everything);
        const auto done = pending.Started(site);
        pending.Started(hour);
        pending.Started(other);
        pending.Finished(done);
        std::ifstream file(asked, std::ios::binary);
        const std::string text { std::istreambuf_iterator<char>(file), {} };
        CHECK(text.find("a.example") == std::string::npos && text.find("b.example") != std::string::npos);
    }
    {
        // The rest is there at the next start, until it is done, also when
        // that start is killed too. New ones go beside it.
        for (int start = 0; start < 2; ++start) CHECK(Pending(asked).Left().size() == 3);
        Pending pending(asked);
        const auto left = pending.Left();
        std::vector<Pending::Clearing> found;
        for (const auto& [number, clearing] : left) found.push_back(clearing);
        CHECK((found == std::vector { everything, hour, other }));
        const auto later = pending.Started(site);
        CHECK(!left.contains(later) && pending.Left() == left);
        for (const auto& [number, clearing] : left) pending.Finished(number);
        CHECK(pending.Left().empty() && Pending(asked).Left().size() == 1);
        pending.Finished(later);
        CHECK(std::filesystem::is_empty(folder));
    }
    // A damaged file clears nothing, and never more than was asked for.
    for (const char* text : { "", "[{\"kinds\":", "{\"kinds\":[\"cookies\"]}", "[3,null,{}]", "[{\"kinds\":[]}]", "[{\"kinds\":[1]}]",
             "[{\"kinds\":\"cookies\"}]", "[{\"kinds\":[\"cookies\"],\"sites\":[]}]", "[{\"kinds\":[\"cookies\"],\"sites\":[1]}]",
             "[{\"kinds\":[\"cookies\"],\"kept\":[]}]", "[{\"kinds\":[\"cookies\"],\"since\":\"x\"}]", "[{\"forget\":true}]",
             "[{\"kinds\":[\"cookies\"],\"unknown\":1}]" }) {
        std::ofstream(asked, std::ios::binary) << text;
        CHECK(Pending(asked).Left().empty());
    }
    // One damaged entry does not take the others with it.
    std::ofstream(asked, std::ios::binary) << "[{\"forget\":true},{\"forget\":true,\"sites\":[\"a.example\"]}]";
    CHECK(Pending(asked).Left().size() == 1 && Pending(asked).Left().begin()->second == site);
    // The engine answers with an error, or its network process ends and no
    // answer comes: nothing is Finished. Three starts try it, the fourth does
    // not; it says so once, and nothing stays noted.
    std::filesystem::remove(asked);
    Pending(asked).Started(site);
    for (int start = 0; start < quitclearing::kStarts; ++start) {
        Pending pending(asked);
        CHECK(pending.Left().size() == 1 && pending.Left().begin()->second == site && pending.GivenUp().empty());
        // Counted on disk before it is tried, or it would be tried for ever.
        CHECK(TriesOnDisk(asked) == start + 1);
    }
    {
        Pending pending(asked);
        CHECK(pending.Left().empty() && (pending.GivenUp() == std::vector { site }));
        CHECK(std::filesystem::is_empty(folder));
        CHECK(Pending(asked).GivenUp().empty());
    }
    {
        // Each one counts for itself: asked for later, tried from the start.
        Pending(asked).Started(site);
        Pending { asked };
        Pending(asked).Started(hour);
        Pending { asked };
        Pending pending(asked);
        CHECK((pending.GivenUp() == std::vector { site }) && pending.Left().size() == 1 && pending.Left().begin()->second == hour);
        pending.Finished(pending.Left().begin()->first);
        CHECK(std::filesystem::is_empty(folder));
    }
    {
        // The same for what goes when Summit quits. Cleared once, it counts
        // from the start again; given up, today's choices are noted anew.
        Profile profile;
        profile.clearOnQuit = { "cookies" };
        const auto file = folder / "clear-on-quit.json";
        CHECK(!Note(file).Begin(profile));
        for (int round = 0; round < 2; ++round) {
            for (int start = 1; start < quitclearing::kStarts; ++start) {
                CHECK(Note(file).Begin(profile));
                CHECK(TriesOnDisk(file) == start);
            }
            Note note(file);
            CHECK(note.Begin(profile) && !note.GivenUp());
            CHECK(TriesOnDisk(file) == quitclearing::kStarts);
            if (round == 0) note.Cleared(profile);
        }
        Note note(file);
        CHECK(!note.Begin(profile) && note.GivenUp() && note.GivenUp()->Has("cookies"));
        CHECK(Note(file).Begin(profile));
        note.End();
        CHECK(std::filesystem::is_empty(folder));
    }
    // No room for the note: the clearing goes on.
    Pending nowhere(folder / "missing" / "clear-at-start.json");
    nowhere.Finished(nowhere.Started(site));
    std::filesystem::remove_all(folder);
}
