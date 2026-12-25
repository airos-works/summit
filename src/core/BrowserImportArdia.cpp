#include "BrowserImportParts.h"
#include "ImportDatabase.h"
#include "TabOrganizer.h"

#include <nlohmann/json.hpp>
#include <set>

namespace summit::importing {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;

const Json& Field(const Json& object, std::string_view key)
{
    static const Json none;
    auto it = object.find(key);
    return it == object.end() ? none : *it;
}

std::string_view Text(const Json& value)
{
    return value.is_string() ? value.get_ref<const std::string&>() : std::string_view();
}

std::string_view Text(const Json& object, std::string_view key)
{
    return Text(Field(object, key));
}

bool Private(const Json& row)
{
    return Field(row, "incognito") == true || Field(row, "private") == true || Field(row, "locked") == true
        || Text(row, "id").starts_with("incognito:") || Text(row, "profileId").starts_with("incognito:")
        || Text(row, "dataId").starts_with("incognito:");
}

// Ardia's arrays and id-keyed maps have the same records. The explicit
// order, where present, is authoritative. In particular, a row left over
// after removing a window is not an invitation to reopen it.
struct Table {
    std::map<std::string_view, const Json*> byId;
    std::vector<std::string_view> order;
    Table(const Json& rows, const Json* ids = nullptr)
    {
        for (auto it = rows.begin(); it != rows.end(); ++it) {
            const auto id = Text(*it, "id");
            if (id.empty() || (rows.is_object() && it.key() != id) || Private(*it)) continue;
            if (byId.emplace(id, &*it).second && ids && !ids->is_array()) order.push_back(id);
        }
        if (ids && ids->is_array()) {
            std::set<std::string_view> seen;
            for (const auto& item : *ids) {
                const auto id = Text(item);
                if (byId.contains(id) && seen.insert(id).second) order.push_back(id);
            }
        }
    }
};

bool Windows(const Json& data, std::vector<Window>& out)
{
    for (const auto* name : { "profiles", "windows", "tabs" })
        if (!Field(data, name).is_structured()) return false;
    const Table profiles(Field(data, "profiles"), &Field(data, "profileOrder"));
    const Table windows(Field(data, "windows"), &Field(data, "windowOrder"));
    const Table tabs(Field(data, "tabs"));
    std::map<std::string_view, size_t> spaces;
    for (auto id : profiles.order) spaces.emplace(id, spaces.size() + 1);
    size_t count = 0;
    for (auto id : windows.order) {
        const auto& row = *windows.byId.at(id);
        const auto& members = Field(row, "tabIds");
        if (!members.is_array() || (row.contains("kind") && Text(row, "kind") != "main")) continue;
        const auto active = Text(row, "profileId");
        // A window has an active tab for each space. Give each nonempty
        // space a Summit window, with the visible space first.
        std::map<size_t, Window> grouped;
        std::set<std::string_view> seen;
        for (const auto& member : members) {
            const auto key = Text(member);
            const auto match = tabs.byId.find(key);
            if (match == tabs.byId.end() || !seen.insert(key).second) continue;
            const auto& tab = *match->second;
            const auto profile = Text(tab, "profileId");
            const auto space = spaces.find(profile);
            if (space == spaces.end() || Text(tab, "windowId") != id || Field(tab, "peek") == true) continue;
            const auto pin = Text(Field(tab, "pin"), "as");
            const bool pinned = pin == "row" || pin == "tile";
            auto url = Text(tab, "url");
            if (pinned && (url.empty() || url == "about:blank")) url = Text(tab, "pinnedUrl");
            if (!WebPage(url)) continue;
            auto title = CleanTabName(Text(tab, "customTitle"));
            if (title.empty()) title = CleanTabName(Text(tab, "title"));
            auto& window = grouped[profile == active ? 0 : space->second];
            if (Text(Field(row, "activeTabIds"), profile) == key) window.selected = window.tabs.size();
            window.tabs.push_back({std::string(url), std::move(title), pinned});
            if (++count == kMaxTabs) break;
        }
        for (auto& [_, window] : grouped) out.push_back(std::move(window));
        if (count == kMaxTabs) break;
    }
    return true;
}

// Read one snapshot, including committed WAL changes. Only the three
// live tables and their ordering are needed, never settings or closed tabs.
bool Database(Job& job, const fs::path& path, std::string& error)
{
    ImportDatabase db(job.helpers.sqliteLibrary);
    if (!db.Open(path, error)) return false;
    Json data = Json::object();
    size_t remaining = kMaxFile;
    for (const std::string name : { "profiles", "windows", "tabs", "meta" }) {
        if (job.Cancelled()) return false;
        const bool meta = name == "meta";
        const auto sql = meta ? "SELECT key, body FROM meta WHERE key IN ('windowOrder', 'profileOrder')"
            : "SELECT key, body FROM " + name + " ORDER BY position, key";
        if (!meta) data[name] = Json::array();
        bool ok = true;
        if (!db.Query(sql, [&](void* statement) {
            if (!ok || job.Cancelled()) return;
            auto body = db.Text(statement, 1);
            if (body.size() >= remaining) { ok = false; return; }
            remaining -= body.size() + 1;
            auto row = Json::parse(body, nullptr, false);
            const auto key = db.Text(statement, 0);
            if (meta) {
                if (!row.is_array()) { ok = false; return; }
                data[key] = std::move(row);
            } else if (!row.is_object())
                ok = false;
            else if (!key.empty() && Text(row, "id") == key)
                data[name].push_back(std::move(row));
        }, error) || !ok) return false;
    }
    return !job.Cancelled() && Windows(data, job.out.windows);
}
}

bool ParseArdiaSession(std::string_view input, std::vector<Window>& windows)
{
    return Windows(Json::parse(input, nullptr, false), windows);
}

void ReadArdiaTabs(Job& job)
{
    if (job.Cancelled()) return;
    const auto database = job.source.folder / "session.db";
    const auto legacy = job.source.folder / "session.json";
    std::string error, input;
    std::error_code ec;
    const auto status = fs::symlink_status(database, ec);
    // A migration can leave a stale JSON file beside the database.
    if (status.type() == fs::file_type::not_found) {
        if (fs::is_regular_file(fs::symlink_status(legacy, ec)) && ReadWhole(legacy, input)
            && !job.Cancelled() && ParseArdiaSession(input, job.out.windows)) return;
    } else if (fs::is_regular_file(status) && fs::file_size(database, ec) <= kMaxFile && Database(job, database, error)) return;
    if (!job.Cancelled()) job.CouldNotRead("open tabs", error.empty() ? "unreadable session" : error);
}
}
