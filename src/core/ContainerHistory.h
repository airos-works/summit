#pragma once
// A container's own history (#1318): the pages visited in its tabs, where the
// addresses typed there led, and what was typed into forms, apart from the
// profile's. The container's cookies and site data are the engine's; its folder
// (<containers>/<number>, deleted by the engine with the container) has
//   own.json           {"version", "store", "ownHistory", "history",
//                      "typedRedirects"}, the last two as in profile.json;
//                      what this version does not know there, it keeps
//   own.json.1         the file before the last save
//   form-history.json  FormHistory.h
// and <containers>/own-history.json notes the containers that have one. So a
// file or folder that is lost or cannot be read is an empty history of the
// container's own: never the profile's.
#include "FormHistory.h"
#include "Profile.h"
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace summit {

// The switch's second sentence, under what is kept apart.
constexpr const char* kOwnHistoryShared = "Closed tabs and downloads stay in the shared lists. Not synced, and neither are its open tabs.";

// Instead of the page of an open tab whose container is not in the list any
// more (lost, or deleted by another version): it is never loaded with the
// profile's cookies unasked. Until the answer the tab keeps its container's
// number, and is neither synced nor cleaned up. name: the container's, which a
// pin knows (ContainerOfPin in Pins.h); empty where only the number is known.
std::string MissingContainerText(const std::string& name = {});
// Once for all that Open all opens: missing of its pages.
std::string MissingContainersText(size_t missing, size_t pages);
constexpr const char* kOpenWithoutContainer = "Open Without Container";
constexpr const char* kCloseContainerTab = "Close Tab";

// What the question before a container is deleted says; also for the one in
// docs/webextensions-containers.md, which lists what stays.
std::string DeleteContainerText(bool ownHistory);

// One owner, which serializes the calls; a thread of its own writes the files.
class ContainerHistories {
public:
    // folder: the engine's for the containers. containers: those there are (not
    // the temporary ones). writable false: changes are for the session only.
    ContainerHistories(std::filesystem::path folder, const std::vector<uint32_t>& containers, bool writable);
    ~ContainerHistories(); // saves
    ContainerHistories(const ContainerHistories&) = delete;
    ContainerHistories& operator=(const ContainerHistories&) = delete;
    // As ProfileWriter's: why saving fails, once, on the writing thread; then
    // nothing when it succeeded. It is tried again until it does.
    void OnTrouble(std::function<void(const std::string& error)>);

    // The containers with a history of their own, by number.
    std::vector<uint32_t> Containers() const;
    bool Has(uint32_t container) const { return fEntries.contains(container); }
    bool Empty() const { return fEntries.empty(); }
    // Its history and typedRedirects, the only things in it; null for a
    // container without: then the profile's are meant.
    const Profile* Find(uint32_t container) const;
    // Null as above.
    FormHistory* Forms(uint32_t container) const;

    // Begins empty. An error, and nothing changed, when it cannot be written.
    std::string TurnOn(uint32_t container);
    // Deletes it; the container's pages go to the profile's again. Merge()
    // before, and save the profile, to keep what is there.
    std::string TurnOff(uint32_t container);
    // The container was deleted: nothing of it is written any more, and what
    // is left of the files goes.
    void Removed(uint32_t container);
    // Adds a container's to the profile's, which keep their limits.
    // On false, keep the container and its files. The form merge failed.
    bool Merge(uint32_t container, Profile& profile, FormHistory* forms) const;

    // A visit, a title...: change says whether it did anything. Saved soon.
    // removal: it takes out what the copy beside the file is not to keep.
    bool Change(uint32_t container, const std::function<bool(Profile&)>& change, bool removal = false);
    // A clearing, as Profile::ScrubBackups has it: of one container, or of all.
    // Nothing of what it takes stays in the files either. Values of forms last
    // used from formsSince on go too (0: all; none: they stay).
    void Clear(const std::function<void(Profile&)>& removal, std::optional<uint32_t> container = std::nullopt,
        std::optional<int64_t> formsSince = std::nullopt);
    void ForgetSite(const std::string& site);
    // Writes what is waiting now; why it could not, or nothing.
    std::string Flush();

private:
    struct Entry {
        std::string store;
        bool loaded = false;
        // The file is of a newer Summit, or cannot be opened: left alone.
        bool keepFile = false;
        Profile records;
        std::string other; // the fields that are not known, a JSON object
        std::unique_ptr<FormHistory> forms;
    };
    struct Job {
        std::string store, other;
        Profile records;
        bool scrub = false;
    };
    std::filesystem::path File(uint32_t container) const;
    Entry& Loaded(uint32_t container) const;
    void Load(uint32_t container, Entry&) const;
    std::string SaveList(const std::map<uint32_t, std::string>&) const;
    void SaveSoon(uint32_t container, bool scrub);
    void Drop(uint32_t container);
    void Run();
    static void Write(const std::filesystem::path&, const Job&);

    const std::filesystem::path fFolder;
    const bool fWritable;
    mutable std::map<uint32_t, Entry> fEntries;

    std::mutex fMutex;
    std::condition_variable fChanged;
    std::map<uint32_t, Job> fPending;
    uint32_t fWriting = 0;
    bool fFlush = false, fStop = false;
    std::chrono::steady_clock::time_point fRetry;
    std::chrono::seconds fWait { 0 };
    std::string fError;
    std::function<void(const std::string&)> fTrouble;
    std::thread fThread;
};

} // namespace summit
