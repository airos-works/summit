#include "Scenario.h"
#include "core/SyncPanel.h"
#include "core/SyncRecords.h"
#include <algorithm>
#include <fstream>
#include <thread>

namespace {
using namespace summit::sync;
using namespace std::chrono_literals;

struct Dialog {
    scenario::Folder dir;
    Service service;
    Panel panel{&service};
    std::map<std::string, std::string> fields;

    explicit Dialog(Stores stores = {}) : service(dir.path, {}, std::move(stores)) { panel.Refresh(); }
    const Row* Find(const std::string& id) const
    {
        for (const auto& row : panel.Rows()) if (row.id == id) return &row;
        return nullptr;
    }
    const Row& Get(const std::string& id) const
    {
        const auto* row = Find(id);
        REQUIRE(row);
        return *row;
    }
    ReadField Read()
    {
        return [this](const auto& key) {
            if (fields.contains(key)) return fields.at(key);
            return Find(key) ? Get(key).value : std::string{};
        };
    }
    void Press(const std::string& id)
    {
        panel.Press(id, Read());
        panel.Refresh();
    }
    void Choose(const std::string& id)
    {
        fields["provider"] = id;
        Press("provider");
    }
};

SCENARIO(sync_recovery_read_only)
{
    Panel panel(nullptr);
    REQUIRE(panel.Refresh());
    for (const auto& row : panel.Rows()) REQUIRE(row.kind == RowKind::Note || row.kind == RowKind::Heading);
    panel.Press("create", {});
    REQUIRE(!panel.Refresh());
}

SCENARIO(sync_provider_menu)
{
    Dialog d;
    for (size_t i = 0; i < std::size(kProviders); ++i) REQUIRE(d.panel.MenuValue("provider", i) == kProviders[i].id);
    REQUIRE(d.panel.MenuValue("provider", std::size(kProviders)).empty());
    d.Choose("unknown");
    REQUIRE(d.Get("provider").value == "drive");
}

SCENARIO(sync_drive_creation)
{
    Dialog d;
    d.Press("create");
    REQUIRE(d.Get("client-secret").kind == RowKind::Password && d.Find("client"));
    REQUIRE(d.Get("confirmation").kind == RowKind::Password && !d.Find("url"));
}

SCENARIO(sync_proton_join)
{
    Dialog d;
    d.Choose("protondrive");
    d.Press("join");
    REQUIRE(d.Get("mailbox").kind == RowKind::Password && d.Get("code").kind == RowKind::Password);
    REQUIRE(!d.Find("confirmation") && !d.Find("url"));
}

SCENARIO(sync_nextcloud_change_provider)
{
    Dialog d;
    d.Choose("nextcloud");
    d.Press("create");
    REQUIRE(d.Find("url") && d.Find("account") && d.Get("password").kind == RowKind::Password);
    d.Press("back");
    REQUIRE(d.Get("provider").value == "nextcloud");
    d.Choose("drive");
    d.Press("join");
    REQUIRE(!d.Find("account") && d.Find("client"));
}

SCENARIO(sync_interval_choices)
{
    Dialog d;
    d.Press("join");
    REQUIRE(d.Get("interval").value == "15");
    REQUIRE(d.panel.MenuValue("interval", 0) == "0");
    REQUIRE(d.panel.MenuValue("interval", std::size(kIntervals) - 1) == "60");
}

SCENARIO(sync_default_categories)
{
    Dialog d;
    d.Press("join");
    REQUIRE(!d.panel.ChangesCategories(d.Read()));
    d.fields["data-4"] = "1";
    REQUIRE(d.panel.ChangesCategories(d.Read()));
    REQUIRE(!d.panel.NeedsVerification("connect", d.Read()));
}

SCENARIO(sync_sensitive_choices)
{
    Dialog d;
    for (auto action : {"keep-local", "keep-other"}) REQUIRE(d.panel.NeedsVerification(action, d.Read()));
    d.fields["data-16"] = "1";
    REQUIRE(d.panel.NeedsVerification("save", d.Read()));
    d.fields = {{"data-32", "1"}};
    REQUIRE(d.panel.NeedsVerification("connect", d.Read()));
    REQUIRE(!d.panel.NeedsVerification("back", d.Read()));
}

SCENARIO(sync_device_name_field)
{
    Stores stores;
    stores.deviceName = "Tablet";
    stores.openTabs = [] { return std::vector<SyncedTab>{}; };
    Dialog d(stores);
    d.Press("join");
    REQUIRE(d.Get("device").value == "Tablet" && d.Get("data-256").value == "0");
    REQUIRE(!d.Find("data-8") && !d.Find("data-16"));
}

SCENARIO(sync_store_capabilities)
{
    Stores stores;
    stores.available = Logins | Passkeys;
    stores.read = [](uint32_t, Secrets&) { return true; };
    Dialog readOnly(stores);
    REQUIRE(!(readOnly.service.Available() & (Logins | Passkeys)));
    stores.save = [](uint32_t, const Secrets&, const Secrets&) { return true; };
    Dialog writable(stores);
    writable.Press("create");
    REQUIRE(writable.Find("data-16") && writable.Find("data-32"));
}

SCENARIO(sync_delayed_submit)
{
    Dialog d;
    d.Press("join");
    d.Press("back");
    d.Press("connect");
    REQUIRE(d.Find("join") && !d.service.GetStatus().busy && !d.service.GetStatus().failed);
}

SCENARIO(sync_disconnected_timer)
{
    Dialog d;
    d.service.SyncNow();
    d.service.Pause(true);
    d.service.Resume();
    REQUIRE(!d.service.NeedsPulse() && !d.service.NextPulseDelay());
    REQUIRE(!d.service.GetStatus().paused && d.service.TakeAuthorizationURL().empty());
}

SCENARIO(sync_orphaned_unlock)
{
    scenario::Folder dir;
    std::ofstream(dir.path / "sync-unlock.bin") << "stale";
    Service service(dir.path, {});
    REQUIRE(!service.GetStatus().connected);
    REQUIRE(!std::filesystem::exists(dir.path / "sync-unlock.bin"));
}

SCENARIO(sync_locked_restart)
{
    scenario::Folder dir;
    std::ofstream(dir.path / "sync-account.bin") << "fixture";
    Service service(dir.path, {});
    REQUIRE(service.GetStatus().connected && service.GetStatus().locked);
    REQUIRE(service.SendTab("phone", "https://example.org/", "News").starts_with("Unlock"));
    REQUIRE(service.Devices().empty() && !service.KeepsUnlock());
}

SCENARIO(sync_cancel_disconnect)
{
    scenario::Folder dir;
    std::ofstream(dir.path / "sync-account.bin") << "fixture";
    Service service(dir.path, {});
    Panel panel(&service);
    panel.Refresh();
    panel.Press("disconnect", {});
    REQUIRE(panel.Refresh());
    REQUIRE(std::any_of(panel.Rows().begin(), panel.Rows().end(), [](const Row& row) { return row.id == "forget"; }));
    panel.Press("back", {});
    REQUIRE(panel.Refresh() && service.GetStatus().locked);
    REQUIRE(std::filesystem::exists(dir.path / "sync-account.bin"));
}

SCENARIO(sync_passkey_backup_lifetime)
{
    Status status;
    status.categories = Passkeys;
    REQUIRE(!status.BacksUpPasskeys());
    status.connected = true;
    REQUIRE(status.BacksUpPasskeys());
    status.paused = true;
    REQUIRE(!status.BacksUpPasskeys());
    status.paused = false;
    status.locked = true;
    REQUIRE(!status.BacksUpPasskeys());
}

// Invalid options are rejected before any transport is started.
void Reject(Setup setup, const std::string& reason)
{
    Dialog d;
    setup.username = "reader";
    d.service.Connect(std::move(setup));
    const auto limit = std::chrono::steady_clock::now() + 10s;
    while (d.service.GetStatus().busy && std::chrono::steady_clock::now() < limit)
        std::this_thread::sleep_for(5ms);
    const auto result = d.service.GetStatus();
    REQUIRE(!result.busy && !result.connected && result.failed);
    REQUIRE(result.message.find(reason) != std::string::npos);
    REQUIRE(!std::filesystem::exists(d.dir.path / "sync-account.bin"));
}

SCENARIO(sync_empty_selection)
{
    Setup setup;
    setup.categories = 0;
    Reject(setup, "at least one");
}

SCENARIO(sync_unavailable_store)
{
    Setup setup;
    setup.categories |= Forms;
    Reject(setup, "unavailable");
}

SCENARIO(sync_invalid_interval)
{
    Setup setup;
    setup.interval = 11min;
    Reject(setup, "interval");
}

SCENARIO(sync_missing_provider)
{
    Reject(Setup{}, "provider");
}

SCENARIO(sync_creation_confirmation)
{
    Setup setup;
    setup.create = true;
    setup.confirmation = "different";
    Reject(setup, "do not match");
}

SCENARIO(sync_separate_storage_phrase)
{
    Setup setup;
    setup.storage.provider = "webdav";
    setup.storage.password = setup.passphrase = "test-only-sample";
    Reject(setup, "different from");
}

const std::string local(32, 'a'), phone(32, 'b'), tablet(32, 'c');
const std::string article = "https://news.example.org/story";
constexpr int64_t now = 1800000000;

struct Exchange {
    Archive archive;
    TabInput input;
    std::map<std::string, Json> changes;
    Exchange() { input.now = now; }
    TabOutput Merge(bool chosen = true, bool writing = false)
    {
        TabOutput result;
        changes.clear();
        MergeTabs(archive, input, chosen, local, writing,
            [&](const auto& id, const auto& value) { changes[id] = value; }, result);
        return result;
    }
    void Open(const std::string& id, int64_t updated)
    {
        archive.rows["s/openTabs/" + id].value = DeviceTabs{id, "Reader", "linux", updated, {{article, "News", 10}}};
    }
    void Sent(const std::string& from, int slot, const std::string& to, int64_t sent)
    {
        const auto key = "s/sentTabs/" + from + "-" + std::to_string(slot);
        archive.rows[key].value = SentTab{std::to_string(slot), to, from, "Device", article, "News", sent};
    }
};

SCENARIO(sync_duplicates_latest_title)
{
    const auto tabs = TabsToSync({{article, "Old", 1}, {article, "New", 3}, {article + "#notes", "Notes", 3}});
    REQUIRE(tabs.size() == 2 && tabs[0].title == "New" && tabs[1].title == "Notes");
}

SCENARIO(sync_open_tab_byte_budget)
{
    std::vector<SyncedTab> pages;
    for (int i = 0; i < 60; ++i) pages.push_back({article + std::string(1900, 'x') + std::to_string(i), "News", i});
    const auto kept = TabsToSync(pages);
    REQUIRE(kept.size() == 24 && kept.front().active == 59 && kept.back().active == 36);
}

SCENARIO(sync_local_page_exclusion)
{
    const auto tabs = TabsToSync({{"file:///note.txt", "", 2}, {"summit:history", "", 3}, {article, "", 1}});
    REQUIRE(tabs.size() == 1 && tabs.front().url == article);
    REQUIRE(!CanSendTab(article + std::string(2048, 'a')));
}

SCENARIO(sync_recent_devices_first)
{
    Exchange e;
    e.Open(phone, now - 30);
    e.Open(tablet, now - 1);
    e.Open(local, now);
    const auto list = e.Merge().devices;
    REQUIRE(list.size() == 2 && list.front().id == tablet && list.back().id == phone);
}

SCENARIO(sync_device_expiration_boundary)
{
    Exchange e;
    e.Open(phone, now - kDeviceLifetime);
    e.Open(tablet, now - kDeviceLifetime - 1);
    const auto list = e.Merge().devices;
    REQUIRE(list.size() == 1 && list.front().id == phone);
    REQUIRE(e.changes.size() == 1 && e.changes.at("s/openTabs/" + tablet).is_null());
}

SCENARIO(sync_unset_clock)
{
    Exchange e;
    e.input.now = 10000000;
    e.Open(phone, 1);
    e.Sent(phone, 1, local, 1);
    const auto result = e.Merge();
    REQUIRE(result.devices.size() == 1 && result.arrived.size() == 1);
}

SCENARIO(sync_forget_one_device)
{
    Exchange e;
    e.Open(phone, now);
    e.Open(tablet, now);
    e.input.forget.insert(phone);
    const auto list = e.Merge().devices;
    REQUIRE(list.size() == 1 && list.front().id == tablet);
    REQUIRE(e.changes.at("s/openTabs/" + phone).is_null());
}

SCENARIO(sync_withdraw_local_tabs)
{
    Exchange e;
    e.Open(phone, now);
    e.Open(local, now);
    REQUIRE(e.Merge(false).devices.empty());
    REQUIRE(e.changes.size() == 1 && e.changes.at("s/openTabs/" + local).is_null());
}

SCENARIO(sync_daily_heartbeat)
{
    Exchange e;
    e.input.mine = {local, "Reader", "linux", 0, {{article, "News", now}}};
    e.Open(local, now - 86399);
    e.Merge();
    REQUIRE(e.changes.empty());
    ++e.input.now;
    e.Merge();
    REQUIRE(e.changes.at("s/openTabs/" + local).at("updated") == now + 1);
}

SCENARIO(sync_rename_throttle)
{
    Exchange e;
    e.Open(local, now);
    e.input.mine.name = "New name";
    e.input.now += kTabsWriteInterval - 1;
    e.Merge();
    REQUIRE(e.changes.empty());
    e.Merge(true, true);
    REQUIRE(e.changes.at("s/openTabs/" + local).at("name") == "New name");
}

SCENARIO(sync_first_publish_filters_tabs)
{
    Exchange e;
    e.input.mine.name = "Laptop";
    e.input.mine.tabs = {{article, "Story", now}, {"about:blank", "Blank", now}};
    e.Merge();
    const auto& tabs = e.changes.at("s/openTabs/" + local).at("tabs");
    REQUIRE(tabs.size() == 1 && tabs[0].at("url") == article);
}

SCENARIO(sync_arrival_order)
{
    Exchange e;
    e.Sent(phone, 0, local, now);
    e.Sent(phone, 1, local, now - 30);
    const auto arrivals = e.Merge().arrived;
    REQUIRE(arrivals.size() == 2 && arrivals.front().id == "1");
    REQUIRE(ArrivalText(arrivals) == "2 tabs from Device");
    REQUIRE(e.changes.size() == 2);
}

SCENARIO(sync_already_seen_tab)
{
    Exchange e;
    e.Sent(phone, 0, local, now);
    e.input.seen.insert("0");
    REQUIRE(e.Merge().arrived.empty());
    REQUIRE(e.changes.at("s/sentTabs/" + phone + "-0").is_null());
}

SCENARIO(sync_expired_inbox)
{
    Exchange e;
    e.Sent(phone, 0, local, now - kSentTabLifetime);
    e.Sent(tablet, 1, local, now - kSentTabLifetime - 1);
    const auto arrivals = e.Merge().arrived;
    REQUIRE(arrivals.size() == 1 && arrivals.front().from == phone);
    REQUIRE(e.changes.size() == 2);
}

SCENARIO(sync_recover_lost_upload_reply)
{
    Exchange e;
    e.Sent(local, 0, phone, now);
    e.input.outbox.push_back({"0", phone, local, "Desk", article, "News", now});
    REQUIRE(e.Merge().placed.contains("0"));
    REQUIRE(e.changes.empty());
}

SCENARIO(sync_recycle_expired_slot)
{
    Exchange e;
    e.Sent(local, 0, phone, now - kSentTabLifetime - 1);
    e.input.outbox.push_back({"new", phone, local, "Desk", article, "News", now});
    REQUIRE(e.Merge().placed.contains("new"));
    REQUIRE(e.changes.size() == 1 && e.changes.begin()->second.at("id") == "new");
}

SCENARIO(sync_full_outbox)
{
    Exchange e;
    for (size_t i = 0; i < kMaxWaitingTabs; ++i) e.Sent(local, int(i), phone, now);
    e.input.outbox.push_back({"waiting", phone, local, "Desk", article, "News", now});
    REQUIRE(e.Merge().placed.empty() && e.changes.empty());
}

SCENARIO(sync_other_devices_delivery)
{
    Exchange e;
    e.Sent(phone, 1, tablet, now - 2 * kSentTabLifetime);
    REQUIRE(e.Merge().arrived.empty() && e.changes.empty());
    e.input.now += 3 * kSentTabLifetime;
    e.Merge();
    REQUIRE(e.changes.size() == 1 && e.changes.begin()->second.is_null());
}
}
