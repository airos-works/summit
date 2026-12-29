// End-to-end transfer through the actual browser worker and packaged
// rclone helper. All inputs are synthetic and local to run.py's fixture.
#include "core/CloudSync.h"
#include "core/FormHistory.h"
#include "core/Pins.h"
#include "core/Profile.h"
#include "core/ProfileWriter.h"
#include "core/SyncVault.h"
#include "core/SyncPanel.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <thread>
#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace fs = std::filesystem;
using namespace summit::sync;
using namespace std::chrono_literals;
#define CHECK(c) do { if (!(c)) { std::cerr << "Failed on line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

static std::string Read(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    CHECK(file);
    return {std::istreambuf_iterator<char>(file), {}};
}

static void Confidential(const fs::path& path)
{
    auto data = Read(path);
    for (const auto& marker : {"alice", "fixture", "test-only", "cloud phrase", "personal", "login-value",
             "example.org", "bookmark", "profile.json", "session", "127.0.0.1", "mcpToken"})
        CHECK(data.find(marker) == data.npos);
}

static Setup Options(const std::string& url, std::string user, bool create)
{
    Setup setup;
    setup.storage.provider = "webdav";
    setup.storage.url = url;
    setup.storage.account = "fixture";
    setup.storage.password = "test-only";
    setup.username = user;
    setup.passphrase = setup.confirmation = "cloud phrase " + user;
    setup.create = create;
    setup.categories = kProfileData | Logins;
    return setup;
}

struct Browser {
    fs::path root, helper;
    summit::Profile profile;
    summit::FormHistory forms;
    Secrets secrets;
    bool locked = false;
    // A stand-in for Android Keystore: unavailable while the phone is locked.
    bool phoneLocked = false;
    // What the key store of this computer puts in front of what it seals.
    std::string computer;
    unsigned reads = 0;
    // The sign-in store's file was lost, or could not be opened any more.
    bool startedAgain = false;
    // A key store of the system's that keeps Sync's mark beside the sign-ins.
    std::string mark;
    bool markRefused = false;
    std::vector<SyncedTab> tabs;
    summit::ProfileWriter writer;
    std::unique_ptr<Service> service;
    enum Write { Normal, Failed, LostAcknowledgement };

    Browser(fs::path directory, fs::path executable, bool keyStore = false, std::string name = {}, bool marks = false)
        : root(std::move(directory)), helper(std::move(executable)), forms(root / "form-history.json", true)
    {
        fs::create_directories(root);
        profile = summit::Profile::LoadOrRestore(root / "profile.json", std::time(nullptr), 0ms).profile;
        Stores stores;
        stores.forms = &forms;
        stores.available = Logins;
        stores.read = [this](uint32_t groups, Secrets& out) {
            CHECK(groups == Logins);
            ++reads;
            if (locked) return false;
            out = secrets;
            return true;
        };
        stores.save = [this](uint32_t groups, const Secrets& expected, const Secrets& after) {
            CHECK(groups == Logins);
            if (locked || secrets != expected) return false;
            secrets = after;
            return true;
        };
        stores.startedAgain = [this] { return startedAgain; };
        stores.merged = [this] { startedAgain = false; };
        if (marks) {
            stores.startedAgain = nullptr;
            stores.merged = nullptr;
            stores.readMark = [this](std::string& out) { out = mark; return !locked; };
            stores.writeMark = [this](const std::string& value) {
                if (markRefused) return false;
                mark = value;
                return true;
            };
        }
        if (!name.empty()) {
            stores.openTabs = [this] { return tabs; };
            stores.deviceName = std::move(name);
            stores.platform = "linux";
        }
        if (keyStore) {
            // No integrity check, so a damaged record yields wrong keys.
            stores.protect = [this](bool seal, std::string_view in, std::string& out) {
                if (phoneLocked || (!seal && !in.starts_with(computer))) return false;
                out = seal ? computer + std::string(in) : std::string(in.substr(computer.size()));
                for (size_t i = seal ? computer.size() : 0; i < out.size(); ++i) out[i] ^= 0x5a;
                return true;
            };
        }
        service = std::make_unique<Service>(root, helper, std::move(stores));
        CHECK(!service->NextPulseDelay());
    }
    Status Wait(bool success = true, Write output = Normal)
    {
        const auto deadline = std::chrono::steady_clock::now() + 40s;
        for (;;) {
            const auto status = service->GetStatus();
            if (!status.busy) {
                if (status.failed == success) std::cerr << status.message << "\n";
                CHECK(status.failed != success);
                return status;
            }
            CHECK(std::chrono::steady_clock::now() < deadline);
            if (output == Normal) service->Process(profile, writer, root / "profile.json");
            else if (service->NeedsPulse() && service->Pulse(profile)) {
                std::string error;
                if (output == LostAcknowledgement) CHECK(profile.Save(root / "profile.json", error));
                service->Saved(false);
            }
            std::this_thread::sleep_for(10ms);
        }
    }
};

static void Nextcloud(const fs::path& helper, const fs::path& root, const fs::path& drive, const std::string& url)
{
    // Use the real Nextcloud vendor configuration and its Files URL layout.
    // The loopback server handles the ordinary WebDAV operations used for
    // small snapshots, without a Nextcloud installation or a live account.
    const std::string folder = "remote.php/dav/files/fixture/";
    fs::create_directories(drive / folder);
    auto setup = Options(url + folder, "nc-test", true);
    setup.storage.provider = "nextcloud";
    setup.categories = Bookmarks;
    Browser a(root / "source", helper), b(root / "destination", helper);
    a.profile.bookmarks.Add({"https://example.org/a", "personal bookmark"}, 1);
    a.service->Connect(setup);
    CHECK(a.Wait().provider == "nextcloud");
    auto delay = a.service->NextPulseDelay();
    CHECK(delay && *delay > 14min && *delay <= 15min);
    const auto vault = drive / folder / "Summit Sync" / "v1" / VaultID(setup.username);
    CHECK(fs::exists(vault / "vault"));
    for (const auto& item : fs::directory_iterator(vault)) Confidential(item.path());
    setup.create = false;
    b.service->Connect(setup);
    CHECK(b.Wait().connected && b.profile.bookmarks.Count() == 1);
    b.profile.bookmarks.Add({"https://example.org/b", "second bookmark"}, 2);
    b.service->SyncNow();
    b.Wait();
    a.service->SyncNow();
    CHECK(a.Wait().connected && a.profile.bookmarks.Count() == 2);
}

// Exercise the same Preferences transfer as the apps, without syncing open tabs.
static void Sidebar(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "sidebar", true);
    setup.categories = Preferences;
    Browser phone(root / "phone", helper), desk(root / "desk", helper);
    auto& local = phone.profile;
    auto& other = desk.profile;
    summit::LoadPins(local, {});
    summit::LoadPins(other, {});
    const auto work = summit::AddSpace(local.spaces, "Work", "", "red");
    const auto spaces = summit::OrderedSpaces(local.spaces, {});
    summit::Pin folder;
    folder.folder = true;
    folder.title = "Reading";
    folder.space = work;
    const auto parent = summit::AddPin(local.pins, spaces, folder);
    summit::Pin page;
    page.url = "https://read.example/";
    page.title = "Article";
    page.space = work;
    page.parent = parent;
    const auto child = summit::AddPin(local.pins, spaces, page);
    page.parent.clear();
    page.space = summit::kFavorites;
    page.url = "https://mail.example/";
    const auto favorite = summit::AddPin(local.pins, spaces, page);
    CHECK(!work.empty() && !parent.empty() && !child.empty() && !favorite.empty());
    phone.service->Connect(setup);
    CHECK(phone.Wait().connected);
    setup.create = false;
    desk.service->Connect(setup);
    CHECK(desk.Wait().connected);
    CHECK(other.pins == local.pins && other.spaces == local.spaces);
    CHECK(other.pins.at(child).parent == parent && other.pins.at(parent).space == work);
    CHECK(other.pins.at(favorite).space == summit::kFavorites);

    // Changes on both sides before either has received the other's edit.
    CHECK(summit::RenameSpace(local.spaces, work, "Library"));
    other.pins.at(child).title = "Revised";
    summit::RemovePin(other.pins, spaces, favorite);
    for (auto* device : {&desk, &phone, &desk}) {
        device->service->SyncNow();
        CHECK(device->Wait().connected);
    }
    CHECK(other.pins == local.pins && other.spaces == local.spaces);
    CHECK(!local.pins.contains(favorite) && local.pins.at(child).title == "Revised");
    CHECK(other.spaces.at(work).name == "Library");
}

// Open tabs and Send to Device (#725): two devices and one that restarts.
static void OpenTabs(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "tabs", true);
    setup.categories = Bookmarks | Tabs;
    setup.interval = 0min;
    setup.deviceName = "personal desk";
    Browser a(root / "desk", helper, false, "Computer"), b(root / "laptop", helper, false, "Laptop");
    CHECK((a.service->Available() & Tabs) && a.service->GetStatus().deviceName == "Computer");
    Browser old(root / "none", helper);
    CHECK(!(old.service->Available() & Tabs));
    a.tabs = {{"https://example.org/one", "One", 5}};
    b.tabs = {{"https://example.org/two", "Two", 6}};
    a.service->Connect(setup);
    CHECK(a.Wait().deviceName == "personal desk" && a.service->Devices().empty());
    setup.create = false;
    setup.deviceName.clear();
    b.service->Connect(setup);
    CHECK(b.Wait().deviceName == "Laptop");
    auto devices = b.service->Devices();
    CHECK(devices.size() == 1 && devices[0].name == "personal desk" && devices[0].tabs.at(0).url == "https://example.org/one");
    a.service->SyncNow();
    a.Wait();
    devices = a.service->Devices();
    CHECK(devices.size() == 1 && devices[0].name == "Laptop" && devices[0].platform == "linux");
    CHECK(!a.service->NextPulseDelay()); // The timer is off…
    CHECK(!a.service->SendTab(devices[0].id, "file:///etc/hosts", "x").empty() && !a.service->SendTab("nobody", "https://example.org/", "x").empty());
    CHECK(a.service->SendTab(devices[0].id, "https://example.org/sent", "Sent").empty());
    CHECK(a.service->NextPulseDelay() == 0ms); // …but a sent tab goes at once.
    a.service->Process(a.profile, a.writer, a.root / "profile.json");
    CHECK(a.service->GetStatus().busy);
    a.Wait();
    CHECK(!a.service->NextPulseDelay());
    CHECK(b.profile.sentTabs.empty());
    b.service->SyncNow();
    b.Wait();
    const auto sent = b.profile.sentTabs;
    CHECK(sent.size() == 1 && sent[0].url == "https://example.org/sent" && sent[0].title == "Sent" && sent[0].fromName == "personal desk");
    CHECK(b.profile.SentTabOpened(sent[0].id) && !b.profile.SentTabOpened(sent[0].id));
    b.service->SyncNow();
    b.Wait();
    CHECK(b.profile.sentTabs.empty());
    Confidential(b.root / "sync-account.bin");

    // The list is there after a restart, and the choice of the category.
    b.service->Lock();
    b.Wait();
    CHECK(b.service->Devices().empty() && !b.service->SendTab(sent[0].from, "https://example.org/", "x").empty());
    b.service->Pause(false);
    b.service->Unlock("tabs", setup.passphrase);
    const auto status = b.Wait();
    CHECK(status.categories == (Bookmarks | Tabs) && b.service->Devices().size() == 1);
    // Another name needs no transfer of its own.
    b.service->Configure(Bookmarks | Tabs, 0min, "Kitchen");
    CHECK(b.Wait().deviceName == "Kitchen");
    b.service->ForgetDevice(sent[0].from);
    CHECK(b.service->Devices().empty() && b.service->NextPulseDelay() == 0ms);
    b.service->Process(b.profile, b.writer, b.root / "profile.json");
    b.Wait();
    CHECK(b.service->Devices().empty());
    a.service->SyncNow();
    a.Wait();
    CHECK(a.service->Devices().at(0).name == "Kitchen");
    // Turned off, this device's list leaves the vault.
    b.service->Configure(Bookmarks, 0min);
    b.Wait();
    a.service->SyncNow();
    a.Wait();
    CHECK(a.service->Devices().empty());
}

// A tab sent here counts as delivered only once a window has opened it (#725):
// not when Summit quits, or a save fails, before that. It never opens twice.
static void SentTabs(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "sent-tabs", true);
    setup.categories = Bookmarks | Tabs;
    setup.interval = 0min;
    Browser a(root / "desk", helper, false, "Computer");
    auto b = std::make_unique<Browser>(root / "laptop", helper, false, "Laptop");
    const auto save = [&] {
        std::string error;
        b->writer.Flush();
        CHECK(b->profile.Save(b->root / "profile.json", error));
    };
    const auto restart = [&] {
        b.reset();
        b = std::make_unique<Browser>(root / "laptop", helper, false, "Laptop");
        CHECK(b->service->GetStatus().locked);
    };
    const auto unlock = [&] {
        b->service->Unlock("sent-tabs", setup.passphrase);
        CHECK(!b->Wait().locked);
    };
    a.service->Connect(setup);
    a.Wait();
    setup.create = false;
    b->service->Connect(setup);
    b->Wait();
    a.service->SyncNow();
    a.Wait();
    const auto send = [&](const std::string& address) {
        CHECK(a.service->SendTab(a.service->Devices().at(0).id, address, "Sent").empty());
        a.service->SyncNow();
        a.Wait();
    };

    // Quit before a window opened it: it waits, sync locked or not.
    send("https://example.org/first");
    b->service->SyncNow();
    b->Wait();
    CHECK(b->profile.sentTabs.size() == 1);
    restart();
    CHECK(b->profile.sentTabs.size() == 1 && b->profile.sentTabs[0].url == "https://example.org/first" && b->profile.sentTabs[0].fromName == "Computer");
    unlock();
    CHECK(b->profile.sentTabs.size() == 1);
    // Opened: once, also after another restart and sync.
    CHECK(b->profile.SentTabOpened(b->profile.sentTabs[0].id) && b->profile.sentTabs.empty());
    save();
    restart();
    CHECK(b->profile.sentTabs.empty());
    unlock();
    CHECK(b->profile.sentTabs.empty());

    // The profile could not be saved, and Summit quit: the vault no longer
    // has the tab, but the next sync brings it.
    send("https://example.org/second");
    b->service->SyncNow();
    b->Wait(false, Browser::Failed);
    restart();
    CHECK(b->profile.sentTabs.empty());
    unlock();
    CHECK(b->profile.sentTabs.size() == 1 && b->profile.sentTabs[0].url == "https://example.org/second");
    CHECK(b->profile.SentTabOpened(b->profile.sentTabs[0].id));
    save();

    // It was saved and opened, but sync did not hear of the save: the second
    // delivery changes nothing.
    send("https://example.org/third");
    b->service->SyncNow();
    b->Wait(false, Browser::LostAcknowledgement);
    CHECK(b->profile.sentTabs.size() == 1 && b->profile.SentTabOpened(b->profile.sentTabs[0].id));
    save();
    restart();
    unlock();
    CHECK(b->profile.sentTabs.empty());
    b->service->SyncNow();
    b->Wait();
    CHECK(b->profile.sentTabs.empty());
}

// Android keeps an unlock across process restarts until Lock or Disconnect.
static void Remembered(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "remembered", true);
    setup.categories = Bookmarks;
    const auto unlock = root / "kept" / "sync-unlock.bin";
    {
        Browser a(root / "kept", helper, true);
        a.profile.bookmarks.Add({"https://example.org/r", "personal bookmark"}, 1);
        CHECK(a.service->KeepsUnlock());
        a.service->Connect(setup);
        CHECK(a.Wait().connected && fs::exists(unlock));
        Confidential(unlock);
        CHECK(Read(unlock).find("remembered") == std::string::npos);
        std::string error;
        CHECK(a.profile.Save(root / "kept" / "profile.json", error));
    }
    {
        // A restart while the phone is locked keeps the record for later.
        Browser a(root / "kept", helper, true);
        CHECK(a.service->GetStatus().locked);
        a.phoneLocked = true;
        a.service->Resume();
        CHECK(a.Wait(false).locked && fs::exists(unlock));
        a.phoneLocked = false;
        a.service->Resume();
        auto status = a.Wait();
        CHECK(status.connected && !status.locked && status.username == "remembered" && status.lastSync > 0);
        CHECK(a.profile.bookmarks.Count() == 1);
        a.service->Resume();
        CHECK(!a.service->GetStatus().busy);
        // Lock forgets it. Unlocking with the password remembers again.
        a.service->Lock();
        CHECK(a.Wait().locked && !fs::exists(unlock));
        a.service->Resume();
        CHECK(!a.service->GetStatus().busy && a.service->GetStatus().locked);
        a.service->Unlock("remembered", setup.passphrase);
        CHECK(!a.Wait().locked && fs::exists(unlock));
    }
    {
        // A record that opens to the wrong keys is forgotten.
        auto bytes = Read(unlock);
        bytes[4 + 4 + 5] ^= 1;
        std::ofstream(unlock, std::ios::binary | std::ios::trunc) << bytes;
        Browser a(root / "kept", helper, true);
        a.service->Resume();
        CHECK(a.Wait(false).locked && !fs::exists(unlock));
        a.service->Unlock("remembered", setup.passphrase);
        CHECK(!a.Wait().locked && fs::exists(unlock));
        a.service->Disconnect();
        CHECK(!a.Wait().connected && !fs::exists(unlock));
    }
    {
        // Front ends without a key store keep nothing, and a stray record goes.
        fs::create_directories(root / "plain");
        std::ofstream(root / "plain" / "sync-unlock.bin") << "SSU1stale";
        Browser b(root / "plain", helper);
        CHECK(!b.service->KeepsUnlock() && !fs::exists(root / "plain" / "sync-unlock.bin"));
        setup.create = false;
        b.service->Connect(setup);
        CHECK(b.Wait().connected && !fs::exists(root / "plain" / "sync-unlock.bin"));
        CHECK(b.profile.bookmarks.Count() == 1);
    }
}

static void Intervals(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "schedule", true);
    setup.categories = Bookmarks;
    Browser a(root / "a", helper), b(root / "b", helper);
    auto scheduled = [](Browser& browser, std::chrono::minutes interval) {
        CHECK(browser.service->GetStatus().interval == interval);
        const auto delay = browser.service->NextPulseDelay();
        CHECK(delay && *delay > interval - 10s && *delay <= interval);
        CHECK(!browser.service->NeedsPulse());
    };
    setup.interval = -1min;
    a.service->Connect(setup);
    CHECK(!a.Wait(false).connected && !a.service->NextPulseDelay());
    setup.interval = 5min;
    a.service->Connect(setup);
    a.Wait();
    scheduled(a, 5min);
    setup.create = false;
    setup.interval = 0min;
    b.service->Connect(setup);
    CHECK(b.Wait().interval == 0min && !b.service->NextPulseDelay());

    Panel panel(a.service.get());
    auto apply = [&](const std::string& value) {
        panel.Refresh();
        panel.Press("save", [&](const std::string& id) {
            if (id == "interval") return value;
            for (const auto& row : panel.Rows()) if (row.id == id) return row.value;
            return std::string{};
        });
        a.Wait();
        panel.Refresh();
        const auto& rows = panel.Rows();
        auto it = std::find_if(rows.begin(), rows.end(), [](const auto& row) { return row.id == "interval"; });
        CHECK(it != rows.end() && it->value == value);
    };
    a.profile.bookmarks.Add({"https://later.example.org/", "Not sent yet"}, 1);
    apply("1");
    scheduled(a, 1min);
    apply("0");
    CHECK(!a.service->NextPulseDelay());
    b.service->SyncNow();
    CHECK(b.Wait().interval == 0min && b.profile.bookmarks.Empty());
    a.service->SyncNow();
    CHECK(a.Wait().interval == 0min && !a.service->NextPulseDelay());
    b.service->SyncNow();
    CHECK(b.Wait().interval == 0min && b.profile.bookmarks.Count() == 1);

    a.service->Pause(true);
    CHECK(a.Wait().paused);
    apply("30");
    CHECK(a.service->GetStatus().paused && !a.service->NextPulseDelay());
    a.service.reset();
    Browser reopened(root / "a", helper);
    reopened.service->Unlock(setup.username, setup.passphrase);
    const auto status = reopened.Wait();
    CHECK(status.paused && status.interval == 30min && !reopened.service->NextPulseDelay());
    reopened.service->Pause(false);
    reopened.Wait();
    scheduled(reopened, 30min);
    reopened.service->Configure(Bookmarks, 60min);
    reopened.Wait();
    scheduled(reopened, 60min);
    CHECK(!b.service->NextPulseDelay());
}

static void Interrupted(const fs::path& helper, const fs::path& root, const std::string& url, Browser::Write failure)
{
    auto setup = Options(url, failure == Browser::Failed ? "failed" : "lost", true);
    setup.categories = Bookmarks;
    Browser a(root / "source", helper);
    a.profile.bookmarks.Add({"https://one.example.org/", "first"}, 1);
    a.service->Connect(setup);
    a.Wait();
    {
        Browser b(root / "destination", helper);
        setup.create = false;
        b.service->Connect(setup);
        b.Wait();
        CHECK(b.profile.bookmarks.Count() == 1);
        a.profile.bookmarks.Add({"https://two.example.org/", "incoming"}, 2);
        a.service->SyncNow();
        a.Wait();
        CHECK(b.profile.bookmarks.Add({"https://three.example.org/", "outgoing"}, 1));
        std::string error;
        CHECK(b.profile.Save(b.root / "profile.json", error));
        b.service->SyncNow();
        CHECK(b.Wait(false, failure).message.find("save") != std::string::npos);
        CHECK(b.profile.bookmarks.Count() == 3);
    }
    Browser restarted(root / "destination", helper);
    CHECK(restarted.profile.bookmarks.Count() == (failure == Browser::Failed ? 2 : 3));
    // This might get the same numeric ID that the failed import reserved.
    CHECK(restarted.profile.bookmarks.Add({"https://four.example.org/", "after restart"}, 1));
    restarted.service->Unlock(setup.username, setup.passphrase);
    restarted.Wait();
    a.service->SyncNow();
    a.Wait();
    for (auto* profile : {&restarted.profile, &a.profile}) {
        CHECK(profile->bookmarks.Count() == 4);
        for (const auto* name : {"one", "two", "three", "four"})
            CHECK(profile->bookmarks.Contains(std::string("https://") + name + ".example.org/"));
    }
}

static void ConcurrentWriters(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "parallel", true);
    setup.categories = Bookmarks | Logins;
    Browser a(root / "a", helper), b(root / "b", helper), c(root / "c", helper);
    a.secrets.logins.push_back({"https://example.org", "personal", "initial"});
    a.service->Connect(setup);
    a.Wait();
    setup.create = false;
    b.service->Connect(setup);
    b.Wait();
    CHECK(a.secrets == b.secrets);

    // Hold both workers at the browser snapshot, after reading the same
    // drive revision. The first writer will retire it before the second
    // can publish, so both encrypted successors have to survive.
    a.secrets.logins[0].password = "apple";
    b.secrets.logins[0].password = "orange";
    a.profile.bookmarks.Add({"https://a.example.org/", "A"}, 1);
    b.profile.bookmarks.Add({"https://b.example.org/", "B"}, 1);
    a.service->SyncNow();
    b.service->SyncNow();
    const auto limit = std::chrono::steady_clock::now() + 40s;
    while (!a.service->NeedsPulse() || !b.service->NeedsPulse()) {
        CHECK(a.service->GetStatus().busy && b.service->GetStatus().busy);
        CHECK(std::chrono::steady_clock::now() < limit);
        std::this_thread::sleep_for(10ms);
    }
    CHECK(a.service->NextPulseDelay() == 0ms && b.service->NextPulseDelay() == 0ms);
    a.Wait();
    b.Wait();
    setup.categories = Bookmarks;
    c.service->Connect(setup);
    c.Wait();
    CHECK(!c.reads && c.secrets.logins.empty() && c.profile.bookmarks.Count() == 2);
    a.service->SyncNow();
    CHECK(a.Wait(false).hasSingleAlternative && a.secrets.logins[0].password == "apple");
    a.service->ResolvePassword(true);
    a.Wait();
    b.service->SyncNow();
    b.Wait();
    CHECK(a.secrets == b.secrets && b.secrets.logins[0].password == "apple");
    for (const auto* profile : {&a.profile, &b.profile, &c.profile}) {
        CHECK(profile->bookmarks.Count() == 2 && profile->bookmarks.Contains("https://a.example.org/"));
        CHECK(profile->bookmarks.Contains("https://b.example.org/"));
    }
}

static void Conflicts(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "competing", true);
    setup.categories = Logins;
    Browser a(root / "a", helper), b(root / "b", helper);
    a.secrets.logins.push_back({"https://example.org", "personal", "alpha"});
    b.secrets.logins.push_back({"https://example.org", "personal", "bravo"});
    a.service->Connect(setup);
    a.Wait();
    setup.create = false;
    b.service->Connect(setup);
    auto conflict = b.Wait(false);
    CHECK(conflict.connected && !conflict.passwordConflict.empty() && conflict.hasSingleAlternative);
    CHECK(b.secrets.logins[0].password == "bravo");
    // Saving a shorter interval must leave the decision to the user.
    const auto reads = b.reads;
    b.service->Configure(Logins, 1min);
    auto changed = b.Wait(false);
    CHECK(changed.interval == 1min && changed.passwordConflict == conflict.passwordConflict);
    CHECK(changed.hasSingleAlternative && b.reads == reads && !b.service->NextPulseDelay());
    Panel panel(b.service.get());
    auto empty = [](const auto&) { return std::string(); };
    CHECK(panel.Refresh() && panel.NeedsVerification("keep-local", empty));
    for (auto& row : panel.Rows()) {
        CHECK(row.label.find("alpha") == row.label.npos && row.label.find("bravo") == row.label.npos);
        CHECK(row.value.find("alpha") == row.value.npos && row.value.find("bravo") == row.value.npos);
    }
    // A previously approved resolution cannot overwrite a newer edit.
    a.secrets.logins[0].password = "charlie";
    a.service->SyncNow();
    a.Wait();
    panel.Press("keep-local", empty);
    CHECK(!b.Wait(false).passwordConflict.empty() && b.secrets.logins[0].password == "bravo");
    panel.Refresh();
    panel.Press("keep-other", empty);
    CHECK(b.Wait().passwordConflict.empty() && b.secrets == a.secrets);
    a.secrets.logins[0].password = "delta";
    b.secrets.logins[0].password = "echo";
    a.service->SyncNow();
    a.Wait();
    b.service->SyncNow();
    CHECK(!b.Wait(false).passwordConflict.empty());
    b.service->ResolvePassword(true);
    CHECK(b.Wait().passwordConflict.empty() && b.secrets.logins[0].password == "echo");
    a.service->SyncNow();
    a.Wait();
    CHECK(a.secrets == b.secrets);
}

static void NewStore(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "new-store", true);
    setup.categories = Logins;
    Browser a(root / "a", helper), b(root / "b", helper);
    const Login one {"https://one.example", "sam", "first"}, two {"https://two.example", "sam", "second"},
        three {"https://three.example", "sam", "third"};
    a.secrets.logins = {one, two};
    a.service->Connect(setup);
    a.Wait();
    setup.create = false;
    // Saved before Sync was connected, one of them on both devices.
    b.secrets.logins = {two, three};
    b.service->Connect(setup);
    b.Wait();
    CHECK(b.secrets.logins.size() == 3);
    auto sync = [](Browser& browser) { browser.service->SyncNow(); browser.Wait(); };
    sync(a);
    const auto count = [](const Browser& browser, const Login& login) { return std::ranges::count(browser.secrets.logins, login); };
    CHECK(a.secrets.logins.size() == 3 && count(a, one) == 1 && count(a, two) == 1 && count(a, three) == 1);
    // The store of one device starts again, and gets a new sign-in first.
    const Login four {"https://four.example", "sam", "fourth"};
    b.secrets.logins = {four};
    b.startedAgain = true;
    sync(b);
    CHECK(!b.startedAgain && b.secrets.logins.size() == 4 && count(b, one) == 1 && count(b, four) == 1);
    sync(a);
    CHECK(a.secrets == b.secrets);
    // From then on what is missing was deleted.
    std::erase(b.secrets.logins, one);
    sync(b);
    sync(a);
    CHECK(a.secrets.logins.size() == 3 && !count(a, one));
    // A changed password stays a question, also for a new store.
    b.secrets.logins = {{two.origin, two.user, "changed"}};
    b.startedAgain = true;
    b.service->SyncNow();
    CHECK(!b.Wait(false).passwordConflict.empty() && b.startedAgain && b.secrets.logins.size() == 1);
    b.service->ResolvePassword(true);
    b.Wait();
    CHECK(!b.startedAgain && b.secrets.logins.size() == 3);
    sync(a);
    CHECK(a.secrets == b.secrets && count(a, {two.origin, two.user, "changed"}) == 1);
    // Saved here before connecting, and deleted on another device long ago.
    Browser c(root / "c", helper);
    c.secrets.logins = {{one.origin, one.user, "newer"}};
    c.service->Connect(setup);
    c.Wait();
    sync(b);
    sync(a);
    CHECK(c.secrets.logins.size() == 4 && a.secrets == c.secrets && b.secrets == c.secrets);
    std::erase(b.secrets.logins, Login {one.origin, one.user, "newer"});
    sync(b);
    sync(a);
    CHECK(a.secrets.logins.size() == 3);
    // Disconnected and joined again: neither lost nor doubled.
    b.service->Disconnect();
    b.Wait();
    b.service->Connect(setup);
    b.Wait();
    sync(a);
    CHECK(a.secrets == b.secrets && a.secrets.logins.size() == 3);
}

// The system's key store keeps a mark for Sync beside the sign-ins (#961):
// lost, or put back from an older copy, it takes the vault's sign-ins.
static void MarkedStore(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "marked-store", true);
    setup.categories = Logins;
    Browser a(root / "a", helper), b(root / "b", helper, true, {}, true);
    const Login one {"https://one.example", "sam", "first"}, two {"https://two.example", "sam", "second"},
        three {"https://three.example", "sam", "third"};
    const auto sync = [](Browser& browser) { browser.service->SyncNow(); browser.Wait(); };
    a.secrets.logins = {one};
    a.service->Connect(setup);
    a.Wait();
    setup.create = false;
    b.service->Connect(setup);
    b.Wait();
    CHECK(b.secrets == a.secrets && !b.mark.empty());
    // It changes with the sign-ins, and not without them.
    const auto first = b.mark;
    const auto older = b.secrets;
    sync(b);
    CHECK(b.mark == first);
    b.secrets.logins.push_back(two);
    sync(b);
    CHECK(b.mark != first);
    // An older copy.
    b.secrets = older;
    b.mark = first;
    sync(b);
    sync(a);
    CHECK(b.secrets.logins.size() == 2 && a.secrets == b.secrets);
    // An empty store, with a new sign-in.
    b.secrets.logins = {three};
    b.mark.clear();
    sync(b);
    sync(a);
    CHECK(b.secrets.logins.size() == 3 && a.secrets == b.secrets);
    // A store that Sync knew before there were marks: nothing is asked or doubled.
    b.mark.clear();
    sync(b);
    CHECK(b.secrets == a.secrets && !b.mark.empty());
    // A mark that cannot be written: said, and joined again later.
    b.secrets.logins = {};
    b.mark.clear();
    b.markRefused = true;
    b.service->SyncNow();
    b.Wait(false);
    b.markRefused = false;
    sync(b);
    CHECK(b.secrets == a.secrets && a.secrets.logins.size() == 3);
    // The person's own deletion still counts, also after a new start.
    std::erase(b.secrets.logins, one);
    sync(b);
    sync(a);
    CHECK(a.secrets.logins.size() == 2 && a.secrets == b.secrets);
}

// A profile's folder copied to another computer, where the kept keys cannot
// be opened, goes on as a device of its own once it is unlocked (#961).
static void CopiedProfile(const fs::path& helper, const fs::path& root, const std::string& url)
{
    fs::create_directories(root);
    auto setup = Options(url, "copied", true);
    setup.categories = Bookmarks | Tabs;
    setup.deviceName = "Desk";
    {
        Browser a(root / "a", helper, true, "Desk");
        a.profile.bookmarks.Add({"https://example.org/first", "First"}, 1);
        a.service->Connect(setup);
        CHECK(a.Wait().connected);
        std::string error;
        CHECK(a.profile.Save(root / "a" / "profile.json", error));
    }
    fs::copy(root / "a", root / "c", fs::copy_options::recursive);
    Browser a(root / "a", helper, true, "Desk"), c(root / "c", helper, true, "Copy");
    a.service->Resume();
    a.Wait();
    c.computer = "other";
    c.service->Resume();
    CHECK(c.Wait(false).locked);
    c.service->Unlock("copied", setup.passphrase);
    CHECK(!c.Wait().locked);
    CHECK(c.service->Devices().size() == 1 && c.service->Devices()[0].name == "Desk");
    a.profile.bookmarks.Add({"https://example.org/a", "From a"}, 2);
    c.profile.bookmarks.Add({"https://example.org/c", "From c"}, 2);
    for (auto* browser : {&a, &c, &a}) {
        browser->service->SyncNow();
        browser->Wait();
    }
    CHECK(a.service->Devices().size() == 1 && a.profile.bookmarks.Count() == 3 && c.profile.bookmarks.Count() == 3);
    // An ordinary Lock and unlock keeps the identifier.
    a.service->Lock();
    a.Wait();
    a.service->Unlock("copied", setup.passphrase);
    a.Wait();
    c.service->SyncNow();
    c.Wait();
    CHECK(c.service->Devices().size() == 1);
    // So does one whose key store is locked while the password is given.
    {
        std::string error;
        CHECK(c.profile.Save(root / "c" / "profile.json", error));
    }
    Browser again(root / "c", helper, true, "Copy");
    again.computer = "other";
    again.phoneLocked = true;
    again.service->Resume();
    CHECK(again.Wait(false).locked);
    again.service->Unlock("copied", setup.passphrase);
    CHECK(!again.Wait().locked);
    a.service->SyncNow();
    a.Wait();
    CHECK(again.service->Devices().size() == 1 && a.service->Devices().size() == 1);
}

// A device whose files were lost, damaged or put back from an older copy
// takes the vault's data again. Nothing is deleted there.
static void LostFiles(const fs::path& helper, const fs::path& root, const std::string& url)
{
    auto setup = Options(url, "lost-files", true);
    Browser a(root / "a", helper);
    auto b = std::make_unique<Browser>(root / "b", helper);
    const auto file = root / "b" / "profile.json";
    const auto save = [&] {
        std::string error;
        CHECK(b->profile.Save(file, error));
    };
    const auto start = [&] {
        b = std::make_unique<Browser>(root / "b", helper);
        b->secrets = a.secrets;
    };
    const auto unlock = [&] {
        b->service->Unlock("lost-files", setup.passphrase);
        b->Wait();
    };
    const auto sync = [](Browser& browser) { browser.service->SyncNow(); browser.Wait(); };
    const auto titles = [](const Browser& browser) {
        std::multiset<std::string> all;
        for (const auto& page : browser.profile.bookmarks.Pages()) all.insert(page.title);
        return all;
    };
    using Titles = std::multiset<std::string>;
    a.profile.homeURL = "https://home.example/";
    a.profile.bookmarks.Add({"https://one.example/", "one"}, 1);
    const auto folder = a.profile.bookmarks.AddFolder(1, "folder");
    CHECK(folder);
    a.profile.bookmarks.Add({"https://two.example/", "two"}, folder);
    a.profile.Visit({"https://news.example/", "news"}, 10);
    summit::AddToReadingList(a.profile.readingList, "https://read.example/", "read", 20);
    summit::AutoFillAddress address;
    address.id = Hex(RandomBytes(16));
    address.email = "sam@home.example";
    a.profile.autoFillAddresses.push_back(address);
    a.forms.Remember("home.example", {{"city", "Exampletown"}}, 100);
    a.secrets.logins = {{"https://one.example", "sam", "first"}};
    a.service->Connect(setup);
    a.Wait();
    setup.create = false;
    b->service->Connect(setup);
    b->Wait();
    // Items of its own, each sent in a later sync.
    b->profile.bookmarks.Add({"https://three.example/", "three"}, 1);
    sync(*b);
    sync(a);
    save();
    const auto older = Read(file);
    b->profile.bookmarks.Add({"https://four.example/", "four"}, 1);
    b->profile.Visit({"https://later.example/", "later"}, 30);
    sync(*b);
    sync(a);
    save();
    const auto complete = [&](const Browser& browser, const Titles& expected) {
        CHECK(titles(browser) == expected && browser.profile.bookmarks.FolderCount() == 1);
        CHECK(browser.profile.homeURL == "https://home.example/" && browser.profile.history.size() == 2);
        CHECK(browser.profile.readingList.size() == 1 && browser.profile.autoFillAddresses.size() == 1);
        CHECK(browser.forms.Count() == 1 && browser.secrets.logins.size() == 1);
    };
    complete(a, {"one", "two", "three", "four"});

    // Everything is gone, with the copies, and something new comes first.
    b.reset();
    for (const auto& copy : summit::Profile::Backups(file)) fs::remove(copy);
    fs::remove(file);
    fs::remove(root / "b" / "form-history.json");
    start();
    CHECK(b->profile.bookmarks.Empty() && !b->forms.Count() && b->forms.StartedAgain());
    b->profile.bookmarks.Add({"https://five.example/", "five"}, 1);
    save();
    unlock();
    complete(*b, {"one", "two", "three", "four", "five"});
    CHECK(!b->forms.StartedAgain());
    sync(a);
    complete(a, {"one", "two", "three", "four", "five"});

    // Only the form history is lost.
    save();
    b.reset();
    fs::remove(root / "b" / "form-history.json");
    start();
    unlock();
    sync(a);
    complete(a, {"one", "two", "three", "four", "five"});
    complete(*b, {"one", "two", "three", "four", "five"});

    // The file is damaged: an older copy takes its place, whose next
    // bookmark gets a number that another one had.
    b.reset();
    for (const auto& copy : summit::Profile::Backups(file)) fs::remove(copy);
    std::ofstream(root / "b" / "profile.json.1", std::ios::binary) << older;
    std::ofstream(file, std::ios::binary | std::ios::trunc) << std::string(older.size(), '\0');
    start();
    CHECK(titles(*b) == Titles({"one", "two", "three"}));
    b->profile.bookmarks.Add({"https://six.example/", "six"}, 1);
    b->profile.bookmarks.Add({"https://seven.example/", "seven"}, 1);
    save();
    b.reset(); // and Summit starts once more before it syncs
    start();
    unlock();
    complete(*b, {"one", "two", "three", "four", "five", "six", "seven"});
    sync(a);
    complete(a, {"one", "two", "three", "four", "five", "six", "seven"});

    // Afterwards what goes was deleted, on both devices, and stays so.
    for (const auto& page : b->profile.bookmarks.Pages())
        if (page.title == "one") CHECK(b->profile.RemoveBookmark(page.url));
    b->profile.homeURL = "https://other.example/";
    b->profile.readingList.clear();
    b->forms.Clear(0);
    sync(*b);
    sync(a);
    CHECK(!titles(a).contains("one") && titles(a).size() == 6 && a.profile.homeURL == "https://other.example/");
    CHECK(a.profile.readingList.empty() && !a.forms.Count());
    save();
    b.reset();
    start();
    unlock();
    CHECK(titles(*b) == titles(a) && !b->forms.StartedAgain() && !b->forms.Count());
    sync(a);
    CHECK(titles(a).size() == 6);
}

int main(int argc, char** argv)
{
    CHECK(argc == 5);
    const fs::path helper = fs::absolute(argv[1]), root = argv[2], drive = argv[3];
    const std::string url = argv[4];
    CHECK(url.starts_with("http://127.0.0.1:"));
    Browser a(root / "a", helper), b(root / "b", helper), c(root / "c", helper);
    a.profile.homeURL = "https://personal.example.org/";
    a.profile.bookmarks.Add({"https://example.org/a", "personal bookmark"}, 1);
    a.profile.Visit({"https://example.org/news", "personal history"}, 10);
    a.forms.Remember("example.org", {{"name", "personal"}}, 100);
    a.secrets.logins.push_back({"https://example.org", "personal", "login-value"});
    auto wrong = Options(url, "alice", true);
    wrong.confirmation = "different password";
    a.service->Connect(wrong);
    CHECK(!a.Wait(false).connected && fs::is_empty(drive));
    wrong = Options(url, "alice", true);
    wrong.storage.password = "wrong password";
    a.service->Connect(wrong);
    CHECK(!a.Wait(false).connected && fs::is_empty(drive));
    for (const auto& [provider, hint] : std::map<std::string, std::string>{
        {"drive", "Google OAuth client ID"}, {"protondrive", "Proton username"}, {"webdav", "HTTPS WebDAV"}}) {
        auto incomplete = Options(url, "alice", true);
        incomplete.storage = {};
        incomplete.storage.provider = provider;
        if (provider == "drive") incomplete.storage.clientID = "example.apps.googleusercontent.com";
        a.service->Connect(incomplete);
        auto result = a.Wait(false);
        CHECK(!result.connected && result.message.find(hint) != result.message.npos && fs::is_empty(drive));
    }
    a.service->Connect(Options(url, "alice", true));
    auto status = a.Wait();
    CHECK(status.connected && status.lastSync > 0 && !status.locked);
    const auto account = a.root / "sync-account.bin";
    Confidential(account);
#ifndef _WIN32
    struct stat info {};
    CHECK(stat(account.c_str(), &info) == 0 && !(info.st_mode & 077));
#endif
    const auto vault = drive / "Summit Sync" / "v1" / VaultID("alice");
    CHECK(fs::exists(vault / "vault"));
    auto file = [&] {
        fs::path found;
        for (const auto& item : fs::directory_iterator(vault)) {
            Confidential(item.path());
            if (item.path().filename() != "vault") {
                CHECK(found.empty());
                found = item.path();
            }
        }
        CHECK(!found.empty());
        return found;
    };
    const auto first = file();
    const auto bytes = Read(first);
    wrong = Options(url, "alice", false);
    wrong.passphrase = "incorrect password";
    b.service->Connect(wrong);
    CHECK(!b.Wait(false).connected && b.profile.bookmarks.Empty());
    b.service->Connect(Options(url, "alice", true));
    CHECK(!b.Wait(false).connected && Read(file()) == bytes);
    b.service->Connect(Options(url, "not-alice", false));
    CHECK(!b.Wait(false).connected && !fs::exists(drive / "Summit Sync" / "v1" / VaultID("not-alice")));
    b.profile.bookmarks.Add({"https://example.org/b", "B"}, 2);
    b.service->Connect(Options(url, "alice", false));
    CHECK(b.Wait().connected);
    CHECK(b.profile.bookmarks.Count() == 2 && b.profile.homeURL == a.profile.homeURL);
    CHECK(b.profile.history.size() == 1 && b.forms.Count() == 1 && b.secrets == a.secrets);
    CHECK(!fs::exists(first));
    const auto second = file();
    a.service->SyncNow();
    a.Wait();
    CHECK(a.profile.bookmarks.Count() == 2 && file() == second);
    c.profile.bookmarks.Add({"https://example.org/c", "C"}, 1);
    c.service->Connect(Options(url, "bob", true));
    CHECK(c.Wait().connected && c.profile.bookmarks.Count() == 1 && c.profile.history.empty());
    CHECK(c.secrets.logins.empty() && !c.forms.Count());
    c.service->Disconnect();
    CHECK(!c.Wait().connected && fs::exists(drive / "Summit Sync" / "v1" / VaultID("bob") / "vault"));

    b.service->Pause(true);
    CHECK(b.Wait().paused);
    CHECK(!b.service->NextPulseDelay());
    b.service->Lock();
    CHECK(b.Wait().locked);
    CHECK(!b.service->NextPulseDelay());
    b.service->Unlock("alice", "wrong password");
    CHECK(b.Wait(false).locked);
    b.service->Unlock("alice", "cloud phrase alice");
    CHECK(b.Wait().paused);
    b.service->Pause(false);
    CHECK(!b.Wait().paused && file() == second);
    b.service->Configure(kProfileData | Logins, 1min);
    CHECK(b.Wait().interval == 1min);
    b.locked = true;
    b.service->SyncNow();
    CHECK(b.Wait(false).connected && file() == second);
    // A short cadence and subsequent timer edits must respect the backoff.
    const auto count = b.reads;
    b.service->Configure(kProfileData | Logins, 2min);
    CHECK(b.Wait(false).interval == 2min && b.reads == count);
    const auto retry = b.service->NextPulseDelay();
    CHECK(retry && *retry > 59min && *retry <= 60min);
    b.service->Configure(Bookmarks, 0min);
    CHECK(b.Wait().interval == 0min && b.reads == count);
    CHECK(!b.service->NextPulseDelay());
    // A failed settings write cannot opt the user into password sync or
    // resume automatic updates. Simulate the account path being unwritable.
    const auto config = b.root / "sync-account.bin";
    fs::rename(config, b.root / "backup");
    CHECK(fs::create_directory(config));
    b.service->Configure(Bookmarks, 1min);
    const auto unchanged = b.Wait(false);
    CHECK(unchanged.paused && unchanged.interval == 0min && !b.service->NextPulseDelay());
    b.service->Configure(Bookmarks | Logins, 2min);
    const auto failed = b.Wait(false);
    CHECK(failed.paused && failed.interval == 0min && failed.categories == Bookmarks && b.reads == count);
    b.service->Pause(false);
    CHECK(b.Wait(false).paused && b.reads == count);
    CHECK(fs::remove(config));
    fs::rename(b.root / "backup", config);
    b.service->Pause(false);
    CHECK(!b.Wait().paused && b.reads == count);
    b.profile.bookmarks.RemoveURL("https://example.org/a");
    b.profile.history.clear();
    b.service->SyncNow();
    b.Wait();
    CHECK(b.reads == count);
    a.service->SyncNow();
    a.Wait();
    CHECK(!a.profile.bookmarks.Contains("https://example.org/a") && !a.profile.history.empty());
    CHECK(!a.secrets.logins.empty());

    auto newest = file();
    auto valid = Read(newest);
    std::string corrupt = valid;
    corrupt.back() ^= 1;
    summit::WriteProfileFile(newest, corrupt);
    a.service->SyncNow();
    a.Wait(false);
    CHECK(Read(newest) == corrupt && !a.profile.history.empty());
    fs::remove(newest);
    summit::WriteProfileFile(first, bytes);
    a.service->SyncNow();
    a.Wait(false);
    CHECK(file() == first);
    fs::remove(first);
    summit::WriteProfileFile(newest, valid);

    a.service->Lock();
    CHECK(a.Wait().locked);
    Browser reopened(a.root, helper);
    CHECK(reopened.service->GetStatus().locked);
    reopened.secrets = a.secrets;
    reopened.service->Unlock("alice", "cloud phrase alice");
    CHECK(!reopened.Wait().locked && file() == newest);
    reopened.service->Disconnect();
    CHECK(!reopened.Wait().connected && !fs::exists(account) && file() == newest);
    CHECK(reopened.profile.bookmarks.Count() == 1);

    // Cancellation during browser sign-in tears the child down and does
    // not leave a partially configured account on disk.
    Setup google = Options(url, "new", true);
    google.storage = {};
    google.storage.provider = "drive";
    google.storage.clientID = "test.apps.googleusercontent.com";
    google.storage.clientSecret = "fixture";
    c.service->Connect(google);
    const auto limit = std::chrono::steady_clock::now() + 15s;
    std::string link;
    while (c.service->GetStatus().busy && std::chrono::steady_clock::now() < limit) {
        if (!(link = c.service->TakeAuthorizationURL()).empty()) break;
        std::this_thread::sleep_for(10ms);
    }
    CHECK(link.starts_with("http://127.0.0.1:53682/auth?state="));
    reopened.service->Connect(google);
    const auto busy = reopened.Wait(false);
    CHECK(!busy.connected && busy.message.find("sign-in port") != busy.message.npos);
    c.service->Cancel();
    CHECK(!c.Wait().connected && !fs::exists(c.root / "sync-account.bin"));
    Conflicts(helper, root / "conflicts", url);
    NewStore(helper, root / "new-store", url);
    MarkedStore(helper, root / "marked-store", url);
    LostFiles(helper, root / "lost-files", url);
    CopiedProfile(helper, root / "copied", url);
    ConcurrentWriters(helper, root / "parallel", url);
    Nextcloud(helper, root / "nextcloud", drive, url);
    Intervals(helper, root / "intervals", url);
    Remembered(helper, root / "remembered", url);
    Sidebar(helper, root / "sidebar", url);
    OpenTabs(helper, root / "tabs", url);
    SentTabs(helper, root / "sent-tabs", url);
    Interrupted(helper, root / "failed", url, Browser::Failed);
    Interrupted(helper, root / "lost", url, Browser::LostAcknowledgement);
    std::cout << "Cloud Sync integration passed\n";
}
