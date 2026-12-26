#pragma once
// "When Summit quits, clear" (#328), also when Summit did not get to quit: a
// crash, a kill, a power cut or a clearing that did not finish (#819).
// clear-on-quit.json beside the profile says, from the start on, what is to
// be cleared. It goes when that is done. One that is there at a start is left
// over: that much is cleared before the first page loads.
//
//   start:   note.Begin(profile) -> what is left over (history and downloads
//            are the front end's, then the engine's data); note.Cleared()
//            when it is gone
//   running: note.Keep(profile) with every save (writes only a change)
//   quit:    clear, then note.End() when all is gone
//
// With nothing chosen there is no file. When three starts in a row did not get
// it done (the engine fails, or does not answer), the next one does not try
// again: GivenUp() says what stayed, for the front end to tell the person.
#include "Profile.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace summit::quitclearing {

// So many starts try a clearing that does not get done.
inline constexpr int kStarts = 3;

// The file is closed when this returns: Windows neither replaces nor removes a
// file that is open. nullopt: there is none.
inline std::optional<nlohmann::json> ReadNote(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    return nlohmann::json::parse(file, nullptr, false);
}

struct Work {
    std::set<std::string> choices;  // Profile::clearOnQuit's, and "forms" (clearFormsOnQuit)
    std::set<std::string> kept;     // sites that stay signed in keep their cookies and data
    bool Has(const char* choice) const { return choices.contains(choice); }
    bool operator==(const Work&) const = default;
};

inline Work WorkOf(const Profile& profile)
{
    Work work { profile.clearOnQuit, {} };
    if (profile.clearFormsOnQuit) work.choices.insert("forms");
    if (!work.choices.empty())
        for (const auto& [site, shields] : profile.siteShields)
            if (shields.keepSignedIn) work.kept.insert(site);
    return work;
}

class Note {
public:
    explicit Note(std::filesystem::path path) : fPath(std::move(path)) { }

    // Before anything of the profile is shown. What another start left over
    // stays noted until Cleared.
    std::optional<Work> Begin(const Profile& profile)
    {
        fLeft = Read();
        if (fLeft && fLeft->choices.empty()) fLeft.reset();
        if (fLeft && fTries >= kStarts) fGivenUp = std::exchange(fLeft, std::nullopt);
        fTries = fLeft ? fTries + 1 : 0;
        Keep(profile);
        return fLeft;
    }
    // After Begin: what is not tried any more.
    const std::optional<Work>& GivenUp() const { return fGivenUp; }
    void Cleared(const Profile& profile)
    {
        fLeft.reset();
        fTries = 0;
        fWritten.reset();
        Keep(profile);
    }
    void Keep(const Profile& profile)
    {
        if (fEnded) return;
        auto work = WorkOf(profile);
        if (fLeft) {
            work.choices.insert(fLeft->choices.begin(), fLeft->choices.end());
            work.kept.insert(fLeft->kept.begin(), fLeft->kept.end());
        }
        if (work.choices.empty()) work.kept.clear();
        if (fWritten == work) return;
        if (Write(work)) fWritten = std::move(work);
    }
    void End()
    {
        fEnded = true;
        Write({});
    }

private:
    std::optional<Work> Read()
    {
        const auto note = ReadNote(fPath);
        if (!note) return std::nullopt;
        const auto& json = *note;
        Work work;
        for (const auto& [name, into] : { std::pair { "choices", &work.choices }, { "kept", &work.kept } })
            if (json.is_object() && json.contains(name) && json[name].is_array())
                for (const auto& item : json[name])
                    if (item.is_string()) into->insert(item.get<std::string>());
        if (json.is_object() && json.contains("tries") && json["tries"].is_number_unsigned())
            fTries = static_cast<int>(std::min<uint64_t>(json["tries"].get<uint64_t>(), kStarts));
        return work;
    }
    // Whole or not at all: a half file would lose what is to be cleared.
    bool Write(const Work& work) const
    {
        std::error_code error;
        if (work.choices.empty()) {
            std::filesystem::remove(fPath, error);
            return !error;
        }
        auto temporary = fPath;
        temporary += ".new";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            nlohmann::json json { { "choices", work.choices }, { "kept", work.kept } };
            if (fTries) json["tries"] = fTries;
            file << json.dump();
            file.flush();
            if (!file) return false;
        }
        std::filesystem::rename(temporary, fPath, error);
        return !error;
    }

    std::filesystem::path fPath;
    std::optional<Work> fLeft, fWritten, fGivenUp;
    int fTries = 0;     // starts that tried what is left over, this one too
    bool fEnded = false;
};

// What was asked to be cleared while Summit runs (Forget This Site, Clear
// Website Data) and is not done yet: clear-at-start.json beside the profile.
// Written before the clearing starts, so that a quit, a crash or a kill right
// after it loses nothing; gone when the engine has answered.
//
//   start:   for what Left() gives: clear it before the first page loads,
//            then Finished(its number)
//   running: number = Started(clearing); clear; Finished(number)
//   quit:    wait for the answers for a moment. What is left stays noted.
//
// A clearing that fails, or gets no answer, is not Finished: the next start
// tries it again, three times at most. GivenUp() is what is not tried any
// more, for the front end to tell the person.
//
// Not for private windows: their data is in no file, and neither is this.
class Pending {
public:
    struct Clearing {
        bool forget = false;            // Forget This Site: all kinds
        std::set<std::string> kinds;    // else these, with the front end's names
        std::set<std::string> sites;    // empty: every site
        std::set<std::string> kept;     // but not these
        std::set<std::string> visited;  // with since: the sites visited in that time
        int64_t since = 0;              // seconds; 0: from the beginning
        int64_t until = 0;              // when it was asked for: what came later stays, where the engine can tell
        bool operator==(const Clearing&) const = default;
    };
    using Clearings = std::map<uint64_t, Clearing>;

    explicit Pending(std::filesystem::path path) : fPath(std::move(path))
    {
        const auto note = ReadNote(fPath);
        if (!note) return;
        if (note->is_array())
            for (const auto& item : *note) {
                int tries = 0;
                auto clearing = Read(item, tries);
                if (!clearing) continue;
                if (tries >= kStarts) {
                    fGivenUp.push_back(std::move(*clearing));
                    continue;
                }
                fAll[++fLast] = std::move(*clearing);
                fTries[fLast] = tries + 1;
            }
        fLeft = fAll;
        // Counted before it is tried: that may end the browser too.
        if (!fLeft.empty() || !fGivenUp.empty()) Write();
    }
    // What another run left over. It stays noted until Finished.
    const Clearings& Left() const { return fLeft; }
    // What three starts could not clear. It is noted no longer.
    const std::vector<Clearing>& GivenUp() const { return fGivenUp; }
    // When the note cannot be written, the clearing goes on all the same.
    uint64_t Started(Clearing clearing)
    {
        fAll[++fLast] = std::move(clearing);
        Write();
        return fLast;
    }
    void Finished(uint64_t number)
    {
        fLeft.erase(number);
        if (fAll.erase(number)) Write();
    }

private:
    // A damaged entry is dropped: without its sites, say, it would clear more
    // than was asked for.
    static std::optional<Clearing> Read(const nlohmann::json& item, int& tries)
    {
        if (!item.is_object()) return std::nullopt;
        Clearing clearing;
        for (const auto& [name, value] : item.items()) {
            if (name == "forget" && value.is_boolean()) clearing.forget = value.get<bool>();
            else if (name == "since" && value.is_number_integer()) clearing.since = value.get<int64_t>();
            else if (name == "until" && value.is_number_integer()) clearing.until = value.get<int64_t>();
            else if (name == "tries" && value.is_number_unsigned()) tries = static_cast<int>(std::min<uint64_t>(value.get<uint64_t>(), kStarts));
            else if (auto* into = name == "kinds" ? &clearing.kinds : name == "sites" ? &clearing.sites : name == "kept" ? &clearing.kept
                    : name == "visited" ? &clearing.visited : nullptr; into && value.is_array() && !value.empty()) {
                for (const auto& string : value) {
                    if (!string.is_string() || string.get_ref<const std::string&>().empty()) return std::nullopt;
                    into->insert(string.get<std::string>());
                }
            } else return std::nullopt;
        }
        if (clearing.forget ? clearing.sites.empty() : clearing.kinds.empty()) return std::nullopt;
        return clearing;
    }
    void Write() const
    {
        std::error_code error;
        if (fAll.empty()) {
            std::filesystem::remove(fPath, error);
            return;
        }
        auto json = nlohmann::json::array();
        for (const auto& [number, clearing] : fAll) {
            auto item = nlohmann::json::object();
            if (clearing.forget) item["forget"] = true;
            for (const auto& [name, strings] : { std::pair { "kinds", &clearing.kinds }, { "sites", &clearing.sites }, { "kept", &clearing.kept },
                     { "visited", &clearing.visited } })
                if (!strings->empty()) item[name] = *strings;
            for (const auto& [name, time] : { std::pair { "since", clearing.since }, { "until", clearing.until } })
                if (time) item[name] = time;
            if (const auto tries = fTries.find(number); tries != fTries.end()) item["tries"] = tries->second;
            json.push_back(std::move(item));
        }
        auto temporary = fPath;
        temporary += ".new";
        bool written = false;
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file << json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            file.flush();
            written = bool(file);
        }
        if (written) std::filesystem::rename(temporary, fPath, error);
        // A site's name stays in no file longer than needed.
        if (!written || error) std::filesystem::remove(temporary, error);
    }

    std::filesystem::path fPath;
    Clearings fAll, fLeft;
    std::map<uint64_t, int> fTries;     // of what is left over: the starts that tried it, this one too
    std::vector<Clearing> fGivenUp;
    uint64_t fLast = 0;
};

} // namespace summit::quitclearing
