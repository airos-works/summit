#include "EnergySaver.h"
#include "CloudSync.h"
#include "Favicon.h"
#include "LinkPrivacy.h"
#include <utility>
#include "SyncRecords.h"
#include "ProfileWriter.h"
#include "SyncTransport.h"
#include "SyncVault.h"
#include "Address.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

namespace summit::sync {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto kLocalError = "Couldn’t read the encrypted sync account on this device.";
constexpr auto kLost = "The vault is missing or has been replaced. Check the drive and restore the original vault.";
constexpr auto kChanged = "Browser data changed during sync. Sync again to merge the latest edits.";
constexpr auto kLocked = "Unlock your device’s password store before syncing sign-ins.";
constexpr auto kLimit = 32 * 1024 * 1024;

Json Parse(std::string bytes)
{
    // Cap nesting before the JSON library constructs a recursive tree.
    auto document = Json::parse(bytes, [](int depth, Json::parse_event_t, Json&) {
        if (depth > 40) throw Error("The sync data is too deeply nested.");
        return true;
    }, false);
    Erase(bytes);
    if (!document.is_object()) throw Error("The encrypted sync data is damaged.");
    return document;
}

bool Known(const std::string& id)
{
    return std::any_of(std::begin(kProviders), std::end(kProviders), [&](const auto& p) { return id == p.id; });
}

// Derives the vault keys from the sync password, or takes the keys that
// a platform key store kept from an earlier unlock (Stores::protect).
struct Keys {
    std::string_view passphrase, local{}, cloud{};
    bool remembered = false;
    void Apply(VaultKey& key, std::string_view vault, std::string_view salt, bool device) const
    {
        if (remembered) key.Import(device ? local : cloud, vault, device);
        else key.Derive(passphrase, vault, salt, device);
    }
};

struct Account {
    std::string username, vault, provider, device, localSalt, header;
    uint32_t categories = 0;
    std::chrono::minutes interval = kDefaultInterval;
    bool paused = false;
    int64_t lastSync = 0;
    Transport::Session session;
    VaultKey local, cloud;
    Checkpoint checkpoint;
    // The profile and encrypted account are two atomic files. If a crash
    // separates their commits, only the profile with this receipt can
    // promote the proposed baseline and imported bookmark IDs.
    std::string receipt;
    std::optional<Checkpoint> applying;
    // The receipt of the profile that the checkpoint is about. Another one,
    // or none, means that the file was lost or put back from a copy.
    std::string profileReceipt;
    // The mark that the store of the sign-ins got with the last sync that
    // changed them (Stores::readMark). Empty before the first one.
    std::string signInsMark;
    // Open tabs and Send to Device (SyncTabs.h). Tabs on their way out, tabs
    // that the profile may not have saved yet, the ids of those it has, and
    // what is known of the other devices.
    std::string deviceName;
    std::vector<SentTab> outbox, inbox;
    std::vector<std::string> shown;
    std::set<std::string> forget;
    std::vector<DeviceTabs> devices;

    ~Account()
    {
        for (auto& entry : session) Erase(entry.second);
    }

    void Save(const std::filesystem::path& path) const
    {
        Json document{{"version", 1}, {"device", device}, {"provider", provider}, {"session", session},
            // Apart, as a version without Tabs refuses a category it does not
            // know and could not be unlocked.
            {"categories", categories & ~uint32_t(Tabs)}, {"tabs", {{"on", (categories & Tabs) != 0}, {"name", deviceName},
                {"outbox", outbox}, {"inbox", inbox}, {"shown", shown}, {"forget", forget}, {"devices", devices}}}, {"automatic", interval != 0min}, {"intervalMinutes", interval.count()},
            {"paused", paused}, {"lastSync", lastSync}, {"header", Base64(header)}, {"checkpoint", checkpoint}};
        if (!profileReceipt.empty()) document["profileReceipt"] = profileReceipt;
        if (!signInsMark.empty()) document["signInsMark"] = signInsMark;
        if (applying) {
            document["receipt"] = receipt;
            document["applying"] = *applying;
        }
        auto clear = document.dump();
        if (clear.size() > kLimit - 64) throw Error("Sync needs more space for its local records.");
        auto encrypted = local.Seal("account", clear);
        Erase(clear);
        try {
            std::filesystem::create_directories(path.parent_path());
            WriteProfileFile(path, "SSP1" + localSalt + encrypted);
        } catch (...) {
            throw Error("Couldn’t save sync settings. Check the profile folder and available space.");
        }
    }

    void Load(const std::filesystem::path& path, const Keys& keys)
    {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto length = file.tellg();
        if (!file || length <= 20 || length > kLimit) throw Error(kLocalError);
        std::string bytes(static_cast<size_t>(length), '\0');
        if (!file.seekg(0).read(bytes.data(), length) || !bytes.starts_with("SSP1")) throw Error(kLocalError);
        localSalt = bytes.substr(4, VaultKey::kSaltSize);
        keys.Apply(local, vault, localSalt, true);
        auto doc = Parse(local.Open("account", std::string_view(bytes).substr(4 + VaultKey::kSaltSize)));
        if (doc.at("version") != 1) throw Error("Update Summit to read these sync settings.");
        doc.at("device").get_to(device);
        doc.at("provider").get_to(provider);
        doc.at("categories").get_to(categories);
        if (const auto tabs = doc.find("tabs"); tabs != doc.end() && tabs->is_object()) {
            if (tabs->value("on", false)) categories |= Tabs;
            deviceName = CleanDeviceName(tabs->value("name", std::string()));
            tabs->at("outbox").get_to(outbox);
            tabs->at("inbox").get_to(inbox);
            tabs->at("shown").get_to(shown);
            tabs->at("forget").get_to(forget);
            tabs->at("devices").get_to(devices);
        }
        // Older accounts stored just the switch. Keep writing it so older
        // clients also respect a disabled timer.
        if (!doc.at("automatic").get<bool>()) interval = 0min;
        else if (const auto it = doc.find("intervalMinutes"); it != doc.end() && it->is_number_integer()) {
            for (const auto& choice : kIntervals)
                if (choice.interval > 0min && *it == choice.interval.count()) interval = choice.interval;
        }
        doc.at("paused").get_to(paused);
        doc.at("session").get_to(session);
        doc.at("lastSync").get_to(lastSync);
        doc.at("checkpoint").get_to(checkpoint);
        if (doc.contains("profileReceipt")) {
            doc.at("profileReceipt").get_to(profileReceipt);
            if (!IsHex(profileReceipt, 32)) throw Error(kLocalError);
        }
        if (doc.contains("signInsMark")) doc.at("signInsMark").get_to(signInsMark);
        if (doc.contains("applying")) {
            doc.at("receipt").get_to(receipt);
            if (!IsHex(receipt, 32)) throw Error(kLocalError);
            applying.emplace(doc.at("applying").get<Checkpoint>());
        }
        const auto decoded = linkprivacy::Base64Decode(doc.at("header").get_ref<const std::string&>());
        if (!decoded || !IsHex(device, 32) || !Known(provider) || session.empty()) throw Error(kLocalError);
        Header(*decoded, keys);
    }

    void Header(const std::string& bytes, const Keys& keys)
    {
        if (!bytes.starts_with("SSV1") || bytes.size() <= 20 || bytes.size() > 128) throw Error(kLost);
        keys.Apply(cloud, vault, bytes.substr(4, VaultKey::kSaltSize), false);
        if (cloud.Open("vault", std::string_view(bytes).substr(4 + VaultKey::kSaltSize)) != "Summit Sync 1")
            throw Error(kLost);
        header = bytes;
    }

    void Pair(Transport& remote, const Setup& setup)
    {
        const auto files = remote.List();
        if (setup.create) {
            if (!files.empty()) throw Error("A vault already exists for this username. Choose Join instead.");
            const auto salt = RandomBytes(VaultKey::kSaltSize);
            cloud.Derive(setup.passphrase, vault, salt, false);
            header = "SSV1" + salt + cloud.Seal("vault", "Summit Sync 1");
            remote.Write("vault", header);
        } else {
            if (!files.contains("vault")) throw Error("No vault found. Check the drive, sync username and OAuth client.");
            Header(remote.Read("vault"), Keys{setup.passphrase});
        }
    }
};
}

void Connection::Clear()
{
    for (auto* value : {&password, &code, &mailbox, &clientSecret, &account, &clientID, &url}) Erase(*value);
}

void Setup::Clear()
{
    storage.Clear();
    Erase(passphrase);
    Erase(confirmation);
    Erase(username);
}

struct Service::Impl {
    enum class Action { Connect, Unlock, Restore, Reauthorize, Configure, Schedule, Sync, KeepLocal, KeepOther, Pause, Resume, Lock, Disconnect };
    enum class Step { Idle, Snapshot, Apply, Saving };
    const std::filesystem::path path, unlockPath, helper;
    const Stores stores;
    const uint32_t available;
    mutable std::mutex mutex;
    std::condition_variable changed;
    std::atomic<bool> cancelled {false};
    Status status;
    std::string pendingPassword;
    PasswordChoices choices;
    std::string authorization;
    std::unique_ptr<Account> account;
    std::thread thread;
    Clock::time_point due = Clock::time_point::max();
    Step step = Step::Idle;
    Snapshot* input = nullptr;
    MergeResult* output = nullptr;
    bool saved = false, raced = false;
    // Between the profile thread and the worker, with the mutex held.
    std::vector<SentTab> sending;
    std::set<std::string> forgetting;
    std::vector<DeviceTabs> devices;

    Impl(std::filesystem::path dir, std::filesystem::path executable, Stores storage)
        : path(dir / "sync-account.bin"), unlockPath(dir / "sync-unlock.bin"), helper(std::move(executable))
        , stores(std::move(storage))
        , available((kProfileData & (stores.forms ? kAllData : ~uint32_t(Forms)))
            | (stores.read && stores.save ? stores.available & (Logins | Passkeys) : 0) | (stores.openTabs ? uint32_t(Tabs) : 0))
    {
        status.deviceName = CleanDeviceName(stores.deviceName);
        std::error_code error;
        status.connected = status.locked = std::filesystem::exists(path, error) || error;
        if (status.locked) status.message = "Unlock to resume sync.";
        else Forget();
    }

    // Best effort. Without the record the next launch asks for the password.
    void Remember() const
    {
        if (!stores.protect || !account) return;
        std::string record, sealed;
        try {
            auto local = account->local.Export(), cloud = account->cloud.Export();
            record = "SSK1" + local + cloud + account->device + account->username;
            Erase(local);
            Erase(cloud);
            if (stores.protect(true, record, sealed) && !sealed.empty() && sealed.size() < 4096)
                WriteProfileFile(unlockPath, "SSU1" + sealed);
        } catch (...) {
        }
        Erase(record);
    }

    void Forget() const
    {
        std::error_code error;
        std::filesystem::remove(unlockPath, error);
    }

    // The system's key store works, but does not open the keys it once kept
    // here: the profile's folder was copied to this computer (or the system's
    // password was reset). Two devices with one identifier would overwrite
    // each other's file in the vault, so this one gets its own (#961). A key
    // store that is only locked or away says nothing. Nothing about the
    // computer itself is read or kept.
    bool ForeignKeys() const
    {
        std::ifstream file(unlockPath, std::ios::binary);
        std::string sealed{std::istreambuf_iterator<char>(file), {}}, record;
        if (!stores.protect || !sealed.starts_with("SSU1") || sealed.size() > 4096) return false;
        const bool open = stores.protect(false, std::string_view(sealed).substr(4), record);
        Erase(record);
        return !open && stores.protect(true, "Summit", record) && stores.protect(false, std::string(record), record) && record == "Summit";
    }

    // The account must still be the one the record was made for. Only
    // a record that cannot open it is forgotten. An unavailable key
    // store (a locked phone) leaves it for the next attempt.
    void Restore(Account& joining) const
    {
        constexpr auto kKeys = 4 + 2 * VaultKey::kKeySize, kRecord = kKeys + 32;
        std::string sealed, record;
        {
            std::ifstream file(unlockPath, std::ios::binary);
            sealed.assign(std::istreambuf_iterator<char>(file), {});
        }
        if (!stores.protect || !sealed.starts_with("SSU1") || sealed.size() > 4096) {
            Forget();
            throw Error("Unlock to resume sync.");
        }
        if (!stores.protect(false, std::string_view(sealed).substr(4), record))
            throw Error("This device’s key store isn’t available. Unlock to resume sync.");
        try {
            if (record.size() <= kRecord || !record.starts_with("SSK1")) throw Error(kLocalError);
            joining.username = record.substr(kRecord);
            joining.vault = VaultID(joining.username);
            const std::string_view keys(record);
            joining.Load(path, Keys{{}, keys.substr(4, VaultKey::kKeySize),
                keys.substr(4 + VaultKey::kKeySize, VaultKey::kKeySize), true});
            if (joining.device != keys.substr(kKeys, 32)) throw Error(kLocalError);
        } catch (...) {
            Erase(record);
            Forget();
            throw Error("Unlock to resume sync.");
        }
        Erase(record);
    }

    ~Impl()
    {
        Cancel();
        if (thread.joinable()) thread.join();
        if (stores.enablePasskeyBackup) stores.enablePasskeyBackup(false);
    }

    void Cancel()
    {
        std::lock_guard lock(mutex);
        cancelled = true;
        authorization.clear();
        changed.notify_one();
    }

    void Report(const std::string& message)
    {
        std::lock_guard lock(mutex);
        status.message = message;
    }

    std::string DeviceName() const
    {
        return account && !account->deviceName.empty() ? account->deviceName : CleanDeviceName(stores.deviceName);
    }

    // Worker: puts sent tabs into the profile, which keeps them until a
    // window has opened them (Profile::sentTabs). Returns once that is on
    // disk; until then the caller keeps them in the inbox. The profile knows
    // one it was given before.
    void Deliver(Snapshot& snapshot, const std::vector<SentTab>& tabs)
    {
        if (tabs.empty()) return;
        MergeResult result;
        result.changed = kSaveOnly;
        result.tabs.arrived = tabs;
        Exchange(snapshot, &result);
        for (const auto& tab : tabs) account->shown.push_back(tab.id);
        if (account->shown.size() > 128) account->shown.erase(account->shown.begin(), account->shown.end() - 128);
    }

    void Check() const
    {
        if (cancelled) throw Error("Sync cancelled.");
    }

    void Validate(uint32_t bits, std::chrono::minutes interval) const
    {
        if (!bits) throw Error("Choose at least one type of browser data.");
        if (bits & ~available) throw Error("A selected store is unavailable on this device.");
        if (std::none_of(std::begin(kIntervals), std::end(kIntervals),
            [&](const auto& choice) { return choice.interval == interval; }))
            throw Error("Choose a valid sync interval.");
    }

    void ScheduleNext(bool retry)
    {
        due = Clock::time_point::max();
        if (account && account->interval > 0min && !account->paused && !status.signIn && pendingPassword.empty())
            // Less often while Energy Saver saves (#626).
            due = Clock::now() + (retry ? 60min : account->interval * (energy::SavingNow() ? energy::kBackgroundWorkFactor : 1));
    }

    void Start(Action action, Setup setup = {})
    {
        std::lock_guard lock(mutex);
        if (status.busy || ((action == Action::Connect) && status.connected)
            || ((action == Action::Unlock || action == Action::Restore) && !status.locked)
            || (action != Action::Connect && action != Action::Unlock && action != Action::Restore
                && action != Action::Disconnect && !account)) {
            setup.Clear();
            return;
        }
        if (thread.joinable()) thread.join();
        // A timer edit is local. It must not send pending data, prompt for
        // sign-ins or dismiss a conflict that still needs a decision.
        // So is another name for this device: it goes along with the tabs.
        if (action == Action::Configure && setup.categories == status.categories)
            action = Action::Schedule;
        if (action != Action::Schedule) {
            if (action == Action::KeepLocal || action == Action::KeepOther) {
                if (pendingPassword.empty() || (action == Action::KeepOther && !status.hasSingleAlternative)) return;
                choices[pendingPassword] = action == Action::KeepLocal;
            } else choices.clear();
            pendingPassword.clear();
            status.passwordConflict.clear();
            status.failed = false;
            status.message = "Preparing sync…";
        } else if (!status.failed) status.message = "Saving sync interval…";
        cancelled = false;
        status.busy = true;
        try {
            thread = std::thread([this, action, options = std::move(setup)]() mutable {
                std::string message;
                PasswordConflict conflict;
                bool failed = false, signIn = false;
                try {
                    message = Run(action, options);
                } catch (const PasswordConflict& e) {
                    failed = true;
                    conflict = e;
                    message = "Different passwords were saved for the same account.";
                } catch (const SignInNeeded& e) {
                    failed = signIn = true;
                    message = e.what();
                } catch (const Error& e) {
                    failed = true;
                    message = e.what();
                } catch (...) {
                    failed = true;
                    message = "Couldn’t process the sync data. Check the vault and try again.";
                }
                options.Clear();
                if (stores.enablePasskeyBackup && (action != Action::Schedule || failed))
                    stores.enablePasskeyBackup(account && !account->paused && (account->categories & Passkeys));
                std::lock_guard finish(mutex);
                if (action == Action::Schedule) {
                    status.busy = false;
                    status.interval = account->interval;
                    status.paused = account->paused;
                    status.deviceName = DeviceName();
                    // Keep the reason for an outstanding retry or sign-in
                    // visible even after saving the new interval.
                    if (failed || !status.failed || account->paused) {
                        status.failed = failed;
                        status.message = message;
                    }
                    ScheduleNext(status.failed);
                    // The owner's next pulse may now come at another time.
                    if (stores.wake) stores.wake();
                    return;
                }
                step = Step::Idle;
                input = nullptr;
                output = nullptr;
                authorization.clear();
                status = {};
                std::error_code error;
                status.connected = account || std::filesystem::exists(path, error) || error;
                status.locked = status.connected && !account;
                status.message = cancelled ? "Sync cancelled." : message;
                status.failed = failed && !cancelled;
                status.signIn = signIn;
                if (!cancelled && !conflict.fingerprint.empty()) {
                    pendingPassword = std::move(conflict.fingerprint);
                    status.passwordConflict = std::move(conflict.label);
                    status.hasSingleAlternative = conflict.hasSingleAlternative;
                } else choices.clear();
                if (account) {
                    status.username = account->username;
                    status.provider = account->provider;
                    status.categories = account->categories;
                    status.interval = account->interval;
                    status.paused = account->paused;
                    status.lastSync = account->lastSync;
                    devices = account->devices;
                } else {
                    devices.clear();
                    sending.clear();
                    forgetting.clear();
                }
                status.deviceName = DeviceName();
                ScheduleNext(failed);
                // Sent while this one was running.
                if (!failed && !cancelled && account && !account->paused && (!sending.empty() || !forgetting.empty())) due = Clock::now();
                // Finished: owners that sleep until the next sync (#621)
                // pulse once more to learn when that is.
                if (stores.wake) stores.wake();
            });
        } catch (...) {
            status.busy = false;
            status.failed = true;
            status.message = "Couldn’t start the sync worker.";
        }
    }

    void Exchange(Snapshot& snapshot, MergeResult* result)
    {
        std::unique_lock lock(mutex);
        Check();
        input = &snapshot;
        output = result;
        saved = raced = false;
        step = result ? Step::Apply : Step::Snapshot;
        if (stores.wake) stores.wake();
        changed.wait(lock, [&] { return step == Step::Idle || cancelled; });
        step = Step::Idle;
        input = nullptr;
        output = nullptr;
        Check();
        if (raced) throw Error(kChanged);
        if (result && !saved) throw Error("Couldn’t save the updated profile. Check available space before syncing again.");
    }

    std::string Run(Action action, Setup& setup);
    std::string Sync(Transport& remote);
};

std::string Service::Impl::Run(Action action, Setup& setup)
{
    if (action == Action::Lock) {
        account.reset();
        Forget();
        return "Sync locked. Unlock to resume.";
    }
    if (action == Action::Disconnect) {
        std::error_code error;
        std::filesystem::remove(path, error);
        Forget();
        if (error) throw Error("Couldn’t remove the encrypted account file.");
        account.reset();
        return "Disconnected. Your browser data and the vault on your drive were kept.";
    }
    if (action == Action::Pause || action == Action::Resume || action == Action::Configure || action == Action::Schedule) {
        const auto categories = account->categories;
        const auto interval = account->interval;
        const auto name = account->deviceName;
        if (action == Action::Configure || action == Action::Schedule) {
            Validate(setup.categories, setup.interval);
            account->categories = setup.categories;
            account->interval = setup.interval;
            if (auto given = CleanDeviceName(setup.deviceName); !given.empty()) account->deviceName = std::move(given);
        } else account->paused = action == Action::Pause;
        try {
            account->Save(path);
        } catch (...) {
            // Never enable a new store or resume a transfer if consent
            // could not be saved. The previous settings remain on disk.
            account->categories = categories;
            account->interval = interval;
            account->deviceName = name;
            account->paused = true;
            throw Error("Couldn’t save the changes. Sync is paused for this session. Check available space and try again.");
        }
        if (account->paused)
            return action == Action::Pause ? "Sync paused on this device." : "Changes saved. Sync is paused.";
        if (action == Action::Schedule) return "Sync interval saved.";
    }
    std::unique_ptr<Account> joining;
    if (action == Action::Connect || action == Action::Unlock || action == Action::Restore) {
        joining = std::make_unique<Account>();
        Report("Unlocking…");
        if (action == Action::Restore) Restore(*joining);
        else {
            joining->username = setup.username;
            joining->vault = VaultID(setup.username);
        }
        if (action != Action::Connect) {
            if (action == Action::Unlock) joining->Load(path, Keys{setup.passphrase});
            if (action == Action::Unlock && ForeignKeys()) {
                joining->device = Hex(RandomBytes(16));
                joining->Save(path);
                Forget(); // once, also if the new keys cannot be kept
            }
            Validate(joining->categories, joining->interval);
            account = std::move(joining);
            setup.Clear();
            if (action == Action::Unlock) Remember();
            if (account->paused) return "Unlocked. Sync is paused.";
        } else {
            Validate(setup.categories, setup.interval);
            if (std::filesystem::exists(path)) throw Error("Disconnect this profile first.");
            if (setup.create && setup.confirmation != setup.passphrase) throw Error("The two sync passwords do not match.");
            if (!Known(setup.storage.provider)) throw Error("Choose a storage provider.");
            if (setup.passphrase == setup.storage.password || setup.passphrase == setup.storage.mailbox)
                throw Error("Choose a sync password different from your storage password.");
            joining->categories = setup.categories;
            joining->interval = setup.interval;
            joining->deviceName = CleanDeviceName(setup.deviceName);
            joining->provider = setup.storage.provider;
            joining->device = Hex(RandomBytes(16));
            joining->localSalt = RandomBytes(VaultKey::kSaltSize);
            joining->local.Derive(setup.passphrase, joining->vault, joining->localSalt, true);
        }
    }
    Check();
    auto& active = joining ? *joining : *account;
    const bool authorize = joining || action == Action::Reauthorize;
    if (authorize && active.provider != setup.storage.provider) throw Error("Sign in to the same provider.");
    if (!authorize) setup.storage.provider = active.provider;
    Report(authorize ? "Signing in to storage…" : "Connecting to storage…");
    bool ready = !authorize;
    Transport::Session session;
    Transport remote(helper, cancelled, [this](std::string address) {
        std::lock_guard lock(mutex);
        Check();
        status.message = "Finish signing in on the Google tab.";
        authorization = std::move(address);
        if (stores.wake) stores.wake();
    }, [&](Transport::Session updated) {
        // A Proton refresh token is single-use. Persist a successful
        // renewal even when a later transfer fails.
        if (!ready) session = std::move(updated);
        else if (active.session != updated && !updated.empty()) {
            active.session = std::move(updated);
            active.Save(path);
        }
    });
    remote.Open(active.vault, setup.storage, authorize ? Transport::Session() : active.session);
    setup.storage.Clear();
    Check();
    if (authorize) {
        Report("Checking the vault…");
        if (joining) active.Pair(remote, setup);
        else if (active.header != remote.Read("vault")) throw Error(kLost);
        if (session.empty()) throw Error("The provider didn’t return a session.");
        active.session = std::move(session);
        active.Save(path);
        if (joining) {
            account = std::move(joining);
            Remember();
        }
        ready = true;
    }
    setup.Clear();
    if (active.paused) return "Signed in. Sync is paused.";
    return Sync(remote);
}

std::string Service::Impl::Sync(Transport& remote)
{
    Check();
    Report("Checking for changes…");
    auto files = remote.List();
    if (!files.erase("vault") || remote.Read("vault") != account->header) throw Error(kLost);
    Archive archive;
    size_t bytes = 0;
    for (const auto& file : files) {
        Check();
        auto data = remote.Read(file);
        bytes += data.size();
        if (bytes > 96 * 1024 * 1024) throw Error("Too many outstanding sync changes. Check for duplicate files on your drive.");
        archive.Include(Parse(account->cloud.Open(file, data)), file);
    }
    archive.CheckContinuity(account->checkpoint);
    const uint32_t groups = account->categories;
    const uint32_t secrets = groups & (Logins | Passkeys);
    Snapshot before;
    std::string mark;
    if ((groups & Forms) && !stores.forms->Snapshot(before.forms))
        throw Error("Couldn’t read saved form details. Check the form history file.");
    if (secrets) {
        Report("Reading saved sign-ins… Check for a system password store prompt.");
        if (!stores.read(secrets, before.secrets) || (stores.readMark && !stores.readMark(mark))) throw Error(kLocked);
        Check();
    }
    Report("Merging browser data…");
    if (groups & Tabs) {
        {
            std::lock_guard lock(mutex);
            std::move(sending.begin(), sending.end(), std::back_inserter(account->outbox));
            sending.clear();
            account->forget.merge(forgetting);
            forgetting.clear();
        }
        // They must survive a transfer that fails.
        if (!account->outbox.empty()) account->Save(path);
        auto& tabs = before.tabs;
        tabs.mine = {account->device, DeviceName(), stores.platform, 0, {}};
        tabs.outbox = account->outbox;
        tabs.forget = account->forget;
        tabs.seen = {account->shown.begin(), account->shown.end()};
        tabs.now = std::time(nullptr);
    }
    Exchange(before, nullptr);
    if (account->applying) {
        if (before.profile.syncReceipt == account->receipt) {
            archive.CheckContinuity(*account->applying);
            // A failed profile write can leave the applied version in RAM.
            // Flush it before treating this version as the new baseline.
            MergeResult retry;
            retry.changed = kSaveOnly;
            Exchange(before, &retry);
            account->checkpoint = std::move(*account->applying);
            account->profileReceipt = account->receipt;
        }
        account->applying.reset();
        account->receipt.clear();
        account->Save(path);
    }
    // A file that was lost, or put back from an older copy, never counts as
    // the person deleting what it lacks (also in categories that are off now).
    const bool newProfile = !account->profileReceipt.empty() && before.profile.syncReceipt != account->profileReceipt;
    const bool newForms = (groups & Forms) && stores.forms->StartedAgain();
    const bool newSignIns = secrets && ((stores.startedAgain && stores.startedAgain())
        || (stores.readMark && (mark.empty() || mark != account->signInsMark)));
    if (const uint32_t anew = (newProfile ? uint32_t(kProfileData) : 0) | (newForms ? uint32_t(Forms) : 0) | (newSignIns ? uint32_t(Logins | Passkeys) : 0))
        StartAgain(account->checkpoint, archive, before, anew);
    const auto previous = archive.clock;
    auto result = Merge(archive, account->checkpoint, before, groups, account->device, choices);
    Check();
    const bool publishing = previous != archive.clock;
    // Tabs sent here are deleted from the vault first and given out after
    // that. If the reply to an earlier deletion was lost, or the profile was
    // not saved, they are only in the inbox now.
    auto arrived = std::exchange(result.tabs.arrived, {});
    std::vector<SentTab> confirmed;
    for (const auto& tab : account->inbox)
        if (std::none_of(arrived.begin(), arrived.end(), [&](const auto& other) { return other.id == tab.id; })
            && !before.tabs.seen.contains(tab.id)) confirmed.push_back(tab);
    Deliver(before, confirmed);
    account->inbox = std::move(arrived);
    if (!account->inbox.empty()) account->Save(path);
    if (publishing) {
        Report("Saving encrypted changes…");
        if ((groups & Bookmarks) && result.outgoingIDs != account->checkpoint.bookmarkIDs) {
            // A lost upload reply must not create a second copy on retry.
            account->checkpoint.bookmarkIDs = std::move(result.outgoingIDs);
            account->Save(path);
        }
        const auto name = archive.Name(account->device);
        auto clear = archive.Encode().dump();
        auto sealed = account->cloud.Seal(name, clear);
        Erase(clear);
        remote.Write(name, sealed);
    }
    if (groups & Tabs) {
        std::erase_if(account->outbox, [&](const auto& tab) { return result.tabs.placed.contains(tab.id); });
        account->forget.clear();
        account->devices = std::move(result.tabs.devices);
        // A later step that fails must not send them again.
        account->Save(path);
        if (!account->inbox.empty()) {
            Deliver(before, account->inbox);
            account->inbox.clear();
            account->Save(path);
        }
    } else account->devices.clear();
    Check();
    if (secrets) {
        Report("Updating saved sign-ins… Check for a system password store prompt.");
        if (!stores.save(secrets, before.secrets, result.snapshot.secrets))
            throw Error("Couldn’t update saved sign-ins. Unlock the password store and sync again.");
        Check();
    }
    // The first receipt, or one for the new profile.
    if (newProfile || account->profileReceipt.empty()) result.changed |= kSaveOnly;
    Report("Updating this device…");
    if ((groups & Forms) && !stores.forms->Replace(before.forms, result.snapshot.forms)) throw Error(kChanged);
    if (result.changed) {
        result.snapshot.profile.syncReceipt = account->receipt = Hex(RandomBytes(16));
        account->applying = result.next;
        account->Save(path);
        Exchange(before, &result);
        account->profileReceipt = account->receipt;
    }
    Check();
    if (secrets && stores.writeMark && (newSignIns || !SameRecords(account->checkpoint, result.next, secrets))) {
        // If only one of the two is kept, the next sync joins both sides again.
        if (!stores.writeMark(mark = Hex(RandomBytes(16))))
            throw Error("Couldn’t update saved sign-ins. Unlock the password store and sync again.");
        account->signInsMark = mark;
    }
    account->checkpoint = std::move(result.next);
    account->applying.reset();
    account->receipt.clear();
    account->lastSync = std::time(nullptr);
    account->Save(path);
    if (newForms) stores.forms->Merged();
    if (newSignIns && stores.merged) stores.merged();

    // Only snapshots actually read, authenticated and included in the
    // verified replacement can be retired. Concurrent writes remain.
    if (publishing) {
        for (const auto& name : files) {
            Check();
            try { remote.Retire(name); }
            catch (const Error&) { return "Synced. An older encrypted copy will be cleaned up on the next sync."; }
        }
    }
    if (result.conflicts) return "Synced. Concurrent edits to the same item used this device’s version.";
    if (!result.sent && !result.received) return "Up to date.";
    auto count = [](size_t n) { return std::to_string(n) + (n == 1 ? " change" : " changes"); };
    if (!result.received) return "Sent " + count(result.sent) + " to the drive.";
    if (!result.sent) return "Received " + count(result.received) + " from the drive.";
    return "Sent " + count(result.sent) + " and received " + count(result.received) + ".";
}

Service::Service(std::filesystem::path directory, std::filesystem::path helper, Stores stores)
    : fImpl(std::make_unique<Impl>(std::move(directory), std::move(helper), std::move(stores))) { }
Service::~Service() = default;

Status Service::GetStatus() const
{
    std::lock_guard lock(fImpl->mutex);
    return fImpl->status;
}

uint32_t Service::Available() const { return fImpl->available; }
void Service::Connect(Setup setup) { fImpl->Start(Impl::Action::Connect, std::move(setup)); }

void Service::Unlock(std::string username, std::string passphrase)
{
    Setup options;
    options.username = std::move(username);
    options.passphrase = std::move(passphrase);
    fImpl->Start(Impl::Action::Unlock, std::move(options));
}

void Service::Reauthorize(Connection storage)
{
    Setup options;
    options.storage = std::move(storage);
    fImpl->Start(Impl::Action::Reauthorize, std::move(options));
}

void Service::Configure(uint32_t categories, std::chrono::minutes interval, std::string deviceName)
{
    Setup options;
    options.deviceName = std::move(deviceName);
    options.categories = categories;
    options.interval = interval;
    fImpl->Start(Impl::Action::Configure, std::move(options));
}

void Service::SyncNow() { fImpl->Start(Impl::Action::Sync); }
void Service::ResolvePassword(bool keepLocal)
{
    fImpl->Start(keepLocal ? Impl::Action::KeepLocal : Impl::Action::KeepOther);
}
void Service::Resume()
{
    if (!fImpl->stores.protect) return;
    {
        std::lock_guard lock(fImpl->mutex);
        if (!fImpl->status.locked || fImpl->status.busy) return;
    }
    std::error_code error;
    if (std::filesystem::exists(fImpl->unlockPath, error)) fImpl->Start(Impl::Action::Restore);
}

bool Service::KeepsUnlock() const
{
    return static_cast<bool>(fImpl->stores.protect);
}

void Service::Pause(bool pause) { fImpl->Start(pause ? Impl::Action::Pause : Impl::Action::Resume); }
void Service::Cancel() { fImpl->Cancel(); }
void Service::Lock() { fImpl->Start(Impl::Action::Lock); }
void Service::Disconnect() { fImpl->Start(Impl::Action::Disconnect); }

bool Service::NeedsPulse() const
{
    std::lock_guard lock(fImpl->mutex);
    return fImpl->step == Impl::Step::Snapshot || fImpl->step == Impl::Step::Apply
        || (!fImpl->status.busy && fImpl->due <= Clock::now());
}

std::optional<std::chrono::milliseconds> Service::NextPulseDelay() const
{
    std::lock_guard lock(fImpl->mutex);
    if (fPendingSave || fImpl->status.busy) return 0ms;
    if (fImpl->due == Clock::time_point::max()) return std::nullopt;
    return std::max(0ms, std::chrono::ceil<std::chrono::milliseconds>(fImpl->due - Clock::now()));
}

uint32_t Service::Pulse(Profile& live)
{
    std::unique_lock lock(fImpl->mutex);
    if (!fImpl->status.busy && fImpl->due <= Clock::now()) {
        lock.unlock();
        SyncNow();
        return 0;
    }
    if (fImpl->cancelled) return 0;
    if (fImpl->step == Impl::Step::Snapshot) {
        fImpl->input->profile = live;
        // The worker names this device when this sync covers open tabs; the
        // status still shows the earlier choice in the sync that turns them on.
        if (!fImpl->input->tabs.mine.name.empty() && fImpl->stores.openTabs)
            fImpl->input->tabs.mine.tabs = TabsToSync(fImpl->stores.openTabs());
    } else if (fImpl->step == Impl::Step::Apply) {
        auto& result = *fImpl->output;
        if (Apply(live, fImpl->input->profile, result.snapshot.profile, result.changed)) {
            for (auto& tab : result.tabs.arrived) live.ReceiveSentTab(std::move(tab));
            fImpl->step = Impl::Step::Saving;
            return result.changed;
        }
        fImpl->raced = true;
    } else return 0;
    fImpl->step = Impl::Step::Idle;
    fImpl->changed.notify_one();
    return 0;
}

uint32_t Service::Process(Profile& live, ProfileWriter& writer, const std::filesystem::path& profilePath)
{
    if (fPendingSave) {
        bool success = false;
        if (writer.Completed(fPendingSave, success)) {
            fPendingSave = 0;
            Saved(success);
        }
    }
    if (!NeedsPulse()) return 0;
    auto bits = Pulse(live);
    if (bits) {
        try {
            fPendingSave = writer.Schedule(live, profilePath);
        } catch (...) {
            fPendingSave = 0;
            Saved(false);
        }
    }
    return bits;
}

void Service::Saved(bool success)
{
    std::lock_guard lock(fImpl->mutex);
    if (fImpl->step != Impl::Step::Saving) return;
    fImpl->saved = success;
    fImpl->step = Impl::Step::Idle;
    fImpl->changed.notify_one();
}

std::vector<DeviceTabs> Service::Devices() const
{
    std::lock_guard lock(fImpl->mutex);
    return fImpl->devices;
}

std::string Service::SendTab(const std::string& device, const std::string& url, const std::string& title)
{
    if (!CanSendTab(url)) return "Only web pages can be sent.";
    std::lock_guard lock(fImpl->mutex);
    auto& status = fImpl->status;
    if (!status.connected) return "Set up Summit Sync first.";
    if (status.locked) return "Unlock Summit Sync first.";
    if (!(status.categories & Tabs)) return "Turn on “Open tabs” in Summit Sync first.";
    if (status.paused) return "Sync is paused on this device.";
    if (status.signIn) return "Sign in to your sync storage again first.";
    if (std::none_of(fImpl->devices.begin(), fImpl->devices.end(), [&](const auto& other) { return other.id == device; }))
        return "This device is no longer in the list.";
    if (fImpl->sending.size() >= kMaxWaitingTabs) return "Too many tabs are waiting to be sent.";
    // The sender's id and name are filled in from the account.
    fImpl->sending.push_back({Hex(RandomBytes(16)), device, {}, {}, url, DisplayText(title, 120), std::time(nullptr)});
    if (!status.busy) fImpl->due = Clock::now();
    if (fImpl->stores.wake) fImpl->stores.wake();
    return {};
}

void Service::ForgetDevice(const std::string& device)
{
    std::lock_guard lock(fImpl->mutex);
    if (!std::erase_if(fImpl->devices, [&](const auto& other) { return other.id == device; })) return;
    fImpl->forgetting.insert(device);
    if (!fImpl->status.busy && !fImpl->status.locked && !fImpl->status.paused && !fImpl->status.signIn) fImpl->due = Clock::now();
    if (fImpl->stores.wake) fImpl->stores.wake();
}

std::string Service::TakeAuthorizationURL()
{
    std::lock_guard lock(fImpl->mutex);
    return std::exchange(fImpl->authorization, {});
}
} // namespace summit::sync
