#pragma once
#include "SyncTabs.h"
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <string>
#include <vector>

namespace summit {
class FormHistory;
class ProfileWriter;
struct Profile;
}

namespace summit::sync {
// Stable bits stored in the local encrypted account, also used by Android.
enum Category : uint32_t {
    Preferences = 1, Bookmarks = 2, History = 4, Forms = 8, Logins = 16, Passkeys = 32, ReadingList = 64,
    Tabs = 256 // open tabs and Send to Device, see SyncTabs.h
};
// A profile write with no data changes, used when recovering an interrupted save.
constexpr uint32_t kSaveOnly = 128;
constexpr uint32_t kProfileData = Preferences | Bookmarks | History | ReadingList | Forms;
constexpr uint32_t kAllData = kProfileData | Logins | Passkeys | Tabs;
constexpr uint32_t kDefaultData = Preferences | Bookmarks | ReadingList;

// Per device. Zero disables the timer without pausing manual transfers.
inline constexpr std::chrono::minutes kDefaultInterval{15};
struct IntervalChoice {
    std::chrono::minutes interval;
    const char* label;
};
inline constexpr IntervalChoice kIntervals[] = {
    {std::chrono::minutes{0}, "Off"},
    {std::chrono::minutes{1}, "Every minute"},
    {std::chrono::minutes{2}, "Every 2 minutes"},
    {std::chrono::minutes{5}, "Every 5 minutes"},
    {std::chrono::minutes{10}, "Every 10 minutes"},
    {std::chrono::minutes{15}, "Every 15 minutes"},
    {std::chrono::minutes{30}, "Every 30 minutes"},
    {std::chrono::minutes{60}, "Every hour"}
};

struct Provider {
    const char* id;
    const char* name;
    const char* help;
};
inline constexpr Provider kProviders[] = {
    {"drive", "Google Drive", "Continue to Google. Use the same OAuth client on every device. The shared client is being retired."},
    {"protondrive", "Proton Drive", "Use your Proton account. Open drive.proton.me once before connecting."},
    {"webdav", "WebDAV", "Enter the HTTPS address of your WebDAV folder."},
    {"nextcloud", "Nextcloud", "Use the WebDAV address from Files settings and an app password."}
};
struct CategoryChoice {
    Category bit;
    const char* label;
};
inline constexpr CategoryChoice kCategories[] = {
    {Preferences, "Preferences and site settings"}, {Bookmarks, "Bookmarks"}, {ReadingList, "Reading List"},
    {History, "Browsing history"}, {Tabs, "Open tabs"}, {Forms, "Addresses and form history"},
    {Logins, "Saved website passwords"}, {Passkeys, "Eligible Summit passkeys"}
};
inline constexpr const char* kVaultHelp = "Use a separate sync password on all your devices. Anyone with both sync details and access to the drive can read this vault. Lost passwords can’t be recovered.";

struct Connection {
    std::string provider, url, account, password, code, mailbox, clientID, clientSecret;
    void Clear();
};
struct Setup {
    Connection storage;
    std::string username, passphrase, confirmation;
    bool create = false;
    uint32_t categories = kDefaultData;
    std::chrono::minutes interval = kDefaultInterval;
    // This device's name on the others (SyncTabs.h). Empty keeps it.
    std::string deviceName;
    void Clear();
};

struct Login {
    std::string origin, user, password;
    bool operator==(const Login&) const = default;
};
// Only Summit's own multi-device ES256 credentials. Binary strings are
// unencoded here. Backup state belongs to the local authenticator.
struct Passkey {
    std::string site, id, handle, user, display, key, prf, blob;
    int64_t created = 0;
    bool hidden = false;
    bool operator==(const Passkey&) const = default;
};
struct Secrets {
    std::vector<Login> logins;
    std::vector<Passkey> passkeys;
    bool operator==(const Secrets&) const = default;
};

// Both hooks run only on the worker and only for explicitly selected
// categories. A store that cannot enumerate or unlock must fail the read.
// Save must check for intervening changes and seal on the receiving device.
struct Stores {
    FormHistory* forms = nullptr;
    uint32_t available = 0;
    // Enqueue a non-blocking pulse on the profile thread (optional): when
    // the worker needs the profile or a sign-in link waits, and when an
    // operation finishes (its owner then asks NextPulseDelay() again).
    std::function<void()> wake;
    // Controls eligibility only for future software registrations.
    std::function<void(bool)> enablePasskeyBackup;
    std::function<bool(uint32_t categories, Secrets&)> read;
    std::function<bool(uint32_t categories, const Secrets& expected, const Secrets& replacement)> save;
    // Optional, on the worker: whether the store began anew since the last
    // sync (its file was lost, or cannot be opened any more). What it lacks
    // then comes back from the vault, instead of being deleted there. merged
    // is called after a sync that took it in.
    std::function<bool()> startedAgain;
    std::function<void()> merged;
    // The same for a store that is not a file of Summit's, such as the
    // system's key store: a mark that is kept in it. It changes with the
    // sign-ins, and the last one is known here too. Another mark, or none,
    // means that the store began anew or that an older copy took its place;
    // so does a store that Sync knows from a version without marks. readMark
    // gives an empty mark when there is none and fails when the store cannot
    // be read. Both or neither, on the worker.
    std::function<bool(std::string& mark)> readMark;
    std::function<bool(const std::string& mark)> writeMark;
    // Optional, on the worker. Seals (or opens) the keys of an unlocked
    // vault with a key only this app can use on this device (Android
    // Keystore, the air/OS password vault, the Linux Secret Service,
    // Windows DPAPI), so sync resumes when Summit starts again. Lock and
    // Disconnect forget them. Without it, every launch needs the sync
    // password.
    std::function<bool(bool seal, std::string_view in, std::string& out)> protect;
    // Open tabs and Send to Device (SyncTabs.h): the tabs of ordinary
    // windows, asked for on the profile thread within Pulse. It must not
    // call the service. The category is offered only with this set.
    std::function<std::vector<SyncedTab>()> openTabs;
    // What other devices call this one until the user renames it, and
    // "airos", "haiku", "linux", "windows", "android", "macos", "ios" or "ipados".
    std::string deviceName, platform;
};

struct Status {
    bool connected = false, locked = false, busy = false, paused = false;
    bool failed = false, signIn = false;
    uint32_t categories = kDefaultData;
    std::chrono::minutes interval = kDefaultInterval;
    int64_t lastSync = 0;
    std::string provider, username, message;
    std::string passwordConflict;
    bool hasSingleAlternative = false;
    std::string deviceName;
    bool BacksUpPasskeys() const { return connected && !locked && !paused && (categories & Passkeys); }
};

// Per regular profile. The owner services Pulse on its normal profile
// thread. Everything involving storage, keyrings, crypto or the network
// runs on the worker. Methods other than Pulse never access the profile.
class Service final {
public:
    Service(std::filesystem::path directory, std::filesystem::path helper, Stores stores = {});
    ~Service();
    Service(const Service&) = delete;
    Service& operator=(const Service&) = delete;

    Status GetStatus() const;
    uint32_t Available() const;
    void Connect(Setup);
    void Unlock(std::string username, std::string passphrase);
    // Unlocks with the keys Stores::protect kept, if there are any. Call
    // at startup (Android: when the app comes to the foreground); it does
    // nothing otherwise.
    void Resume();
    // Whether an unlock on this device lasts until Lock or Disconnect.
    bool KeepsUnlock() const;
    void Reauthorize(Connection);
    void Configure(uint32_t categories, std::chrono::minutes interval, std::string deviceName = {});
    void SyncNow();
    void ResolvePassword(bool keepLocal);
    void Pause(bool pause);
    void Cancel();
    void Lock();
    void Disconnect();

    // True when the worker needs the profile, or an automatic sync is due.
    bool NeedsPulse() const;
    // On the profile thread, after Process(). Zero means keep servicing
    // a live operation. No value means stop until the next user action.
    std::optional<std::chrono::milliseconds> NextPulseDelay() const;
    // Returns changed profile categories. Save the profile as for local
    // edits, then call Saved(success) to commit the sync checkpoint.
    uint32_t Pulse(Profile&);
    void Saved(bool success);
    // For front ends using the shared asynchronous writer. Call on the
    // profile thread at each tick. It queues saves and polls completion.
    uint32_t Process(Profile&, ProfileWriter&, const std::filesystem::path& profilePath);
    // Open tabs and Send to Device. SyncTabs.h says how to use these.
    std::vector<DeviceTabs> Devices() const;
    std::string SendTab(const std::string& device, const std::string& url, const std::string& title);
    void ForgetDevice(const std::string& device);

    // Only an initiating regular browser window may take the one-use link.
    std::string TakeAuthorizationURL();

private:
    struct Impl;
    std::unique_ptr<Impl> fImpl;
    uint64_t fPendingSave = 0;
};
}
