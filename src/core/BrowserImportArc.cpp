#include "BrowserImportParts.h"
#include "BookmarkIO.h"
#include "ImportDatabase.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>

// Arc keeps its favorites, the pinned tabs and folders of its spaces and their
// open tabs in one file beside the profiles, StorableSidebar.json (#827). The
// lists in it name what they hold in turn: a kind or a profile, then an id.
namespace summit::importing {
namespace {
using Json = nlohmann::json;
constexpr size_t kMaxItems = 20000;
constexpr int kMaxDepth = 8;

std::string Text(const Json& object, const char* name)
{
    if (!object.is_object()) return {};
    const auto it = object.find(name);
    return it != object.end() && it->is_string() && IsUTF8(it->get_ref<const std::string&>()) ? it->get<std::string>() : std::string();
}
const Json& Part(const Json& object, const char* name)
{
    static const Json none;
    if (!object.is_object()) return none;
    const auto it = object.find(name);
    return it == object.end() ? none : *it;
}
// {"default": true} or {"custom": {"_0": {"directoryBasename": "Profile 1"}}}.
std::string ProfileFolder(const Json& profile)
{
    if (const auto& custom = Part(profile, "custom"); custom.is_object()) return Text(Part(custom, "_0"), "directoryBasename");
    return Part(profile, "default").is_boolean() ? "Default" : "";
}

struct Reader {
    std::map<std::string, const Json*> items;
    std::map<std::string, std::vector<std::string>> inside; // by parentID, in the file's order
    std::set<std::string> used;
    size_t left = 0;

    std::vector<std::string> Children(const std::string& id) const
    {
        std::vector<std::string> ids;
        if (const auto item = items.find(id); item != items.end())
            if (const auto& list = Part(*item->second, "childrenIds"); list.is_array())
                for (const auto& child : list) if (child.is_string()) ids.push_back(child.get<std::string>());
        if (const auto own = inside.find(id); own != inside.end())
            for (const auto& child : own->second) if (std::find(ids.begin(), ids.end(), child) == ids.end()) ids.push_back(child);
        return ids;
    }

    void Add(const std::string& parent, BookmarkNode& folder, int depth)
    {
        for (const auto& id : Children(parent)) {
            const auto found = items.find(id);
            if (found == items.end() || !used.insert(id).second) continue;
            const auto& item = *found->second;
            const auto& data = Part(item, "data");
            const auto name = Text(item, "title");
            BookmarkNode node;
            if (const auto& tab = Part(data, "tab"); tab.is_object()) {
                node.url = Text(tab, "savedURL");
                node.title = name.empty() ? Text(tab, "savedTitle") : name;
                if (node.url.empty()) { ++left; continue; }
            } else if (data.is_object() && data.contains("list") && depth < kMaxDepth) {
                node.folder = true;
                node.title = name.empty() ? "Folder" : name;
                Add(id, node, depth + 1);
            } else if (const auto children = Children(id); !children.empty() && depth < kMaxDepth) {
                Add(id, folder, depth + 1); // pages side by side
                continue;
            } else {
                ++left; // a note or an easel
                continue;
            }
            folder.children.push_back(std::move(node));
        }
    }
};

void Tabs(const BookmarkNode& folder, bool pinned, Window& window)
{
    for (const auto& node : folder.children) {
        if (node.folder) Tabs(node, pinned, window);
        else if (WebPage(node.url) && window.tabs.size() < kMaxTabs) window.tabs.push_back({ node.url, node.title, pinned });
    }
}
}

std::optional<ArcSidebar> ReadArcSidebar(const Source& source)
{
    std::string text;
    if (source.sidebar.empty() || !ReadWhole(source.sidebar, text)) return std::nullopt;
    const auto file = Json::parse(text, nullptr, false);
    const auto& containers = Part(Part(file, "sidebar"), "containers");
    if (!containers.is_array()) return std::nullopt;
    const auto profile = PathText(source.folder.filename());
    for (const auto& container : containers) {
        const auto &items = Part(container, "items"), &spaces = Part(container, "spaces");
        if (!items.is_array() || !spaces.is_array()) continue;
        Reader reader;
        for (const auto& item : items) {
            const auto id = Text(item, "id");
            if (id.empty() || reader.items.size() >= kMaxItems || !reader.items.emplace(id, &item).second) continue;
            if (const auto parent = Text(item, "parentID"); !parent.empty()) reader.inside[parent].push_back(id);
        }
        ArcSidebar found;
        BookmarkNode favorites;
        favorites.folder = true;
        favorites.title = "Favorites";
        if (const auto& top = Part(container, "topAppsContainerIDs"); top.is_array())
            for (size_t i = 0; i + 1 < top.size(); ++i)
                if (top[i].is_object() && top[i + 1].is_string() && ProfileFolder(top[i]) == profile) reader.Add(top[i + 1].get<std::string>(), favorites, 0);
        Window first;
        Tabs(favorites, true, first);
        if (!favorites.children.empty()) found.bookmarks.push_back(std::move(favorites));
        size_t number = 0;
        for (const auto& space : spaces) {
            if (!space.is_object()) continue;
            ++number;
            if (const auto owner = ProfileFolder(Part(space, "profile")); (owner.empty() ? "Default" : owner) != profile) continue;
            BookmarkNode pinned, open;
            pinned.folder = open.folder = true;
            pinned.title = Text(space, "title");
            if (pinned.title.empty()) pinned.title = "Space " + std::to_string(number);
            // The older list names the kinds as text.
            const bool newer = Part(space, "newContainerIDs").is_array();
            const auto& ids = Part(space, newer ? "newContainerIDs" : "containerIDs");
            for (size_t i = 0; ids.is_array() && i + 1 < ids.size(); ++i) {
                if (!ids[i + 1].is_string()) continue;
                const auto is = [&](const char* kind) { return ids[i].is_object() ? ids[i].contains(kind) : ids[i] == kind; };
                if (is("pinned")) reader.Add(ids[i + 1].get<std::string>(), pinned, 0);
                else if (is("unpinned")) reader.Add(ids[i + 1].get<std::string>(), open, 0);
            }
            if (!pinned.children.empty()) found.bookmarks.push_back(std::move(pinned));
            Window window;
            std::swap(window, first); // the favorites, once
            window.selected = window.tabs.size();
            Tabs(open, false, window);
            if (window.selected >= window.tabs.size()) window.selected = 0;
            if (std::any_of(window.tabs.begin(), window.tabs.end(), [](const Tab& tab) { return !tab.pinned; })) found.windows.push_back(std::move(window));
            else std::swap(window, first);
        }
        if (!first.tabs.empty()) found.windows.push_back(std::move(first));
        found.left = reader.left;
        return found;
    }
    return std::nullopt;
}

bool ReadBookmarks(const Source& source, const BookmarkImportOptions& options, ImportedBookmarks& imported, std::string& error,
    std::vector<std::string>& notes)
{
    error.clear();
    imported = {};
    const bool read = source.bookmarks.empty() || ReadImport(source.bookmarks, options, imported, error);
    imported.source = source.browser;
    if (source.sidebar.empty()) return read;
    auto sidebar = ReadArcSidebar(source);
    if (!sidebar) {
        notes.push_back("The pinned tabs of " + source.browser + " could not be read. Close it and import again.");
        return read;
    }
    if (!read) notes.push_back(source.browser + "’s history could not be read: " + error);
    error.clear();
    for (auto& folder : sidebar->bookmarks) imported.bookmarks.children.push_back(std::move(folder));
    if (sidebar->left)
        notes.push_back(Count(sidebar->left, "thing", "things") + " in " + source.browser + "’s sidebar " + (sidebar->left == 1 ? "is" : "are")
            + " no web page (a note or an easel, for example) and stayed there.");
    return true;
}
}
