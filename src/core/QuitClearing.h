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
// With nothing chosen there is no file.
#include "Profile.h"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>

namespace summit::quitclearing {

struct Work {
    std::set<std::string> choices;  // Profile::clearOnQuit's
    std::set<std::string> kept;     // sites that stay signed in keep their cookies and data
    bool Has(const char* choice) const { return choices.contains(choice); }
    bool operator==(const Work&) const = default;
};

inline Work WorkOf(const Profile& profile)
{
    Work work { profile.clearOnQuit, {} };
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
        Keep(profile);
        return fLeft;
    }
    void Cleared(const Profile& profile)
    {
        fLeft.reset();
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
    std::optional<Work> Read() const
    {
        std::ifstream file(fPath, std::ios::binary);
        if (!file) return std::nullopt;
        const auto json = nlohmann::json::parse(file, nullptr, false);
        Work work;
        for (const auto& [name, into] : { std::pair { "choices", &work.choices }, { "kept", &work.kept } })
            if (json.is_object() && json.contains(name) && json[name].is_array())
                for (const auto& item : json[name])
                    if (item.is_string()) into->insert(item.get<std::string>());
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
            file << nlohmann::json { { "choices", work.choices }, { "kept", work.kept } }.dump();
            file.flush();
            if (!file) return false;
        }
        std::filesystem::rename(temporary, fPath, error);
        return !error;
    }

    std::filesystem::path fPath;
    std::optional<Work> fLeft, fWritten;
    bool fEnded = false;
};

} // namespace summit::quitclearing
