#include "core/SyncRecords.h"
#include "core/SyncVault.h"
#include "core/HistoryVisits.h"
#include "core/LocalSignIns.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <openssl/evp.h>
#include <cstdlib>
#include <iostream>

using namespace summit::sync;

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed on line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)
static void Refused(auto op)
{
    try { op(); } catch (const Error&) { return; }
    CHECK(false);
}

static Passkey NewPasskey()
{
    auto* key = EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "prime256v1");
    CHECK(key);
    const int size = i2d_PrivateKey(key, nullptr);
    CHECK(size > 0);
    std::string der(size, '\0');
    auto* data = reinterpret_cast<unsigned char*>(der.data());
    CHECK(i2d_PrivateKey(key, &data) == size);
    EVP_PKEY_free(key);
    return {"example.org", RandomBytes(16), "handle", "person", "Test user", der, RandomBytes(32), "blob", 123, false};
}

struct Client {
    std::string id = Hex(RandomBytes(16));
    Snapshot data;
    Checkpoint checkpoint;
    uint32_t groups = kAllData;
    MergeResult run(Archive& archive)
    {
        const auto previous = archive.clock;
        auto merged = Merge(archive, checkpoint, data, groups, id);
        if (archive.clock != previous) {
            Archive copy;
            copy.Include(Json::parse(archive.Encode().dump()), archive.Name(id));
            archive = std::move(copy);
        }
        checkpoint = Json::parse(Json(merged.next).dump()).get<Checkpoint>();
        auto item = merged.snapshot.profile;
        CHECK(Apply(data.profile, data.profile, item, merged.changed));
        if (groups & Forms) data.forms = merged.snapshot.forms;
        if (groups & Logins) data.secrets.logins = merged.snapshot.secrets.logins;
        if (groups & Passkeys) data.secrets.passkeys = merged.snapshot.secrets.passkeys;
        return merged;
    }
};

static void LateHistoryTitle()
{
    Archive archive;
    Client phone, desktop;
    phone.groups = desktop.groups = History;
    auto& profile = phone.data.profile;
    const auto now = summit::HistoryNowMicroseconds();
    const std::string url = "https://example.org/test";
    CHECK(profile.VisitWithTransitionAt({url, "example.org/test"}, 0, now));
    phone.run(archive);
    desktop.run(archive);
    CHECK(!summit::SetVisitTitle(profile.history, "https://unrelated.example/", now, "Other page"));
    CHECK(!summit::SetVisitTitle(profile.history, url, now, ""));
    CHECK(!summit::SetVisitTitle(profile.history, url, now, std::string(65537, 'a')));
    CHECK(summit::SetVisitTitle(profile.history, url, now, "Final title"));
    CHECK(phone.run(archive).sent == 1);
    CHECK(desktop.run(archive).received == 1);
    const auto& history = desktop.data.profile.history;
    CHECK(history.size() == 1 && history.front().title == "Final title");
    CHECK(summit::HistoryVisitCount(history.front()) == 1 && history.front().visitTimes.front() == now);
    CHECK(profile.VisitWithTransitionAt({url, "Later visit"}, 0, now + 1));
    CHECK(!summit::SetVisitTitle(profile.history, url, now, "Stale title"));
    CHECK(profile.history.front().title == "Later visit");
    profile.history.clear();
    CHECK(!summit::SetVisitTitle(profile.history, url, now + 1, "Forgotten page"));
    CHECK(profile.history.empty());
    phone.run(archive);
    desktop.run(archive);
    CHECK(desktop.data.profile.history.empty());
}

// Search engines of the user's own (#721) travel one by one, before the choice
// of one of them.
static void CustomSearchEngines()
{
    Archive archive;
    Client desk, laptop;
    desk.groups = laptop.groups = Preferences;
    auto& mine = desk.data.profile;
    auto& other = laptop.data.profile;
    CHECK(mine.SaveCustomEngine({{}, "Wiki", "w", "https://wiki.example/?q=%s", "https://wiki.example/s?q=%s"}).empty());
    const auto wiki = mine.customEngines.begin()->first;
    CHECK(mine.ChooseSearchEngine(wiki));
    CHECK(other.SaveCustomEngine({{}, "Orchard", "w", "https://orchard.example/%s", {}}).empty());
    desk.run(archive);
    laptop.run(archive);
    desk.run(archive);
    // Both stay, also with the same keyword.
    CHECK(mine.customEngines.size() == 2 && other.customEngines == mine.customEngines && other.searchEngine == wiki);
    CHECK(mine.RemoveCustomEngine(wiki));
    desk.run(archive);
    laptop.run(archive);
    CHECK(other.customEngines.size() == 1 && other.searchEngine == "duckduckgo");
    mine.ApplySearchSettings();
    summit::Profile().ApplySearchSettings();
}

// Open tabs and Send to Device (#725).
static void OpenTabs()
{
    constexpr int64_t kNow = 1780000000;
    Archive archive;
    Client desk, laptop;
    desk.groups = laptop.groups = Preferences | Tabs;
    desk.data.tabs.mine = {desk.id, "Desk", "linux", 0, {{"https://a.example/", "A", 5}, {"https://b.example/", "B\n", 9},
        {"file:///secret", "File", 9}, {"summit:home", "Home", 9}, {"https://a.example/", "Twice", 1}}};
    laptop.data.tabs.mine = {laptop.id, "Laptop", "windows", 0, {{"https://c.example/", "C", 1}}};
    desk.data.tabs.now = laptop.data.tabs.now = kNow;
    desk.run(archive);
    auto seen = laptop.run(archive);
    CHECK(seen.tabs.devices.size() == 1 && seen.changed == 0);
    const auto& other = seen.tabs.devices[0];
    CHECK(other.id == desk.id && other.name == "Desk" && other.platform == "linux" && other.updated == kNow);
    CHECK(other.tabs.size() == 2 && other.tabs[0].url == "https://b.example/" && other.tabs[0].title == "B" && other.tabs[1].title == "A");
    CHECK(desk.run(archive).tabs.devices.size() == 1);

    // Browsing alone is written every ten minutes at most, another change
    // takes it along, and looking at a tab again is no change.
    auto clock = archive.clock;
    desk.data.tabs.now += 60;
    desk.data.tabs.mine.tabs[1].active = 60;
    desk.run(archive);
    CHECK(archive.clock == clock);
    desk.data.tabs.mine.tabs.push_back({"https://d.example/", "D", 70});
    desk.run(archive);
    CHECK(archive.clock == clock);
    desk.data.profile.showBookmarksBar = !desk.data.profile.showBookmarksBar;
    desk.run(archive);
    CHECK(archive.clock == clock + 1 && laptop.run(archive).tabs.devices[0].tabs.size() == 3);
    clock = archive.clock;
    desk.data.tabs.mine.tabs.pop_back();
    desk.data.tabs.now += kTabsWriteInterval;
    desk.run(archive);
    CHECK(archive.clock == clock + 1);
    clock = archive.clock;
    desk.data.tabs.now += 24 * 3600;
    desk.run(archive);
    CHECK(archive.clock == clock + 1 && laptop.run(archive).tabs.devices[0].updated == desk.data.tabs.now);

    // A tab for the laptop: placed once, given out once, then deleted.
    const auto now = laptop.data.tabs.now = desk.data.tabs.now;
    desk.data.tabs.outbox = {{"one", laptop.id, {}, {}, "https://sent.example/?q=1", "Sent", now}};
    CHECK(desk.run(archive).tabs.placed == std::set<std::string>{"one"});
    clock = archive.clock;
    CHECK(desk.run(archive).tabs.placed.contains("one") && archive.clock == clock); // a lost reply
    desk.data.tabs.outbox.clear();
    auto got = laptop.run(archive);
    CHECK(got.tabs.arrived.size() == 1 && got.tabs.arrived[0].url == "https://sent.example/?q=1" && got.tabs.arrived[0].fromName == "Desk"
        && got.tabs.arrived[0].id == "one" && got.tabs.arrived[0].from == desk.id);
    CHECK(laptop.run(archive).tabs.arrived.empty() && desk.run(archive).tabs.arrived.empty());
    // Its record is used again, and one that was seen is not shown twice.
    const auto rows = archive.rows.size();
    desk.data.tabs.outbox = {{"one", laptop.id, {}, {}, "https://sent.example/", "Again", now}, {"two", laptop.id, {}, {}, "https://two.example/", "Two", now + 1}};
    desk.run(archive);
    laptop.data.tabs.seen = {"one"};
    got = laptop.run(archive);
    CHECK(got.tabs.arrived.size() == 1 && got.tabs.arrived[0].id == "two" && archive.rows.size() == rows + 1);
    // Never opened: anything but a web page, an old one.
    desk.data.tabs.outbox = {{"three", laptop.id, {}, {}, "file:///etc/passwd", "File", now}, {"four", laptop.id, {}, {}, "https://old.example/", "Old", now - kSentTabLifetime - 1}};
    CHECK(desk.run(archive).tabs.placed.size() == 2 && laptop.run(archive).tabs.arrived.empty());
    desk.data.tabs.outbox = {{"five", laptop.id, {}, {}, "https://late.example/", "Late", now}};
    desk.run(archive);
    desk.data.tabs.outbox.clear();
    laptop.data.tabs.now = now + kSentTabLifetime + 1;
    CHECK(laptop.run(archive).tabs.arrived.empty());
    laptop.data.tabs.now = now;
    CHECK(laptop.run(archive).tabs.arrived.empty()); // gone from the vault
    // For a device that never comes back: its sender takes it out again.
    desk.data.tabs.outbox = {{"six", std::string(32, 'a'), {}, {}, "https://lost.example/", "Lost", now}};
    desk.run(archive);
    desk.data.tabs.outbox.clear();
    const auto waiting = "s/sentTabs/" + desk.id + "-0";
    CHECK(archive.rows.at(waiting).value.is_object());
    desk.data.tabs.now = now + kSentTabLifetime + 1;
    desk.run(archive);
    CHECK(archive.rows.at(waiting).value.is_null());
    // At most 32 wait; the rest stay with the sender.
    desk.data.tabs.now = now;
    for (int i = 0; i < 40; ++i) desk.data.tabs.outbox.push_back({"n" + std::to_string(i), laptop.id, {}, {}, "https://n.example/", "N", now});
    CHECK(desk.run(archive).tabs.placed.size() == kMaxWaitingTabs);
    CHECK(laptop.run(archive).tabs.arrived.size() == kMaxWaitingTabs);
    CHECK(desk.run(archive).tabs.placed.size() == kMaxWaitingTabs);
    laptop.run(archive);
    desk.data.tabs.outbox.clear();

    // Odd records of other versions are passed over.
    archive.rows["s/openTabs/" + std::string(32, 'b')] = {archive.clock, desk.id, Json{{"name", 5}, {"tabs", "x"}, {"later", true}}};
    archive.rows["s/openTabs/x"] = {archive.clock, desk.id, 7};
    archive.rows["s/sentTabs/y"] = {archive.clock, desk.id, Json{{"to", laptop.id}, {"url", "javascript:1"}}};
    auto odd = laptop.run(archive);
    CHECK(odd.tabs.devices.size() == 1 && odd.tabs.arrived.empty());

    // Devices that were not seen for long, or that the user removed, go.
    laptop.data.tabs.forget = {desk.id};
    CHECK(laptop.run(archive).tabs.devices.empty() && archive.rows.at("s/openTabs/" + desk.id).value.is_null());
    laptop.data.tabs.forget.clear();
    desk.data.tabs.now = now + 100;
    desk.run(archive);
    CHECK(laptop.run(archive).tabs.devices.size() == 1);
    laptop.data.tabs.now = now + kDeviceLifetime + 200;
    CHECK(laptop.run(archive).tabs.devices.empty());
    // A clock that was never set deletes nothing.
    desk.data.tabs.now = now;
    desk.run(archive);
    laptop.data.tabs.now = 100;
    CHECK(laptop.run(archive).tabs.devices.size() == 1);
    laptop.data.tabs.now = now;

    // A device without the category carries the records and applies nothing;
    // turned off, a device takes its own list out.
    Client phone;
    phone.groups = Preferences | Bookmarks;
    phone.data.tabs.mine.name = "Phone";
    phone.data.profile.bookmarks.Add({"https://example.org/", "Phone's"}, 1);
    CHECK(phone.run(archive).tabs.devices.empty() && !archive.rows.contains("s/openTabs/" + phone.id));
    CHECK(laptop.run(archive).tabs.devices.size() == 1);
    desk.groups = Preferences;
    desk.run(archive);
    CHECK(archive.rows.at("s/openTabs/" + desk.id).value.is_null() && laptop.run(archive).tabs.devices.empty());
}

static void PhoneAndWindowsStore()
{
    const auto path = std::filesystem::temp_directory_path() / ("sign-ins-" + Hex(RandomBytes(16)));
    VaultKey local;
    local.Derive("synthetic-test-key", VaultID("local-test"), RandomBytes(16), true);
    bool locked = false;
    LocalSignIns store(path, [&](bool seal, std::string_view input, std::string& out) {
        if (locked) return false;
        out = seal ? local.Seal("sign-ins", input) : local.Open("sign-ins", input);
        return true;
    });
    const auto fixed = NewPasskey(), portable = NewPasskey();
    const Login login {"https://example.org", "sample", "fixture-password"};
    CHECK(store.Put({fixed, false, false}) && store.Put({portable, true, false}));
    CHECK(store.Save(login));
    Secrets existing;
    CHECK(store.Read(Logins | Passkeys, existing));
    CHECK(existing.logins.size() == 1 && existing.logins.front() == login);
    CHECK(existing.passkeys.size() == 1 && existing.passkeys.front() == portable);
    std::ifstream file(path, std::ios::binary);
    const std::string cipher {std::istreambuf_iterator<char>(file), {}};
    file.close();
    CHECK(cipher.find(portable.key) == cipher.npos && cipher.find(login.password) == cipher.npos);
    CHECK(store.Replace(Logins | Passkeys, existing, existing));
    std::vector<LocalPasskey> listed;
    CHECK(store.List(listed) && listed.size() == 2);
    CHECK(!listed[0].eligible && !listed[0].backedUp && listed[1].eligible && listed[1].backedUp);
    std::vector<SignInSummary> entries;
    CHECK(store.Summaries(entries) && entries.size() == 3 && entries[0].id.empty());
    CHECK(!entries[1].eligible && entries[2].backedUp && entries[2].id == Hex(portable.id));
    CHECK(entries[2].created == portable.created);
    auto collision = existing;
    collision.passkeys.push_back(fixed);
    CHECK(!store.Replace(Logins | Passkeys, existing, collision));
    CHECK(store.Save({login.origin, login.user, "local-edit"}));
    CHECK(!store.Replace(Logins | Passkeys, existing, {}));
    CHECK(store.Read(Passkeys, existing) && existing.logins.empty());
    CHECK(store.Replace(Passkeys, existing, {}));
    CHECK(store.List(listed) && listed.size() == 1 && listed.front().data == fixed);
    std::vector<Login> found;
    CHECK(store.LoginsFor("https://sub.example.org", found) && found.empty());
    CHECK(store.LoginsFor(login.origin, found) && found.size() == 1 && found.front().password == "local-edit");
    locked = true;
    CHECK(!store.Read(Logins, existing) && !store.Save(login));
    locked = false;
    CHECK(!store.Forget(entries[2]) && store.Forget(entries[1]));
    CHECK(store.Summaries(entries) && entries.size() == 1 && entries[0].user == login.user);
    CHECK(store.Forget(login.origin, login.user));
    CHECK(store.Read(Logins, existing) && existing.logins.empty());
    CHECK(store.Save(login));
    LocalSignIns::Added added;
    CHECK(store.Add({{login.origin, login.user, "theirs"}, {login.origin, "second", "pw"}, {login.origin, "second", "again"}, {"ftp://x", "u", "pw"}, {login.origin, "third", ""}}, added));
    CHECK(added.added == 1 && added.kept == 2 && added.refused == 2);
    found.clear();
    CHECK(store.LoginsFor(login.origin, found) && found.size() == 2
        && std::ranges::count(found, login) == 1 && std::ranges::count(found, Login {login.origin, "second", "pw"}) == 1);
    locked = true;
    CHECK(!store.Add({{login.origin, "fourth", "pw"}}, added));
    locked = false;
    std::ofstream(path, std::ios::binary) << "corrupt";
    CHECK(!store.Read(Logins | Passkeys, existing) && !store.Save(login) && !store.Add({login}, added));
    std::filesystem::remove(path);
    CHECK(!store.Read(Logins | Passkeys, existing));
}

static void NewListOfSignIns()
{
    const auto folder = std::filesystem::temp_directory_path() / ("sign-ins-" + Hex(RandomBytes(16)));
    std::filesystem::create_directories(folder);
    const auto path = folder / "sign-ins.bin";
    char account = 'a';
    const LocalSignIns::Protect protect = [&](bool seal, std::string_view input, std::string& out) {
        if (!seal && (input.empty() || input.front() != account)) return false;
        out = seal ? account + std::string(input) : std::string(input.substr(1));
        return true;
    };
    const auto bytes = [](const std::filesystem::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string {std::istreambuf_iterator<char>(in), {}};
    };
    const Login one {"https://one.example", "sam", "first"}, two {"https://one.example", "pat", "second"};
    std::vector<Login> all;
    {
        LocalSignIns store(path, protect);
        CHECK(store.StartedAgain() && !store.Unopenable() && store.SetAside().empty());
        CHECK(store.Save(one) && store.Save(two) && store.StartedAgain());
        CHECK(store.Merged() && !store.StartedAgain());
        CHECK(store.Change(one.origin, one.user, {one.origin, "sam", "other"}));
        CHECK(!store.Change(one.origin, one.user, {one.origin, "pat", "other"}) && !store.Change(one.origin, "nobody", one));
        CHECK(!store.Change(one.origin, one.user, {"https://two.example", "sam", "other"}) && !store.Change(one.origin, one.user, {one.origin, "sam", ""}));
        CHECK(store.Change(one.origin, one.user, {one.origin, "samuel", "other"}));
        CHECK(store.All(all) && all.size() == 2 && std::ranges::count(all, Login {one.origin, "samuel", "other"}) == 1);
        CHECK(!store.StartedAgain());
    }
    // The same files for another account of the system.
    const auto before = bytes(path);
    account = 'b';
    LocalSignIns store(path, protect);
    CHECK(store.Unopenable() && !store.StartedAgain() && !store.Merged());
    LocalSignIns::Added added;
    CHECK(!store.Save(one) && !store.All(all) && !store.Add({one}, added) && !store.Change(one.origin, "samuel", one));
    CHECK(!store.Forget(one.origin, "samuel") && bytes(path) == before);
    std::ofstream(folder / "sign-ins-old-1.bin") << "earlier";
    const auto kept = store.SetAside();
    CHECK(kept == folder / "sign-ins-old-2.bin" && bytes(kept) == before && bytes(folder / "sign-ins-old-1.bin") == "earlier");
    CHECK(!store.Unopenable() && store.StartedAgain() && store.All(all) && all.empty());
    CHECK(store.Save(one) && store.StartedAgain() && store.SetAside().empty());
    // A file that goes while Summit runs is a fault, not an empty list.
    std::filesystem::remove(path);
    CHECK(!store.All(all) && !store.Unopenable() && !store.Save(two));
    std::filesystem::remove_all(folder);
}

static void DifferentVersions()
{
    Archive drive;
    Client a, b;
    a.groups = b.groups = Preferences;
    a.run(drive);
    // A build lacking a setting must preserve the encrypted row but
    // never feed an arbitrary field to Profile's JSON decoder.
    const std::string name = "s/mcpEnabled";
    drive.rows[name] = {drive.clock, a.id, true};
    a.checkpoint.baseline[name] = Hash("true");
    CHECK(!b.run(drive).received);
    CHECK(!b.data.profile.mcpEnabled);
    b.data.profile.homeURL = "https://staggered.test/";
    CHECK(b.run(drive).sent == 1);
    auto result = a.run(drive);
    CHECK(result.received == 1 && !result.sent);
    CHECK(!a.data.profile.mcpEnabled && a.data.profile.homeURL == b.data.profile.homeURL);
    CHECK(drive.rows.at(name).value == true);
    CHECK(a.checkpoint.baseline.at(name) == Hash("true"));
}

static void PageScripts()
{
    Client a, b;
    a.groups = b.groups = Preferences;
    Archive drive;
    auto& first = a.data.profile.pageTweaks;
    auto& second = b.data.profile.pageTweaks;
    first["one.test"].script = "document.title = 'one'";
    first["one.test"].runScript = first["one.test"].runInPrivate = true;
    a.run(drive);
    b.run(drive);
    CHECK(second.at("one.test").script == first.at("one.test").script);
    CHECK(!second.at("one.test").runScript && !second.at("one.test").runInPrivate);
    second.at("one.test").runScript = true;
    first.at("one.test").dark = true;
    a.run(drive);
    b.run(drive);
    CHECK(second.at("one.test").dark && second.at("one.test").runScript && !second.at("one.test").runInPrivate);
    first.at("one.test").script += "; document.title += ' changed'";
    a.run(drive);
    b.run(drive);
    CHECK(!second.at("one.test").runScript && !second.at("one.test").runInPrivate);
}

static void IndependentSites()
{
    Client a, b;
    a.groups = b.groups = Preferences;
    auto& pa = a.data.profile;
    auto& pb = b.data.profile;
    pa.hardenUnfamiliar = true;
    pa.bookmarks.Add({"https://local-only.test/news", "News"}, summit::kBookmarksBarFolder);
    pb.bookmarks.Add({"https://other-only.test/sport", "Sport"}, summit::kBookmarksBarFolder);
    pa.siteZoom["first.test"] = 1.25;
    pb.siteZoom["second.test"] = 1.5;
    pa.siteShields["first.test"].scriptsOff = true;
    pb.siteShields["second.test"].httpsOnly = true;
    pa.crossSiteCookieSites.insert("first.test");
    pb.crossSiteCookieSites.insert("second.test");
    pa.passwordNever.insert("https://first.test");
    pb.passwordNever.insert("https://second.test");
    pa.fingerprintingOff.insert("first.test");
    pb.contentBlockingOff.insert("second.test");
    pa.translation.neverSites.insert("first.test");
    pb.translation.neverSites.insert("second.test");
    Archive drive;
    a.run(drive);
    b.run(drive);
    a.run(drive);
    CHECK(pa.siteZoom == pb.siteZoom && pa.siteZoom.size() == 2);
    CHECK(pb.hardenUnfamiliar && !pb.hardenedEverywhere);
    CHECK(pa.FamiliarHosts() == std::set<std::string>{"local-only.test"});
    CHECK(pb.FamiliarHosts() == std::set<std::string>{"other-only.test"});
    CHECK(drive.Encode().dump().find("-only.test") == std::string::npos);
    pb.hardenUnfamiliar = false;
    pb.hardenedEverywhere = true;
    CHECK(pa.siteShields == pb.siteShields && pa.siteShields.size() == 2);
    CHECK(pa.crossSiteCookieSites == pb.crossSiteCookieSites && pa.crossSiteCookieSites.size() == 2);
    CHECK(pa.passwordNever == pb.passwordNever && pa.passwordNever.size() == 2);
    CHECK(pa.contentBlockingOff.contains("second.test") && pb.fingerprintingOff.contains("first.test"));
    CHECK(pa.translation.neverSites == pb.translation.neverSites && pa.translation.neverSites.size() == 2);
    auto offline = drive;
    pa.siteZoom.erase("first.test");
    pa.passwordNever.erase("https://first.test");
    pa.translation.neverSites.erase("first.test");
    pb.siteZoom["second.test"] = 2;
    pb.passwordNever.insert("https://third.test");
    pb.translation.neverSites.insert("third.test");
    a.run(drive);
    b.run(offline);
    drive.Include(offline.Encode(), offline.Name(b.id));
    a.run(drive);
    b.run(drive);
    CHECK(pa.siteZoom == pb.siteZoom && pa.siteZoom.size() == 1 && pa.siteZoom.at("second.test") == 2);
    CHECK(pa.hardenedEverywhere && !pa.hardenUnfamiliar && pa.FamiliarHosts().empty());
    CHECK(pa.passwordNever == pb.passwordNever && pa.passwordNever.size() == 2);
    CHECK(!pa.passwordNever.contains("https://first.test") && pa.passwordNever.contains("https://third.test"));
    CHECK(pa.translation.neverSites == pb.translation.neverSites && pa.translation.neverSites.size() == 2);
    CHECK(!pa.translation.neverSites.contains("first.test") && pa.translation.neverSites.contains("third.test"));
    CHECK(!a.run(drive).sent && !b.run(drive).sent);
}

static void MultipleHeads()
{
    Client a, b, c, d;
    a.id.assign(32, '1');
    b.id.assign(32, '2');
    c.id.assign(32, '3');
    d.id.assign(32, '4');
    a.groups = b.groups = c.groups = d.groups = History;
    Archive first, second;
    a.data.profile.VisitWithTransitionAt({"https://shared.test/", "A"}, 1, 10000000);
    b.data.profile.VisitWithTransitionAt({"https://shared.test/", "B"}, 1, 20000000);
    a.run(first);
    b.run(second);
    // A writer that retained B's exact visit, and another changing B's
    // version. An older head might outlive its merge after a failed DELETE.
    auto third = second;
    c.data.profile.VisitWithTransitionAt({"https://other.test/", "C"}, 2, 15000000);
    c.run(third);
    auto fourth = second;
    d.run(fourth);
    d.data.profile.VisitWithTransitionAt({"https://shared.test/", "D"}, 1, 30000000);
    d.run(fourth);

    for (int scenario = 0; scenario < 3; ++scenario) {
        if (scenario == 2) {
            d.data.profile.history.clear();
            d.run(fourth);
        }
        const std::array<std::pair<Json, std::string>, 4> snapshots {{
            {first.Encode(), first.Name(a.id)}, {second.Encode(), second.Name(b.id)},
            {third.Encode(), third.Name(c.id)}, {fourth.Encode(), fourth.Name(d.id)}
        }};
        std::array<unsigned, 4> order {0, 1, 2, 3};
        auto end = order.end() - (scenario == 0);
        Json expected;
        do {
            Archive all;
            for (auto it = order.begin(); it != end; ++it) {
                const auto& [data, name] = snapshots[*it];
                all.Include(data, name);
            }
            Client resolver;
            resolver.groups = History;
            resolver.id.assign(32, '5');
            resolver.run(all);
            if (expected.is_null()) expected = all.Encode();
            else CHECK(all.Encode() == expected);
            auto& history = resolver.data.profile.history;
            if (scenario == 2) CHECK(history.size() == 1 && history.front().url == "https://other.test/");
            else CHECK(history.size() == 2 && history.front().visitTimes.size() == (scenario == 0 ? 2 : 3));
            CHECK(resolver.run(all).sent == 0);
        } while (std::next_permutation(order.begin(), end));
    }
    auto changed = second.Encode();
    changed["rows"].begin().value()[2]["title"] = "same revision with different content";
    Refused([&] { second.Include(changed, second.Name(b.id)); });
}

static void CompetingPasswords()
{
    Client first, second, bookmarksOnly;
    first.groups = second.groups = Logins;
    bookmarksOnly.groups = Bookmarks;
    first.data.secrets.logins.push_back({"https://example.org", "fixture", "first"});
    second.data.secrets.logins.push_back({"https://example.org", "fixture", "second"});
    Archive a, b;
    first.run(a);
    second.run(b);
    a.Include(b.Encode(), b.Name(second.id));
    // A third device must not erase either password while compacting
    // these snapshots. No sign-in should appear in its local store.
    bookmarksOnly.run(a);
    CHECK(bookmarksOnly.data.secrets.logins.empty());
    CHECK(a.rows.begin()->second.value.at("alternatives").size() == 1);
    auto select = [&](const PasswordChoices& choices) {
        return Merge(a, first.checkpoint, first.data, Logins, first.id, choices);
    };
    try {
        select({});
        CHECK(false);
    } catch (const PasswordConflict& conflict) {
        CHECK(conflict.label.find("https://example.org") != std::string::npos && conflict.hasSingleAlternative);
        auto chosen = select({{conflict.fingerprint, false}});
        CHECK(chosen.snapshot.secrets == second.data.secrets);
        CHECK(!a.rows.begin()->second.value.contains("alternatives"));
    }
}

// Spaces (#629) are one record per space: two devices add their own, a
// rename reaches the other, a deletion too, and containers stay local.
static void Spaces()
{
    Client a, b;
    a.groups = b.groups = Preferences;
    auto& pa = a.data.profile;
    auto& pb = b.data.profile;
    std::string home;
    const auto work = summit::AddSpace(pa.spaces, "Work", "blue", "", &home);
    pa.spaceContainers[work] = 3;
    Archive drive;
    a.run(drive);
    b.run(drive);
    CHECK(pb.spaces == pa.spaces && pb.spaces.size() == 2 && pb.spaces.at(work).name == "Work");
    CHECK(pb.spaceContainers.empty());
    const auto play = summit::AddSpace(pb.spaces, "Play", "green", "");
    CHECK(summit::RenameSpace(pa.spaces, work, "Office"));
    a.run(drive);
    b.run(drive);
    a.run(drive);
    CHECK(pa.spaces == pb.spaces && pa.spaces.size() == 3 && pa.spaces.at(work).name == "Office" && pa.spaces.contains(play));
    CHECK(summit::RemoveSpace(pb.spaces, pb.spaceContainers, play));
    b.run(drive);
    a.run(drive);
    CHECK(!pa.spaces.contains(play) && pa.spaces.size() == 2 && pa.spaceContainers.at(work) == 3);
}

// Space themes (#1035): one record for each, beside its space's.
static const std::string kThemes = "s/spaceThemes/", kUnknown = "s/spaceThings/";
// The drive as a version of Summit without themes sees it, and back: their
// records are settings with a name that it doesn't know.
static void Rename(Archive& drive, Client& client, const std::string& from, const std::string& to)
{
    auto rename = [&](auto& rows) {
        std::vector<std::string> ids;
        for (const auto& row : rows) if (row.first.starts_with(from)) ids.push_back(row.first);
        for (const auto& id : ids) {
            auto row = rows.extract(id);
            row.key() = to + id.substr(from.size());
            rows.insert(std::move(row));
        }
    };
    rename(drive.rows);
    rename(client.checkpoint.baseline);
}
static void RunOlder(Client& client, Archive& drive)
{
    for (auto& [id, space] : client.data.profile.spaces) space.theme.reset();
    Rename(drive, client, kThemes, kUnknown);
    client.run(drive);
    Rename(drive, client, kUnknown, kThemes);
}
static size_t Themes(const Archive& drive)
{
    size_t count = 0;
    for (const auto& [id, row] : drive.rows) count += id.starts_with(kThemes) && !row.value.is_null();
    return count;
}
static void SpaceThemes()
{
    Client a, b, older;
    a.groups = b.groups = older.groups = Preferences;
    auto& pa = a.data.profile.spaces;
    auto& pb = b.data.profile.spaces;
    auto& po = older.data.profile.spaces;
    std::string home;
    const auto work = summit::AddSpace(pa, "Work", "", "", &home);
    const auto play = summit::AddSpace(pa, "Play", "green", "");
    const summit::SpaceTheme blue { { 0x1a73e8, 0xd01884 }, 135, 70, 20, "" }, red { { 0xd93025 }, 0, 40, 0, "" };
    CHECK(summit::SetSpaceTheme(pa, work, blue));
    Archive drive;
    a.run(drive);
    b.run(drive);
    CHECK(pb == pa && pb.at(work).theme && Themes(drive) == 1);
    CHECK(a.run(drive).sent == 0 && b.run(drive).sent == 0);

    // Two devices, two spaces, at once.
    CHECK(summit::SetSpaceTheme(pa, play, red) && summit::SetSpaceTheme(pb, home, red));
    a.run(drive);
    b.run(drive);
    a.run(drive);
    CHECK(pa == pb && pa.at(play).theme && pa.at(home).theme && pa.at(work).theme && Themes(drive) == 3);

    // An older version between them: it shows the nearest colour, renames a
    // space, and neither loses nor deletes a theme.
    RunOlder(older, drive);
    CHECK(po.at(work).color == "blue" && !po.at(work).theme && Themes(drive) == 3);
    CHECK(summit::RenameSpace(po, work, "Office"));
    RunOlder(older, drive);
    a.run(drive);
    CHECK(pa.at(work).name == "Office" && pa.at(work).theme == summit::CleanTheme(blue) && Themes(drive) == 3);

    // A colour chosen there wins, and the theme does not come back with the
    // colour that it had.
    CHECK(summit::SetSpaceColor(po, work, "green"));
    RunOlder(older, drive);
    b.run(drive);
    CHECK(pb.at(work).color == "green" && !pb.at(work).theme && pb.at(play).theme && Themes(drive) == 2);
    CHECK(summit::SetSpaceColor(po, work, "blue"));
    RunOlder(older, drive);
    a.run(drive);
    b.run(drive);
    CHECK(pa == pb && pa.at(work).color == "blue" && !pa.at(work).theme && Themes(drive) == 2);

    // A theme goes with its space, deleted here or by the older version.
    summit::SpaceContainers none;
    CHECK(summit::RemoveSpace(pa, none, play));
    a.run(drive);
    CHECK(Themes(drive) == 1);
    RunOlder(older, drive);
    CHECK(!po.contains(play) && summit::RemoveSpace(po, none, home));
    RunOlder(older, drive);
    b.run(drive);
    a.run(drive);
    CHECK(pa == pb && pa.size() == 1 && Themes(drive) == 0);

    // A device that went back to a version which drops them from the profile's
    // file, and then forward again: the drive has them still.
    CHECK(summit::SetSpaceTheme(pa, work, blue));
    a.run(drive);
    b.run(drive);
    CHECK(pb.at(work).theme);
    RunOlder(b, drive);
    b.data.profile.spaceThemesLost = true;
    CHECK(!pb.at(work).theme);
    b.run(drive);
    CHECK(pb.at(work).theme && !b.data.profile.spaceThemesLost && Themes(drive) == 1);
    // Taken off there after that, it is off everywhere.
    CHECK(summit::SetSpaceTheme(pb, work, {}));
    b.run(drive);
    a.run(drive);
    CHECK(!pa.at(work).theme && pa.at(work).color == "blue" && Themes(drive) == 0);
}

// The settings of January 2027: a space's hours (#1361), sites never suggested
// (#1365), the sidebar's side (#1378). A space's lock (#1377) stays here.
static void LaterSettings()
{
    Client a, b;
    a.groups = b.groups = Preferences;
    auto& pa = a.data.profile;
    auto& pb = b.data.profile;
    std::string home;
    const auto work = summit::AddSpace(pa.spaces, "Work", "", "", &home);
    CHECK(summit::SetSpaceHours(pa.spaces, work, 8) && pa.NeverSuggest("https://www.bank.test/x") && pa.NeverSuggest("news.test"));
    pa.sidebarSide = "right";
    pa.smallWindowHours = 12;
    pa.spaceLocks.spaces = { work };
    Archive drive;
    a.run(drive);
    for (const auto& [id, row] : drive.rows) CHECK(id.find("spaceLocks") == id.npos && row.value.dump().find("withScreen") == std::string::npos);
    b.run(drive);
    CHECK(pb.spaces == pa.spaces && pb.neverSuggest == pa.neverSuggest && pb.sidebarSide == "right" && pb.smallWindowHours == 12 && pb.spaceLocks.spaces.empty());
    CHECK(pa.spaceLocks.spaces == std::set<std::string> { work });

    // Two devices change different ones.
    CHECK(pa.neverSuggest.erase("bank.test") && pb.NeverSuggest("shop.test") && summit::SetSpaceHours(pb.spaces, work, 0));
    a.run(drive);
    b.run(drive);
    a.run(drive);
    CHECK(pa.neverSuggest == std::set<std::string>({ "news.test", "shop.test" }) && pa.neverSuggest == pb.neverSuggest && pa.spaces.at(work).hours == 0);

    // A version from before 25 December wrote the file without them: the next
    // sync brings them, and deletes them nowhere.
    auto file = nlohmann::json::parse(pb.Serialize());
    for (const char* name : { "spaceHours", "neverSuggest", "sidebarSide", "smallWindowHours" }) file.erase(name);
    std::string error;
    pb = summit::Profile::FromJSON(file, error);
    CHECK(error.empty() && pb.neverSuggest.empty() && pb.lostSettings.size() == 4 && summit::Profile::FromJSON(nlohmann::json::parse(pb.Serialize()), error).lostSettings.size() == 4);
    b.run(drive);
    a.run(drive);
    for (const auto* profile : { &pa, &pb })
        CHECK(profile->neverSuggest.size() == 2 && profile->sidebarSide == "right" && profile->smallWindowHours == 12 && profile->spaces.at(work).hours == 0 && profile->lostSettings.empty());
    // From then on a change there counts.
    pb.sidebarSide = "left";
    pb.neverSuggest.clear();
    b.run(drive);
    a.run(drive);
    CHECK(pa.sidebarSide == "left" && pa.neverSuggest.empty());

    // A site's tweaks (#1362) and Reader's look (#1366). An older version writes
    // its part of the tweaks, and removes the site without the newer part.
    summit::PageTweak tweak;
    tweak.dark = true;
    tweak.tint = "#ff0000";
    pa.pageTweaks["a.test"] = tweak;
    tweak.dark = false;
    tweak.off = true;
    pa.pageTweaks["b.test"] = tweak;
    pa.readerLook.theme = "sepia";
    a.run(drive);
    b.run(drive);
    CHECK(pb.pageTweaks == pa.pageTweaks && pb.pageTweaks.size() == 2 && pb.readerLook.theme == "sepia");
    Client older;
    older.groups = Preferences;
    older.run(drive);
    older.data.profile.pageTweaks.clear();
    Rename(drive, older, "s/pageTweakLooks/", "s/pageTweakThings/");
    older.run(drive);
    Rename(drive, older, "s/pageTweakThings/", "s/pageTweakLooks/");
    a.run(drive);
    b.run(drive);
    CHECK(pa.pageTweaks.size() == 1 && pa.pageTweaks.contains("b.test") && pb.pageTweaks == pa.pageTweaks);

    // The hours go with the space.
    summit::SpaceContainers none;
    CHECK(summit::RemoveSpace(pa.spaces, none, work));
    a.run(drive);
    for (const auto& [id, row] : drive.rows) CHECK(!id.starts_with("s/spaceHours/") || row.value.is_null());
}

// Pinned tabs (#1031): one record per pin. A version of Summit without them
// must neither lose them nor delete them, and two devices that make pins of
// the same tabs have one set.
static void Pins()
{
    using summit::Pin;
    const auto spaces = summit::OrderedSpaces({}, {});
    const auto page = [](const std::string& name, const std::string& parent = {}) {
        Pin pin;
        pin.url = "https://" + name + ".test/";
        pin.space = summit::kFavorites;
        pin.parent = parent;
        return pin;
    };
    const auto folder = [](const std::string& name) {
        Pin pin;
        pin.folder = true;
        pin.title = name;
        pin.space = summit::kFavorites;
        return pin;
    };
    const auto client = [](std::vector<std::string> pinned) {
        Client made;
        made.groups = Preferences;
        summit::WindowSession window;
        for (const auto& name : pinned) window.tabs.push_back({ "https://" + name + ".test/", name });
        window.pinned = window.tabs.size();
        made.data.profile.windows = { window };
        return made;
    };
    // What a version without pins writes of a profile: the window's tabs.
    const auto older = [&](Client& on) {
        auto& profile = on.data.profile;
        summit::FitPins(profile.windows[0], profile.pins, spaces, {});
        auto json = Json::parse(profile.Serialize());
        json.erase("pins");
        json.erase("pinsJoined");
        json["windows"][0].erase("pinIDs");
        std::string error;
        profile = summit::Profile::FromJSON(json, error);
        CHECK(error.empty() && !profile.pinsKept);
    };
    const auto live = [](const Archive& drive) {
        return std::count_if(drive.rows.begin(), drive.rows.end(), [](const auto& row) { return row.first.starts_with("s/pins/") && !row.second.value.is_null(); });
    };

    // Two devices make pins of the same tabs apart from each other.
    auto a = client({ "mail", "news" }), b = client({ "mail", "news", "only-b" });
    auto& pa = a.data.profile;
    auto& pb = b.data.profile;
    CHECK(summit::MakePins(pa, {}) && summit::MakePins(pb, {}));
    Archive drive;
    a.run(drive);
    CHECK(pa.pinsJoined && live(drive) == 2);
    b.run(drive);
    a.run(drive);
    CHECK(pa.pins == pb.pins && pa.pins.size() == 3 && live(drive) == 3 && pb.pinsJoined);

    // Folders, moves and deletions reach the other; nothing is sent twice.
    const auto work = summit::AddPin(pa.pins, spaces, folder("Work"));
    const auto wiki = summit::AddPin(pa.pins, spaces, page("wiki", work));
    a.run(drive);
    b.run(drive);
    CHECK(pb.pins == pa.pins && pb.pins.at(wiki).parent == work && b.run(drive).sent == 0 && a.run(drive).sent == 0);
    const auto news = std::find_if(pb.pins.begin(), pb.pins.end(), [](const auto& pin) { return pin.second.url == "https://news.test/"; })->first;
    CHECK(summit::RemovePin(pb.pins, spaces, news).size() == 1);
    b.run(drive);
    a.run(drive);
    CHECK(!pa.pins.contains(news) && pa.pins == pb.pins);

    // A device that joins late with the pin that was deleted meanwhile does
    // not bring it back, and its own come along.
    auto c = client({ "mail", "news", "only-c" });
    summit::MakePins(c.data.profile, {});
    CHECK(c.data.profile.pins.contains(news));
    // Its settings were synced before there were pins.
    auto before = c.data.profile;
    before.pins.clear();
    before.pinsKept = false;
    std::swap(before, c.data.profile);
    c.run(drive);
    CHECK((c.checkpoint.initialized & Preferences) && !c.data.profile.pinsKept && c.data.profile.pins.empty() && live(drive) == 4);
    c.data.profile.pins = before.pins;
    c.data.profile.pinsKept = true;
    c.run(drive);
    a.run(drive);
    b.run(drive);
    CHECK(!c.data.profile.pins.contains(news) && c.data.profile.pins == pa.pins && pa.pins == pb.pins && live(drive) == 5);

    // A page that is no web page stays here.
    Pin file = page("x");
    file.url = "file:///boot/home/x.html";
    const auto local = summit::AddPin(pa.pins, spaces, file);
    a.run(drive);
    b.run(drive);
    CHECK(!pb.pins.contains(local) && pa.pins.contains(local) && live(drive) == 5);
    summit::RemovePin(pa.pins, spaces, local);

    // An older version has the profile for a while, syncs, and changes a
    // setting; the vault keeps the pins. Then this version again: every pin
    // once, whether its id came from its contents or was new, in its folder.
    const auto all = pa.pins;
    older(a);
    pa.zoomTextOnly = !pa.zoomTextOnly;
    a.run(drive);
    b.run(drive);
    CHECK(live(drive) == 5 && pb.pins == all && pb.zoomTextOnly == pa.zoomTextOnly && !pa.pinsKept);
    CHECK(summit::MakePins(pa, {}) && pa.pins.size() == all.size());
    a.run(drive);
    CHECK(pa.pins == all && live(drive) == 5);
    b.run(drive);
    CHECK(pb.pins == all);
    // The same after a pin was added there, and one deleted here meanwhile.
    older(a);
    auto& window = pa.windows[0];
    window.tabs.insert(window.tabs.begin(), { "https://added.test/", "added" });
    window.pinned = window.tabs.size();
    window.pinTargets.clear();
    window.pinFolders.clear();
    window.pinFolderOf.clear();
    const auto mail = std::find_if(pb.pins.begin(), pb.pins.end(), [](const auto& pin) { return pin.second.url == "https://mail.test/"; })->first;
    summit::RemovePin(pb.pins, spaces, mail);
    b.run(drive);
    summit::MakePins(pa, {});
    a.run(drive);
    b.run(drive);
    CHECK(pa.pins == pb.pins && !pa.pins.contains(mail) && pa.pins.size() == all.size());
    CHECK(std::count_if(pa.pins.begin(), pa.pins.end(), [](const auto& pin) { return pin.second.url == "https://added.test/"; }) == 1);

    // A lost profile: the vault's pins come back, nothing is deleted.
    const auto kept = pb.pins;
    pa = {};
    StartAgain(a.checkpoint, drive, a.data, Preferences);
    summit::MakePins(pa, {});
    a.run(drive);
    b.run(drive);
    CHECK(pa.pins == kept && pb.pins == kept);
    // One without the pins alone, without the lost file being noticed.
    pa.pins.clear();
    pa.pinsKept = pa.pinsJoined = false;
    summit::MakePins(pa, {});
    a.run(drive);
    b.run(drive);
    CHECK(pa.pins == kept && pb.pins == kept);

    // Two folders put into each other at the same time.
    const auto one = summit::AddPin(pa.pins, spaces, folder("One")), two = summit::AddPin(pa.pins, spaces, folder("Two"));
    a.run(drive);
    b.run(drive);
    CHECK(summit::MovePin(pa.pins, spaces, one, summit::kFavorites, two) && summit::MovePin(pb.pins, spaces, two, summit::kFavorites, one));
    a.run(drive);
    b.run(drive);
    a.run(drive);
    CHECK(pa.pins == pb.pins && summit::PlacePins(pa.pins, spaces) == summit::PlacePins(pb.pins, spaces)
        && summit::PlacePins(pa.pins, spaces).size() == pa.pins.size());
    CHECK(a.run(drive).sent == 0 && b.run(drive).sent == 0);

    // All of them deleted here is a deletion.
    pa.pins.clear();
    a.run(drive);
    b.run(drive);
    CHECK(pb.pins.empty() && pb.pinsKept && live(drive) == 0);
}

// The same with pins of spaces and with folders in folders, which an older
// version has no place for: they are in names of its folders (KeepForOlder).
static void PinsThroughOlder()
{
    using summit::Pin;
    Client a, b;
    a.groups = b.groups = Preferences;
    auto& pa = a.data.profile;
    auto& pb = b.data.profile;
    const auto work = summit::AddSpace(pa.spaces, "Work", "", ""), play = summit::AddSpace(pa.spaces, "Play", "", "");
    const auto spaces = summit::OrderedSpaces(pa.spaces, {});
    for (auto* profile : { &pa, &pb }) {
        profile->windows.resize(1);
        profile->windows[0].tabs = { { "https://tab.test/", "tab" } };
        summit::MakePins(*profile, {});
    }
    const auto add = [&](const std::string& name, const std::string& space, const std::string& parent, bool folder) {
        Pin pin;
        pin.folder = folder;
        (folder ? pin.title : pin.url) = folder ? name : "https://" + name + ".test/";
        pin.space = space;
        pin.parent = parent;
        const auto id = summit::AddPin(pa.pins, spaces, pin);
        CHECK(!id.empty());
        return id;
    };
    add("mail", summit::kFavorites, "", false);
    add("wiki", work, "", false);
    add("wiki", play, "", false);
    const auto outer = add("Outer", work, "", true), inner = add("Inner", work, outer, true), other = add("Inner", play, "", true);
    add("deep", work, inner, false);
    add("mid", work, outer, false);
    add("game", play, other, false);
    add("Empty", work, "", true);
    Archive drive;
    const auto both = [&] { a.run(drive); b.run(drive); a.run(drive); b.run(drive); };
    both();
    CHECK(pa.pins == pb.pins && pa.pins.size() == 10);
    // Each page and folder with its space and the folders around it.
    const auto lines = [&](const summit::PinMap& pins) {
        std::multiset<std::string> result;
        for (const auto& [id, pin] : pins) {
            std::string line = pin.folder ? pin.title + "/" : pin.url.substr(8, pin.url.find(".test") - 8);
            for (auto step = pin.parent; !step.empty(); step = pins.at(step).parent) line = pins.at(step).title + "/" + line;
            result.insert((pin.space == work ? "W:" : pin.space == play ? "P:" : pin.space == summit::kFavorites ? "*:" : "?:") + line);
        }
        return result;
    };
    const auto all = pa.pins;
    const auto lined = lines(all);
    const auto older = [&](auto&& change) {
        summit::FitPins(pa.windows[0], pa.pins, spaces, {});
        auto json = Json::parse(pa.Serialize());
        json.erase("pins");
        json.erase("pinsJoined");
        json["windows"][0].erase("pinIDs");
        std::string error;
        pa = summit::Profile::FromJSON(json, error);
        CHECK(error.empty() && !pa.pinsKept);
        a.run(drive); // it syncs too
        change(pa.windows[0]);
        summit::MakePins(pa, {});
        both();
    };
    older([](auto&) {});
    CHECK(pa.pins == pb.pins && pb.pins == all);
    CHECK(a.run(drive).sent == 0 && b.run(drive).sent == 0);

    // Meanwhile the older version pinned a page, unpinned one and renamed a
    // folder. The new page is a favorite; the one unpinned there is back, and
    // the folder has its name again, as nothing says that the user did it.
    older([](auto& window) {
        window.tabs.insert(window.tabs.begin() + long(window.pinned), { "https://new.test/", "new" });
        ++window.pinned;
        window.pinTargets.push_back("https://new.test/");
        window.pinTitles.push_back("");
        window.pinFolderOf.push_back(0);
        const auto at = size_t(std::find(window.pinTargets.begin(), window.pinTargets.end(), "https://mail.test/") - window.pinTargets.begin());
        CHECK(at < window.pinned);
        window.tabs.erase(window.tabs.begin() + long(at));
        window.pinTargets.erase(window.pinTargets.begin() + long(at));
        window.pinTitles.erase(window.pinTitles.begin() + long(at));
        window.pinFolderOf.erase(window.pinFolderOf.begin() + long(at));
        --window.pinned;
        bool renamed = false;
        for (auto& folder : window.pinFolders)
            if (folder.title.ends_with("Outer")) folder.title = "Mine", renamed = true;
        CHECK(renamed);
    });
    auto expected = lined;
    expected.insert("*:new");
    for (const auto& line : lines(pa.pins)) if (!expected.contains(line)) std::cerr << "more: " << line << "\n";
    for (const auto& line : expected) if (!lines(pa.pins).contains(line)) std::cerr << "less: " << line << "\n";
    CHECK(pa.pins == pb.pins && lines(pa.pins) == expected);
    CHECK(a.run(drive).sent == 0 && b.run(drive).sent == 0);
}

// "Always open this site in" (#683): the rule names its container by name,
// as each device has identifiers of its own.
static void ContainerRules()
{
    Archive archive;
    Client a, b;
    a.groups = b.groups = Preferences;
    auto& ra = a.data.profile.containerRules;
    auto& rb = b.data.profile.containerRules;
    const std::vector<summit::NamedContainer> onA {{1, "Personal"}, {2, "Work"}, {9, "Travel"}};
    const std::vector<summit::NamedContainer> onB {{1, "Personal"}, {5, "Work"}};
    CHECK(summit::SetContainerRule(ra, "work.example", 2) && summit::SetContainerRule(ra, "air.example", 9));
    // Not sent before the front end named its container.
    a.run(archive);
    b.run(archive);
    CHECK(rb.empty() && ra.size() == 2);
    CHECK(summit::ResolveContainerRules(ra, onA) && !summit::ResolveContainerRules(ra, onA));
    a.run(archive);
    CHECK(b.run(archive).changed == Preferences && rb.size() == 2);
    // No local rule knows either name yet: both wait, and do nothing.
    CHECK(!summit::ContainerForHost(rb, "work.example") && summit::WaitingContainerRules(rb).size() == 2);
    CHECK(summit::ResolveContainerRules(rb, onB));
    CHECK(summit::ContainerForHost(rb, "work.example") == 5u && !summit::ContainerForHost(rb, "air.example"));
    CHECK(summit::WaitingContainerRules(rb).at("Travel") == std::vector<std::string> {"air.example"});
    // Kept in the profile, waiting ones too.
    std::string error;
    CHECK(summit::Profile::FromJSON(Json::parse(b.data.profile.Serialize()), error).containerRules == rb && error.empty());
    // A device's identifiers are not a change to send, nor is the order.
    CHECK(!b.run(archive).sent && !a.run(archive).changed && !b.run(archive).changed);
    CHECK(ra[0].container == 2 && ra[1].container == 9);
    // A rule of a container this device already uses applies at once.
    CHECK(summit::SetContainerRule(ra, "mail.example", 2) && summit::ResolveContainerRules(ra, onA));
    a.run(archive);
    b.run(archive);
    CHECK(summit::ContainerForHost(rb, "mail.example") == 5u);
    // A container of the name appears: the waiting rule applies.
    auto more = onB;
    more.push_back({7, "Travel"});
    CHECK(summit::ResolveContainerRules(rb, more) && summit::ContainerForHost(rb, "air.example") == 7u);
    CHECK(!b.run(archive).sent);
    // Another container for a site; a rule removed; a container removed.
    CHECK(summit::SetContainerRule(rb, "mail.example", 1) && summit::ResolveContainerRules(rb, more));
    CHECK(summit::SetContainerRule(rb, "work.example", 0));
    b.run(archive);
    a.run(archive);
    CHECK(summit::ContainerForHost(ra, "mail.example") == 0u || !summit::ContainerForHost(ra, "mail.example"));
    CHECK(summit::ResolveContainerRules(ra, onA) && summit::ContainerForHost(ra, "mail.example") == 1u);
    CHECK(!summit::ContainerForHost(ra, "work.example") && ra.size() == 2);
    CHECK(summit::PruneContainerRules(ra, {1, 2}) == 1);
    a.run(archive);
    b.run(archive);
    CHECK(rb.size() == 1 && rb[0].host == "mail.example");
    // A container renamed: its rules follow.
    CHECK(summit::ResolveContainerRules(rb, {{1, "Home"}}));
    b.run(archive);
    a.run(archive);
    CHECK(ra.size() == 1 && !ra[0].container && ra[0].name == "Home");
    // Bad records are refused.
    for (const Json& bad : {Json::array({"mail.example", ""}), Json::array({"mail.example", 1}), Json::array({"other.example", "Home"}),
        Json::array({"mail.example"})}) {
        Archive broken = archive;
        broken.rows.at("s/containerRules/" + Hash("mail.example")).value = bad;
        Client c;
        c.groups = Preferences;
        bool refused = false;
        try { Merge(broken, c.checkpoint, c.data, c.groups, c.id); } catch (const std::exception&) { refused = true; }
        CHECK(refused);
    }
}

// Link rules (#715): one setting, so the list of the last change counts.
// Containers, spaces and profiles are named; a device may lack them.
static void LinkRules()
{
    using namespace summit::routing;
    Archive archive;
    Client a, b;
    a.groups = b.groups = Preferences;
    auto& ra = a.data.profile.linkRouting;
    auto& rb = b.data.profile.linkRouting;
    a.run(archive);
    b.run(archive);
    CHECK(rb.Empty());
    Rule work, notes, bank;
    work.text = "work.example";
    work.pages = true;
    work.container = "Travel";
    notes.match = Match::Pattern;
    notes.text = "docs.example/notes/*";
    notes.source = "org.mail";
    notes.target = Target::Window;
    notes.profile = "Office";
    bank.text = "bank.example";
    bank.target = Target::PrivateWindow;
    ra.rules = {work, notes, bank};
    ra.rewrites = {{true, "www.a.example", "old.a.example"}, {false, "b.example", "c.example"}};
    ra.fallback.target = Target::SmallWindow;
    a.run(archive);
    const auto containers = b.data.profile.containerRules;
    const auto spaces = b.data.profile.spaces;
    CHECK(b.run(archive).changed == Preferences);
    // Rules with their order, rewrites and the fallback, and they decide the same.
    CHECK(rb == ra && rb.rules.size() == 3 && rb.rewrites.size() == 2);
    CHECK(Rewrite(rb, "https://www.a.example/x") == "https://old.a.example/x" && !Rewrite(rb, "https://b.example/"));
    CHECK(Route(rb, {"https://bank.example/", "", true}).target == Target::PrivateWindow);
    CHECK(Route(rb, {"https://else.example/", "", true}).target == Target::SmallWindow);
    // Names this device lacks: the rule still names them, so its front end
    // sees that it has none and opens the link as usual. Nothing is made.
    CHECK(Route(rb, {"https://work.example/", "", false}).container == "Travel");
    CHECK(Route(rb, {"https://docs.example/notes/1", "org.mail", true}).profile == "Office");
    CHECK(b.data.profile.containerRules == containers && b.data.profile.spaces == spaces && b.data.profile.spaceContainers.empty());
    // Kept there, and not sent back as a change.
    std::string error;
    CHECK(summit::Profile::FromJSON(Json::parse(b.data.profile.Serialize()), error).linkRouting == ra && error.empty());
    CHECK(!b.run(archive).sent && !a.run(archive).changed);
    // Removed on one device, gone on the other, in both directions.
    ra.rules.erase(ra.rules.begin());
    ra.rewrites.pop_back();
    a.run(archive);
    b.run(archive);
    CHECK(rb == ra && rb.rules.size() == 2 && rb.rewrites.size() == 1);
    CHECK(Route(rb, {"https://work.example/", "", false}).rule == -2);
    rb = {};
    b.run(archive);
    a.run(archive);
    CHECK(ra.Empty() && ra.fallback.target == Target::Default);
}

// The same address saved on two devices, whose ids are random.
static void EqualAddresses()
{
    const auto address = [](const char* id, int64_t added, const char* city = "City") {
        return summit::AutoFillAddress {id, "User", "Example", "", "One Street", city, "", "1000", "NZ", "", "", added};
    };
    const auto ids = [](const Client& client) {
        std::vector<std::string> all;
        for (const auto& item : client.data.profile.autoFillAddresses) all.push_back(item.id);
        std::sort(all.begin(), all.end());
        return all;
    };
    using IDs = std::vector<std::string>;
    // Connected one after the other: the vault's stays, on both devices.
    for (const char* other : {"a1", "a9"}) {
        Archive archive;
        Client a, b;
        a.groups = b.groups = Forms;
        a.data.profile.autoFillAddresses = {address("a5", 10)};
        b.data.profile.autoFillAddresses = {address(other, 20), address("b1", 30, "Elsewhere")};
        a.run(archive);
        b.run(archive);
        CHECK(ids(b) == IDs({"a5", "b1"}));
        CHECK(a.run(archive).sent == 0 && ids(a) == IDs({"a5", "b1"}) && b.run(archive).sent == 0);
        // A second one that a person adds later stays, also on the other side.
        b.data.profile.autoFillAddresses.push_back(address("c1", 40));
        for (int i = 0; i < 2; ++i) {
            b.run(archive);
            a.run(archive);
            CHECK(ids(a) == IDs({"a5", "b1", "c1"}) && ids(b) == ids(a));
        }
        // So does one saved again after both were removed.
        a.data.profile.autoFillAddresses.clear();
        a.run(archive);
        b.run(archive);
        CHECK(ids(b).empty());
        b.data.profile.autoFillAddresses = {address("d1", 50)};
        b.run(archive);
        a.run(archive);
        CHECK(ids(a) == IDs({"d1"}));
        // Saved on both while connected, before they hear of each other.
        a.data.profile.autoFillAddresses.push_back(address("e1", 60, "New"));
        b.data.profile.autoFillAddresses.push_back(address("e2", 61, "New"));
        a.run(archive);
        b.run(archive);
        a.run(archive);
        CHECK(ids(a) == IDs({"d1", "e1"}) && ids(b) == ids(a));
    }
    // Connected at the same moment: both files are there, and each device
    // joins them without the other's answer.
    for (int scenario = 0; scenario < 3; ++scenario) {
        Archive first, second;
        Client a, b;
        a.groups = b.groups = Forms;
        a.data.profile.autoFillAddresses = {address("a5", 10), address("a6", 11)};
        b.data.profile.autoFillAddresses = {address("a2", 20)};
        a.run(first);
        b.run(second);
        // Changed here in the meantime: not the same any more.
        const auto changed = [&]() -> std::string& {
            return std::ranges::find(a.data.profile.autoFillAddresses, "a5", &summit::AutoFillAddress::id)->tel;
        };
        if (scenario == 1) changed() = "123";
        const auto both = [&] {
            Archive all;
            all.Include(first.Encode(), first.Name(a.id));
            all.Include(second.Encode(), second.Name(b.id));
            return all;
        };
        auto mine = both(), theirs = both();
        a.run(mine);
        if (scenario == 1) {
            CHECK(ids(a) == IDs({"a2", "a5"}) && changed() == "123");
            continue;
        }
        CHECK(ids(a) == IDs({"a2"}));
        if (scenario == 2) theirs = mine;
        b.run(theirs);
        CHECK(ids(b) == ids(a));
        Archive end;
        end.Include(mine.Encode(), mine.Name(a.id));
        if (scenario == 0) end.Include(theirs.Encode(), theirs.Name(b.id));
        a.run(end);
        CHECK(ids(a) == IDs({"a2"}));
        b.run(end);
        CHECK(ids(b) == ids(a) && a.run(end).sent == 0);
    }
    // A device that syncs other things only leaves them alone.
    Archive archive;
    Client a, b;
    a.groups = Forms;
    b.groups = History;
    a.data.profile.autoFillAddresses = {address("a5", 10)};
    b.data.profile.autoFillAddresses = {address("a1", 20)};
    a.run(archive);
    b.run(archive);
    CHECK(ids(a) == IDs({"a5"}) && ids(b) == IDs({"a1"}));
}
int main()
{
    LinkRules();
    EqualAddresses();
    ContainerRules();
    MultipleHeads();
    CompetingPasswords();
    CustomSearchEngines();
    OpenTabs();
    LateHistoryTitle();
    PhoneAndWindowsStore();
    NewListOfSignIns();
    PageScripts();
    IndependentSites();
    DifferentVersions();
    Spaces();
    SpaceThemes();
    LaterSettings();
    Pins();
    PinsThroughOlder();
    // Refuse to publish a version the next device would reject.
    Archive full;
    for (int i = 0; i <= 1024; ++i) full.seen[Hash(std::to_string(i)).substr(0, 32)] = 1;
    Refused([&] { full.Encode(); });
    full.seen.clear();
    full.clock = uint64_t(1) << 60;
    Refused([&] { full.Encode(); });
    summit::Profile oauth;
    for (const auto& url : {"http://127.0.0.1:53682/auth?state=one-time", "http://127.0.0.1:53682/?code=one-time",
        "https://accounts.google.com/o/oauth2/v2/auth?state=one-time",
        "https://accounts.google.com/signin?continue=127.0.0.1%3A53682%2Fone-time"}) {
        CHECK(!oauth.Visit({url, "one-time"}));
        oauth.windows.emplace_back().tabs.push_back({url, "one-time"});
        oauth.RecordClosedSession({{url, "one-time"}}, false, 0);
    }
    CHECK(oauth.Serialize().find("one-time") == std::string::npos);
    CHECK(oauth.Visit({"https://accounts.google.com/", "Account"}));
    Archive archive;
    Client a, b;
    auto& pa = a.data.profile;
    auto& pb = b.data.profile;
    pa.homeURL = "https://home.example.org/";
    pa.verticalTabs = true;
    pa.verticalTabsCollapsed = true;
    pa.addressInSidebar = true;
    pa.network.gpc = false;
    pa.network.proxy.http = "private-proxy";
    pa.mcpToken = "private-mcp";
    pa.mcpEnabled = true;
    pa.trustedCertificates.push_back({"private-certificate", "", "", 0});
    pa.windows.push_back({});
    pa.windows.back().tabs.push_back({"https://private-window.test/", "private"});
    pa.translation.autoBlendIn = true;
    pa.translation.target = "en";
    pa.translation.history.push_back({"fr", "en", "private-translation", "", 0});
    pa.sitePermissions["camera"]["https://private-grant.test"] = true;
    pa.siteZoom["example.org"] = 1.5;
    pa.siteShields["example.org"].scriptsOff = true;
    pa.autoFillAddresses.push_back({"a123", "User", "Example", "", "One Street", "City", "State", "1000", "NZ", "", "", 10});
    pa.VisitWithTransitionAt({"https://example.org/", "History"}, 1, 10000000);
    summit::AddToReadingList(pa.readingList, "https://example.org/list", "Reading", 1);
    pa.readingList[0].archived = 99;
    a.data.forms = {{"email", "person@example.org", "example.org", 1, 2, 3}};
    a.data.secrets.logins = {{"https://example.org", "person", "test-only"}};
    a.data.secrets.passkeys = {NewPasskey()};
    CHECK(ValidPasskey(a.data.secrets.passkeys.front()));
    auto bad = a.data.secrets.passkeys.front();
    bad.key += "extra";
    CHECK(!ValidPasskey(bad));
    CHECK(!WebsiteOrigin("proxy://example.org:42"));
    CHECK(!WebsiteOrigin("https://person@site.test"));
    const auto folder = pa.bookmarks.AddFolder(1, "My folder");
    const auto bookmark = pa.bookmarks.Add({"https://example.org/book", "Example"}, folder);
    CHECK(pa.bookmarks.SetMetadata(bookmark, {"Description", {"tag"}, {{"ex", "", ""}}}));
    pa.bookmarks.AddSeparator(folder);
    const auto other = pb.bookmarks.Add({"https://elsewhere.example/", "Independent"}, 2);
    CHECK(folder == other);
    pb.mcpToken = "local";
    const auto first = a.run(archive);
    CHECK(first.sent > 8 && first.received == 0);
    const auto bytes = archive.Encode().dump();
    CHECK(bytes.find("private-") == bytes.npos && bytes.find("archived") == bytes.npos);
    CHECK(a.run(archive).sent == 0);
    const auto joined = b.run(archive);
    CHECK(joined.sent == 1 && joined.received > 8);
    CHECK(pb.mcpToken == "local" && !pb.mcpEnabled && pb.windows.empty() && pb.translation.history.empty());
    CHECK(pb.translation.autoBlendIn && pb.translation.target == "en");
    CHECK(pb.verticalTabs && pb.verticalTabsCollapsed && pb.addressInSidebar);
    CHECK(pb.homeURL == pa.homeURL && !pb.network.gpc && pb.network.proxy.http.empty());
    CHECK(pb.sitePermissions.empty() && pb.trustedCertificates.empty());
    CHECK(pb.siteZoom == pa.siteZoom && pb.siteShields == pa.siteShields);
    CHECK(pb.autoFillAddresses == pa.autoFillAddresses && b.data.forms == a.data.forms);
    CHECK(b.data.secrets == a.data.secrets);
    CHECK(pb.readingList.size() == 1 && !pb.readingList[0].archived);
    CHECK(pb.bookmarks.Find(other)->title == "Independent");
    CHECK(pb.bookmarks.FindURL("https://example.org/book")->metadata.tags.at(0) == "tag");
    CHECK(pb.bookmarks.SeparatorCount() == 1 && pb.bookmarks.FolderCount() == 1);
    CHECK(pa.readingList[0].archived == 99);
    CHECK(a.run(archive).sent == 0 && pa.bookmarks.Find(bookmark)->title == "Example");
    CHECK(pa.bookmarks.Count() == 2 && pa.bookmarks.Find(folder)->children.size() == 2);
    CHECK(a.run(archive).changed == 0);
    CHECK(b.run(archive).sent == 0);

    // Offline edits and selective sync. An unselected group is never a
    // mass deletion, and local changes are picked up when enabled again.
    b.groups = Bookmarks | Preferences;
    b.data.forms.clear();
    pb.history.clear();
    pb.verticalTabs = false;
    pb.verticalTabsCollapsed = false;
    pa.bookmarks.Edit(bookmark, "Edited", "https://example.org/new");
    pa.bookmarks.Move(bookmark, 2, 0);
    pa.searchEngine = "google";
    a.run(archive);
    b.run(archive);
    CHECK(pb.bookmarks.Contains("https://example.org/new") && pb.searchEngine == "google");
    a.run(archive);
    CHECK(!pa.verticalTabs && !pa.verticalTabsCollapsed && !pa.history.empty() && !a.data.forms.empty());
    CHECK(pa.bookmarks.Find(bookmark)->title == "Edited");
    b.groups = kAllData;
    b.run(archive);
    a.run(archive);
    CHECK(pa.history.empty() && a.data.forms.empty());
    CHECK(pa.bookmarks.Remove(folder));
    a.data.secrets.logins.clear();
    a.data.secrets.passkeys.clear();
    a.run(archive);
    b.run(archive);
    CHECK(b.data.secrets == Secrets() && pb.bookmarks.FolderCount() == 0);
    CHECK(archive.Encode().dump().find("test-only") == std::string::npos);
    Client later;
    later.run(archive);
    CHECK(later.data.profile.history.empty() && later.data.secrets == Secrets());
    Refused([&] { Archive empty; a.run(empty); });

    // Independent devices publishing concurrently. Either listing order
    // gives the same tree and history, including individual visits.
    auto fork = archive;
    pa.VisitWithTransitionAt({"https://both.org/", "A"}, 1, 20000000);
    pb.VisitWithTransitionAt({"https://both.org/", "B"}, 2, 30000000);
    pa.bookmarks.Add({"https://a.test/", "A"}, 1);
    pb.bookmarks.Add({"https://b.test/", "B"}, 1);
    a.run(archive);
    b.run(fork);
    auto original = archive;
    archive.Include(fork.Encode(), fork.Name(b.id));
    fork.Include(original.Encode(), original.Name(a.id));
    auto reverse = a;
    reverse.run(fork);
    a.run(archive);
    CHECK(archive.Encode() == fork.Encode());
    b.run(archive);
    for (auto* profile : {&pa, &pb}) {
        CHECK(profile->bookmarks.Contains("https://a.test/") && profile->bookmarks.Contains("https://b.test/"));
        CHECK(profile->history.size() == 1 && profile->history.front().visitTimes.size() == 2);
    }
    CHECK(a.run(archive).sent == 0);
    auto live = pa, next = pa;
    live.homeURL = "https://changed.org/";
    next.homeURL = "https://remote.org/";
    CHECK(!Apply(live, pa, next, Preferences));
    CHECK(live.homeURL == "https://changed.org/");
    CHECK(Apply(live, pa, next, History) && live.homeURL == "https://changed.org/");
    // What front ends say about devices and tabs.
    CHECK(DeviceDetail({"x", "Desk", "linux", 1000, {}}, 1000) == "Linux · just now");
    CHECK(DeviceDetail({"x", "Desk", "airos", 1000, {}}, 1000 + 5 * 60) == "air/OS · 5 minutes ago");
    CHECK(DeviceDetail({"x", "Desk", "new", 1000, {}}, 1000 + 3600) == "1 hour ago");
    CHECK(DeviceDetail({"x", "Desk", "android", 1000, {}}, 1000 + 3 * 86400) == "Android · 3 days ago");
    CHECK(DeviceDetail({"x", "Desk", "windows", 0, {}}, 1000) == "Windows");
    CHECK(DeviceDetail({"x", "Mac", "macos", 0, {}}, 1000) == "macOS");
    CHECK(DeviceDetail({"x", "Phone", "ios", 0, {}}, 1000) == "iOS");
    CHECK(DeviceDetail({"x", "Tablet", "ipados", 0, {}}, 1000) == "iPadOS");
    CHECK(ArrivalText({}).empty());
    CHECK(ArrivalText({{"1", "a", "b", "Phone", "https://a.test/x", "Page", 1}}) == "Tab from Phone: Page");
    CHECK(ArrivalText({{"1", "a", "b", "", "https://a.test/x", "Page", 1}}) == "Tab from another device: Page");
    CHECK(ArrivalText({{"1", "a", "b", "Phone", "https://a.test/", "", 1}, {"2", "a", "b", "Phone", "https://b.test/", "", 2}}) == "2 tabs from Phone");
    CHECK(ArrivalText({{"1", "a", "b", "Phone", "https://a.test/", "", 1}, {"2", "a", "c", "Desk", "https://b.test/", "", 2}}) == "2 tabs from other devices");
    auto malformed = archive.Encode();
    malformed["version"] = 3;
    Refused([&] { Archive bad; bad.Include(malformed, archive.Name(a.id)); });
    Refused([&] { Archive bad; bad.Include(archive.Encode(), std::string(49, '0')); });
    std::cout << "Sync record tests passed\n";
}
