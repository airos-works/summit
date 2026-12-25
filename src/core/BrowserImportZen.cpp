#include "BrowserImportParts.h"
#include "TabOrganizer.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>

// ZenSessionManager saves one sidebar shared by the ordinary windows. The
// older sessionstore format carries a copy in each window. Read only the
// selected history entry of each tab, never closed tabs or form state.
namespace summit::importing {
namespace fs = std::filesystem;
namespace {
using Json = nlohmann::json;

const Json& Field(const Json& object, const char* key)
{
    static const Json none;
    const auto it = object.find(key);
    return it == object.end() ? none : *it;
}

std::string_view Text(const Json& object, const char* key)
{
    const auto& value = Field(object, key);
    return value.is_string() ? value.get_ref<const std::string&>() : std::string_view();
}

bool Flag(const Json& object, const char* key)
{
    const auto& value = Field(object, key);
    return value == true || value == "true" || value == 1;
}

bool Ordinary(const Json& data)
{
    return !Flag(data, "isPrivate") && !Flag(data, "isPopup") && !Flag(data, "isTaskbarTab")
        && !Flag(data, "isZenUnsynced") && !Flag(data, "isMiniWindow");
}

const Json* CurrentPage(const Json& tab, bool pinned)
{
    const auto& entries = Field(tab, "entries");
    if (entries.is_array() && !entries.empty()) {
        const auto& index = Field(tab, "index");
        const auto last = int64_t(entries.size());
        auto number = index.is_number_integer() ? std::clamp<int64_t>(index.get<int64_t>(), 1, last) : last;
        const auto& entry = entries[size_t(number - 1)];
        if (WebPage(Text(entry, "url"))) return &entry;
    }
    if (pinned) {
        const auto& saved = Field(Field(tab, "_zenPinnedInitialState"), "entry");
        if (WebPage(Text(saved, "url"))) return &saved;
    }
    return nullptr;
}

struct Item {
    const Json* tab;
    const Json* page;
    size_t space;
    bool essential, pinned, active;
    std::vector<const Json*> parents;
};

BookmarkNode Folder(std::string name)
{
    BookmarkNode node;
    node.title = std::move(name);
    node.folder = true;
    return node;
}

// Items arrive in sidebar order. Use indices for subfolders, since adding
// the next pin can move its siblings in the parent's vector.
struct Pins {
    std::vector<BookmarkNode> roots;
    std::map<const Json*, size_t> positions;
    std::optional<size_t> current;

    void Add(const Item& item, const std::vector<std::string>& names)
    {
        if (item.essential) {
            if (roots.empty()) roots.push_back(Folder("Essentials"));
        } else if (current != item.space) {
            current = item.space;
            positions.clear();
            std::string name = item.space < names.size() ? names[item.space] : "";
            if (name.empty()) name = "Space " + std::to_string(item.space + 1);
            roots.push_back(Folder(std::move(name)));
        }
        auto* parent = &roots.back();
        for (auto it = item.parents.rbegin(); it != item.parents.rend(); ++it) {
            const auto [pos, added] = positions.emplace(*it, parent->children.size());
            if (added) {
                auto name = CleanTabName(Text(**it, "name"));
                parent->children.push_back(Folder(name.empty() ? "Folder" : std::move(name)));
            }
            parent = &parent->children[pos->second];
        }
        // Open Tabs follows the current page. A bookmark should return to
        // the place the person pinned, even after navigating away from it.
        const auto& saved = Field(Field(*item.tab, "_zenPinnedInitialState"), "entry");
        const auto& page = WebPage(Text(saved, "url")) ? saved : *item.page;
        BookmarkNode bookmark;
        bookmark.url = Text(page, "url");
        bookmark.title = CleanTabName(Text(*item.tab, "zenStaticLabel"));
        if (bookmark.title.empty()) bookmark.title = CleanTabName(Text(page, "title"));
        if (bookmark.title.empty()) bookmark.title = bookmark.url;
        parent->children.push_back(std::move(bookmark));
    }
};

// Strings and pointers in the index refer to the immutable JSON tree.
struct Reader {
    std::map<std::string_view, size_t> spaces;
    std::vector<std::string> spaceNames;
    std::set<std::string_view> locked;
    std::map<std::string_view, const Json*> folders;
    std::map<std::string_view, size_t> synced;
    std::vector<Item> items;

    void Index(const Json& data)
    {
        if (const auto& list = Field(data, "spaces"); list.is_array()) {
            for (const auto& space : list) {
                const auto id = Text(space, "uuid");
                if (id.empty()) continue;
                if (Flag(space, "locked") || Flag(space, "isPrivate")) locked.insert(id);
                else if (spaces.emplace(id, spaces.size()).second) spaceNames.push_back(CleanTabName(Text(space, "name")));
            }
        }
        if (const auto& list = Field(data, "folders"); list.is_array()) {
            for (const auto& folder : list)
                if (const auto id = Text(folder, "id"); !id.empty()) folders.emplace(id, &folder);
        }
    }

    void Add(const Json& tab, size_t window, bool selected)
    {
        if (!tab.is_object() || Flag(tab, "isPrivate") || Flag(tab, "zenIsEmpty") || Flag(tab, "zenIsGlance")
            || !Text(tab, "zenLiveFolderItemId").empty()) return;
        auto workspace = Text(tab, "zenWorkspace");
        auto group = Text(tab, "groupId");
        std::vector<const Json*> parents;
        // Also check the parents. A tab in a folder can omit its workspace.
        for (size_t depth = 0; !group.empty(); ++depth) {
            const auto match = folders.find(group);
            if (match == folders.end()) break;
            const auto& folder = *match->second;
            const auto owner = Text(folder, "workspaceId");
            if (depth >= kMaxBookmarkDepth || Flag(folder, "isLiveFolder") || locked.contains(owner)) return;
            if (workspace.empty()) workspace = owner;
            if (!Flag(folder, "splitViewGroup")) parents.push_back(&folder);
            group = Text(folder, "parentId");
        }
        const bool essential = Flag(tab, "zenEssential");
        const bool pinned = essential || Flag(tab, "pinned");
        if (locked.contains(workspace) || (!locked.empty() && !spaces.contains(workspace) && !(essential && workspace.empty()))) return;
        const auto* page = CurrentPage(tab, pinned);
        if (!page) return;
        size_t space = spaces.empty() ? window : 0;
        if (const auto pos = spaces.find(workspace); pos != spaces.end()) space = pos->second;
        Item item { &tab, page, essential ? 0 : space, essential, pinned, selected || Flag(tab, "_zenIsActiveTab"), std::move(parents) };
        // Synced tabs can occur once per window. Keep their original order
        // but prefer the visible copy. Two separate tabs may share a URL.
        auto id = Text(tab, "zenSyncId");
        if (id.empty()) id = Text(tab, "zenPinnedId");
        if (!id.empty()) {
            if (const auto seen = synced.find(id); seen != synced.end()) {
                if (item.active) items[seen->second] = std::move(item);
                return;
            }
        }
        // Pins after the limit for opening tabs can still be bookmarked.
        if (items.size() >= kMaxTabs + (pinned ? kMaxBookmarks : 0)) return;
        if (!id.empty()) synced.emplace(id, items.size());
        items.push_back(std::move(item));
    }

    ZenSidebar Finish()
    {
        // Essentials once, then pins and regular tabs in each space.
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            if (a.space != b.space) return a.space < b.space;
            if (a.essential != b.essential) return a.essential;
            return a.pinned > b.pinned;
        });
        ZenSidebar result;
        Pins pins;
        result.skippedLocked = !locked.empty();
        size_t last = 0, added = 0, bookmarked = 0;
        bool selected = false;
        for (const auto& item : items) {
            if (item.pinned && bookmarked < kMaxBookmarks) {
                pins.Add(item, spaceNames);
                ++bookmarked;
            }
            if (added >= kMaxTabs) continue;
            if (result.windows.empty() || last != item.space) {
                result.windows.emplace_back();
                last = item.space;
                selected = false;
            }
            auto& window = result.windows.back();
            if (item.active || (!selected && !item.pinned)) {
                window.selected = window.tabs.size();
                selected = true;
            }
            auto title = CleanTabName(Text(*item.tab, "zenStaticLabel"));
            if (title.empty()) title = CleanTabName(Text(*item.page, "title"));
            window.tabs.push_back({std::string(Text(*item.page, "url")), std::move(title), item.pinned});
            ++added;
        }
        result.bookmarks = std::move(pins.roots);
        return result;
    }
};

bool DatedBackup(const fs::path& path)
{
    // zen-sessions-YYYY-MM-DD[-HH].jsonlz4, in local time.
    const auto name = path.filename().u8string();
    constexpr std::u8string_view prefix = u8"zen-sessions-", suffix = u8".jsonlz4";
    if (!name.starts_with(prefix) || !name.ends_with(suffix)) return false;
    const auto date = std::u8string_view(name).substr(prefix.size(), name.size() - prefix.size() - suffix.size());
    if (date.size() != 10 && date.size() != 13) return false;
    for (size_t i = 0; i < date.size(); ++i) {
        if (i == 4 || i == 7 || i == 10) {
            if (date[i] != '-') return false;
        } else if (date[i] < '0' || date[i] > '9') return false;
    }
    return true;
}
}

std::optional<ZenSidebar> ParseZenSidebar(std::string_view json)
{
    const auto root = Json::parse(json, nullptr, false);
    if (!root.is_object()) return std::nullopt;
    const auto& windows = Field(root, "windows");
    if (!windows.is_array() && !Field(root, "tabs").is_array()) return std::nullopt;
    if (!Ordinary(root)) return ZenSidebar {};
    Reader reader;
    reader.Index(root);
    if (windows.is_array())
        for (const auto& window : windows)
            if (Ordinary(window)) reader.Index(window);

    auto collect = [&](const Json& window, size_t index) {
        if (!Ordinary(window)) return;
        const auto& tabs = Field(window, "tabs");
        if (!tabs.is_array()) return;
        const auto& selected = Field(window, "selected");
        for (size_t i = 0; i < tabs.size(); ++i)
            reader.Add(tabs[i], index, selected == i + 1);
    };
    if (windows.is_array()) {
        for (size_t i = 0; i < windows.size(); ++i) collect(windows[i], i);
    } else collect(root, 0);
    return reader.Finish();
}

std::vector<fs::path> ZenSessions(const fs::path& profile)
{
    std::vector<fs::path> paths;
    std::error_code error;
    const auto regular = [&](const fs::path& path) { return fs::is_regular_file(fs::symlink_status(path, error)); };
    if (const auto file = profile / "zen-sessions.jsonlz4"; regular(file)) paths.push_back(file);
    const auto backup = profile / "zen-sessions-backup";
    if (!fs::is_directory(fs::symlink_status(backup, error))) return paths;
    if (const auto file = backup / "clean.jsonlz4"; regular(file)) paths.push_back(file);
    std::set<fs::path> dated;
    for (fs::directory_iterator it(backup, error), end; !error && it != end; it.increment(error)) {
        const auto& file = it->path();
        if (DatedBackup(file) && regular(file)) {
            dated.insert(file);
            if (dated.size() > 16) dated.erase(dated.begin());
        }
    }
    paths.insert(paths.end(), dated.rbegin(), dated.rend());
    return paths;
}

std::optional<ZenSidebar> ReadZenSidebar(const Source& source, const std::function<bool()>& cancelled)
{
    auto paths = ZenSessions(source.folder);
    const auto legacy = FirefoxSessions(source.folder);
    paths.insert(paths.end(), legacy.begin(), legacy.end());
    for (const auto& file : paths) {
        if (cancelled && cancelled()) break;
        std::string data;
        if (!ReadWhole(file, data)) continue;
        auto json = OpenMozLz4(data);
        if (!json) continue;
        if (auto sidebar = ParseZenSidebar(*json)) {
            // A readable empty session is authoritative. Do not resurrect
            // closed tabs from an older backup.
            sidebar->recovered = file != paths.front() || file.parent_path().filename() == "zen-sessions-backup";
            return sidebar;
        }
    }
    return std::nullopt;
}
}
