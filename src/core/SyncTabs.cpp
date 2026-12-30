#include "SyncTabs.h"
#include "Address.h"
#include "Favicon.h"
#include "Suggest.h"
#include "SyncRecords.h"
#include <algorithm>

namespace summit::sync {
namespace {
constexpr size_t kMaxURL = 2048, kMaxTitle = 120, kMaxBytes = 48 * 1024;
constexpr std::string_view kOpen = "s/openTabs/", kSent = "s/sentTabs/";
// A clock before this (January 2024) was never set: nothing expires by it.
constexpr int64_t kSaneClock = 1704067200;

std::string Text(const Json& value, const char* name)
{
    const auto it = value.find(name);
    return it != value.end() && it->is_string() ? it->get<std::string>() : std::string();
}

int64_t Number(const Json& value, const char* name)
{
    const auto it = value.find(name);
    return it != value.end() && it->is_number_integer() ? it->get<int64_t>() : 0;
}

bool Device(std::string_view id) { return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == std::string_view::npos; }

Json Encode(const DeviceTabs& device)
{
    auto tabs = Json::array();
    for (const auto& tab : device.tabs) tabs.push_back({{"url", tab.url}, {"title", tab.title}, {"active", tab.active}});
    return {{"name", device.name}, {"platform", device.platform}, {"updated", device.updated}, {"tabs", std::move(tabs)}};
}

// These records are other devices' notes, not the user's data: an odd one is
// passed over, never a reason to stop the sync.
DeviceTabs DecodeDevice(std::string id, const Json& value)
{
    DeviceTabs device{std::move(id), CleanDeviceName(Text(value, "name")), DisplayText(Text(value, "platform"), 16), Number(value, "updated"), {}};
    if (const auto tabs = value.find("tabs"); tabs != value.end() && tabs->is_array())
        for (const auto& tab : *tabs)
            if (tab.is_object()) device.tabs.push_back({Text(tab, "url"), Text(tab, "title"), Number(tab, "active")});
    device.tabs = TabsToSync(std::move(device.tabs));
    return device;
}
}

bool CanSendTab(const std::string& url)
{
    return url.size() <= kMaxURL && !ProtocolOrigin(url).empty() && !SyncAuthorizationURL(url);
}

std::string CleanDeviceName(const std::string& name) { return DisplayText(name, 40); }

std::vector<SyncedTab> TabsToSync(std::vector<SyncedTab> tabs)
{
    std::erase_if(tabs, [](const auto& tab) { return !CanSendTab(tab.url); });
    std::stable_sort(tabs.begin(), tabs.end(), [](const auto& a, const auto& b) { return a.active > b.active; });
    std::set<std::string> known;
    size_t bytes = 0;
    std::vector<SyncedTab> kept;
    for (auto& tab : tabs) {
        tab.title = DisplayText(tab.title, kMaxTitle);
        if (!known.insert(tab.url).second) continue;
        bytes += tab.url.size() + tab.title.size() + 40;
        if (kept.size() == kMaxSyncedTabs || bytes > kMaxBytes) break;
        kept.push_back(std::move(tab));
    }
    return kept;
}

bool TabRecord(std::string_view id) { return id.starts_with(kOpen) || id.starts_with(kSent); }

void MergeTabs(Archive& archive, const TabInput& input, bool chosen, const std::string& device, bool writing,
    const std::function<void(const std::string& id, const Json& value)>& publish, TabOutput& out)
{
    const auto mine = std::string(kOpen) + device;
    const auto live = [&](const std::string& id) -> const Json* {
        const auto row = archive.rows.find(id);
        return row == archive.rows.end() || !row->second.value.is_object() ? nullptr : &row->second.value;
    };
    if (!chosen) {
        // Turned off here: this device's tabs leave the vault.
        if (live(mine)) publish(mine, nullptr);
        return;
    }
    const auto now = input.now;
    const auto older = [&](int64_t time, int64_t age) { return now >= kSaneClock && time < now - age; };
    std::vector<std::pair<std::string, Json>> changes;
    std::set<std::string> taken; // slots of mine that still hold a tab
    for (const auto& [id, row] : archive.rows) {
        if (!TabRecord(id) || row.value.is_null()) continue;
        if (id.starts_with(kOpen)) {
            const auto owner = id.substr(kOpen.size());
            if (owner == device) continue;
            auto other = Device(owner) && row.value.is_object() ? DecodeDevice(owner, row.value) : DeviceTabs();
            if (input.forget.contains(owner) || older(other.updated, kDeviceLifetime)) changes.emplace_back(id, nullptr);
            else if (!other.name.empty()) out.devices.push_back(std::move(other));
            continue;
        }
        // s/sentTabs/<sender>-<slot>
        const auto from = id.substr(kSent.size(), 32);
        SentTab tab;
        if (row.value.is_object())
            tab = {Text(row.value, "id"), Text(row.value, "to"), from, CleanDeviceName(Text(row.value, "fromName")),
                Text(row.value, "url"), DisplayText(Text(row.value, "title"), kMaxTitle), Number(row.value, "sent")};
        if (from == device && std::any_of(input.outbox.begin(), input.outbox.end(), [&](const auto& sent) { return sent.id == tab.id; }))
            out.placed.insert(tab.id); // its upload's reply was lost
        const bool expired = older(tab.sent, kSentTabLifetime);
        if (tab.to == device) {
            if (!expired && !tab.id.empty() && tab.id.size() <= 64 && CanSendTab(tab.url) && !input.seen.contains(tab.id)) out.arrived.push_back(std::move(tab));
            changes.emplace_back(id, nullptr);
        } else if ((expired && from == device) || older(tab.sent, 4 * kSentTabLifetime)) changes.emplace_back(id, nullptr);
        else if (from == device) taken.insert(id);
    }
    size_t slot = 0;
    for (const auto& tab : input.outbox) {
        if (out.placed.contains(tab.id)) continue;
        if (older(tab.sent, kSentTabLifetime) || !CanSendTab(tab.url) || !Device(tab.to)) {
            out.placed.insert(tab.id);
            continue;
        }
        std::string id;
        // A slot is used again once its tab was taken, so deletion records
        // do not pile up.
        while (slot < kMaxWaitingTabs && taken.contains(id = std::string(kSent) + device + "-" + std::to_string(slot))) ++slot;
        if (slot == kMaxWaitingTabs) break;
        ++slot;
        std::erase_if(changes, [&](const auto& change) { return change.first == id; });
        changes.emplace_back(id, Json{{"id", tab.id}, {"to", tab.to}, {"fromName", input.mine.name}, {"url", tab.url}, {"title", tab.title}, {"sent", tab.sent}});
        out.placed.insert(tab.id);
    }
    if (!input.mine.name.empty()) {
        auto own = input.mine;
        own.updated = now;
        own.tabs = TabsToSync(std::move(own.tabs));
        const auto* before = live(mine);
        auto old = before ? DecodeDevice(device, *before) : DeviceTabs();
        const auto age = now - old.updated;
        // Looking at a tab again changes only its time and maybe its place.
        const bool same = before && old.name == own.name && old.platform == own.platform
            && std::equal(old.tabs.begin(), old.tabs.end(), own.tabs.begin(), own.tabs.end(),
                [](const auto& a, const auto& b) { return a.url == b.url && a.title == b.title; });
        // Unchanged tabs are written once a day, to say the device is alive.
        if (!before || (same ? age >= 24 * 3600 || age < 0
                             : writing || !changes.empty() || age >= kTabsWriteInterval || age < 0))
            changes.emplace_back(mine, Encode(own));
    }
    for (const auto& [id, value] : changes) publish(id, value);
    std::sort(out.devices.begin(), out.devices.end(), [](const auto& a, const auto& b) { return a.updated > b.updated; });
    std::sort(out.arrived.begin(), out.arrived.end(), [](const auto& a, const auto& b) { return a.sent < b.sent; });
}

std::string DeviceDetail(const DeviceTabs& device, int64_t now)
{
    const auto& id = device.platform;
    const std::string platform = id == "airos" ? "air/OS" : id == "haiku" ? "Haiku" : id == "linux" ? "Linux" : id == "windows" ? "Windows" : id == "android" ? "Android"
        : id == "macos" ? "macOS" : id == "ios" ? "iOS" : id == "ipados" ? "iPadOS" : "";
    if (device.updated <= 0) return platform;
    const int64_t minutes = std::max<int64_t>(0, now - device.updated) / 60;
    auto count = [](int64_t n, const char* unit) { return std::to_string(n) + " " + unit + (n == 1 ? " ago" : "s ago"); };
    const auto ago = minutes < 2 ? std::string("just now") : minutes < 60 ? count(minutes, "minute")
        : minutes < 48 * 60 ? count(minutes / 60, "hour") : count(minutes / 1440, "day");
    return platform.empty() ? ago : platform + " · " + ago;
}

std::string ArrivalText(const std::vector<SentTab>& tabs)
{
    if (tabs.empty()) return {};
    const auto& first = tabs.front();
    const std::string from = first.fromName.empty() ? "another device" : first.fromName;
    if (tabs.size() == 1) return "Tab from " + from + ": " + (first.title.empty() ? ShortAddress(first.url) : first.title);
    const bool one = std::all_of(tabs.begin(), tabs.end(), [&](const auto& tab) { return tab.from == first.from; });
    return std::to_string(tabs.size()) + " tabs from " + (one ? from : "other devices");
}

void to_json(Json& json, const SyncedTab& tab) { json = {{"url", tab.url}, {"title", tab.title}, {"active", tab.active}}; }
void to_json(Json& json, const SentTab& tab)
{
    json = {{"id", tab.id}, {"to", tab.to}, {"from", tab.from}, {"fromName", tab.fromName}, {"url", tab.url}, {"title", tab.title}, {"sent", tab.sent}};
}
void from_json(const Json& json, SentTab& tab)
{
    tab = {Text(json, "id"), Text(json, "to"), Text(json, "from"), CleanDeviceName(Text(json, "fromName")), Text(json, "url"),
        DisplayText(Text(json, "title"), kMaxTitle), Number(json, "sent")};
}
void to_json(Json& json, const DeviceTabs& device)
{
    json = Encode(device);
    json["id"] = device.id;
}
void from_json(const Json& json, DeviceTabs& device) { device = DecodeDevice(Text(json, "id"), json); }
}
