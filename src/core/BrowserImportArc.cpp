#include "BrowserImportParts.h"
#include "BookmarkIO.h"
#include "ImportDatabase.h"
#include "SidebarImport.h"
#include "TabOrganizer.h"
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
constexpr int kMaxDepth = 8, kMaxNesting = 64;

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

// The nearest of the colours that spaces have, from red, green and blue
// between 0 and 1 (a little outside, for colours of wide screens).
std::string ColorName(const Json& color)
{
    double part[3];
    size_t n = 0;
    for (const auto* name : { "red", "green", "blue" }) {
        const auto& value = Part(color, name);
        if (!value.is_number()) return {};
        part[n++] = std::clamp(value.get<double>(), 0.0, 1.0);
    }
    const auto [r, g, b] = part;
    const double most = std::max({ r, g, b }), range = most - std::min({ r, g, b });
    if (range < 0.12 * std::max(most, 0.25)) return "grey";
    double hue = most == r ? (g - b) / range : most == g ? 2 + (b - r) / range : 4 + (r - g) / range;
    hue = hue < 0 ? hue * 60 + 360 : hue * 60;
    static constexpr std::pair<double, const char*> ends[] = { { 15, "red" }, { 42, "orange" }, { 70, "yellow" }, { 160, "green" },
        { 200, "cyan" }, { 255, "blue" }, { 290, "purple" }, { 340, "pink" }, { 361, "red" } };
    for (const auto& [end, name] : ends) if (hue < end) return name;
    return {};
}
// An emoji: as text, or in older files as the number of one character.
std::string Emoji(const Json& icon)
{
    auto text = Text(icon, "emoji_v2");
    if (text.empty()) text = Text(icon, "emoji");
    if (const auto& number = Part(icon, "emoji"); text.empty() && number.is_number_unsigned()) {
        const auto c = number.get<uint64_t>();
        if (c >= 0x10000 && c <= 0x10FFFF)
            text = { char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 63)), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63)) };
        else if (c >= 0x2000 && c < 0xD800) text = { char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 63)), char(0x80 | (c & 63)) };
    }
    return text.size() <= kMaxSpaceIcon ? text : std::string(); // cut, it would be another one
}

// A gradient or one colour, with its strength and grain.
std::optional<SpaceTheme> Theme(const Json& background)
{
    const Json* look = &Part(Part(background, "single"), "_0");
    if (!look->is_object()) {
        // One for light and one for dark windows: Summit makes its own dark one.
        look = &Part(Part(Part(background, "appearanceBased"), "_0"), "light");
        if (const auto& inner = Part(*look, "_0"); inner.is_object()) look = &inner;
    }
    const auto& kind = Part(Part(Part(*look, "style"), "color"), "_0");
    const auto& gradient = Part(Part(kind, "blendedGradient"), "_0");
    const auto& single = Part(Part(kind, "blendedSingleColor"), "_0");
    SpaceTheme theme;
    const auto add = [&](const Json& color) {
        uint32_t value = 0;
        for (const auto* name : { "red", "green", "blue" }) {
            const auto& part = Part(color, name);
            if (!part.is_number()) return;
            value = value << 8 | uint32_t(std::clamp(part.get<double>(), 0.0, 1.0) * 255 + 0.5);
        }
        if (theme.colors.size() < kMaxThemeColors) theme.colors.push_back(value);
    };
    if (const auto& colors = Part(gradient, "baseColors"); colors.is_array()) for (const auto& color : colors) add(color);
    if (theme.colors.empty()) add(Part(single, "color"));
    if (theme.colors.empty()) return std::nullopt;
    const auto& modifiers = Part(gradient.is_object() ? gradient : single, "modifiers");
    const auto percent = [&](const char* name, int& into) {
        if (const auto& value = Part(modifiers, name); value.is_number()) into = int(std::clamp(value.get<double>(), 0.0, 1.0) * 100 + 0.5);
    };
    percent("intensityFactor", theme.strength);
    percent("noiseFactor", theme.grain);
    return CleanTheme(std::move(theme));
}

struct Reader {
    std::map<std::string, const Json*> items;
    std::map<std::string, std::vector<std::string>> inside; // by parentID, in the file's order
    std::set<std::string> used;
    size_t deep = 0;

    std::vector<std::string> Children(const std::string& id) const
    {
        std::vector<std::string> ids;
        std::set<std::string> known;
        if (const auto item = items.find(id); item != items.end())
            if (const auto& list = Part(*item->second, "childrenIds"); list.is_array())
                for (const auto& child : list) if (child.is_string() && known.insert(child.get<std::string>()).second) ids.push_back(child.get<std::string>());
        if (const auto own = inside.find(id); own != inside.end())
            for (const auto& child : own->second) if (known.insert(child).second) ids.push_back(child);
        return ids;
    }

    void Add(const std::string& parent, std::vector<SidebarNode>& into, size_t& left, int depth = 0)
    {
        for (const auto& id : Children(parent)) {
            const auto found = items.find(id);
            if (found == items.end() || !used.insert(id).second) continue;
            const auto& item = *found->second;
            const auto& data = Part(item, "data");
            SidebarNode node;
            node.id = id;
            node.title = CleanTabName(Text(item, "title"));
            if (const auto& tab = Part(data, "tab"); tab.is_object()) {
                node.url = Text(tab, "savedURL");
                node.pageTitle = CleanTabName(Text(tab, "savedTitle"));
                if (node.url.empty()) { ++left; continue; }
            } else if (data.is_object() && data.contains("list") && depth < kMaxDepth) {
                node.folder = true;
                if (node.title.empty()) node.title = "Folder";
                Add(id, node.children, left, depth + 1);
            } else if (!Children(id).empty() && depth < kMaxNesting) {
                // Pages side by side, or a folder in too many others.
                if (data.is_object() && data.contains("list")) ++deep;
                Add(id, into, left, depth + 1);
                continue;
            } else {
                ++left; // a note or an easel
                continue;
            }
            into.push_back(std::move(node));
        }
    }
};

std::vector<BookmarkNode> Bookmarks(const std::vector<SidebarNode>& nodes)
{
    std::vector<BookmarkNode> list;
    for (const auto& node : nodes) {
        BookmarkNode made;
        made.folder = node.folder;
        made.url = node.url;
        made.title = node.title.empty() ? node.pageTitle : node.title;
        made.children = Bookmarks(node.children);
        list.push_back(std::move(made));
    }
    return list;
}
void Tabs(const std::vector<SidebarNode>& nodes, bool pinned, Window& window)
{
    for (const auto& node : nodes) {
        if (node.folder) Tabs(node.children, pinned, window);
        else if (WebPage(node.url) && window.tabs.size() < kMaxTabs)
            window.tabs.push_back({ node.url, node.title.empty() ? node.pageTitle : node.title, pinned });
    }
}
}

std::optional<Sidebar> ParseSidebar(std::string_view text)
{
    const auto file = Json::parse(text, nullptr, false);
    const auto& containers = Part(Part(file, "sidebar"), "containers");
    if (!containers.is_array()) return std::nullopt;
    for (const auto& container : containers) {
        const auto &items = Part(container, "items"), &spaces = Part(container, "spaces");
        if (!items.is_array() || !spaces.is_array()) continue;
        Reader reader;
        size_t over = 0;
        for (const auto& item : items) {
            const auto id = Text(item, "id");
            if (id.empty()) continue;
            if (reader.items.size() >= kMaxItems) { ++over; continue; }
            if (!reader.items.emplace(id, &item).second) continue;
            if (const auto parent = Text(item, "parentID"); !parent.empty()) reader.inside[parent].push_back(id);
        }
        Sidebar found;
        if (const auto& top = Part(container, "topAppsContainerIDs"); top.is_array())
            for (size_t i = 0; i + 1 < top.size(); ++i) {
                if (!top[i].is_object() || !top[i + 1].is_string()) continue;
                const auto profile = ProfileFolder(top[i]);
                if (profile.empty()) continue;
                auto& favorites = found.favorites[profile];
                reader.Add(top[i + 1].get<std::string>(), favorites.pages, favorites.left);
            }
        size_t number = 0;
        std::set<std::string> known;
        for (const auto& space : spaces) {
            if (!space.is_object()) continue;
            ++number;
            SidebarSpace made;
            made.id = Text(space, "id");
            if (made.id.empty() || !known.insert(made.id).second) made.id = "number " + std::to_string(number);
            made.name = CleanTabName(Text(space, "title"));
            if (made.name.empty()) made.name = "Space " + std::to_string(number);
            const auto& info = Part(space, "customInfo");
            made.icon = Emoji(Part(info, "iconType"));
            made.color = ColorName(Part(Part(Part(info, "windowTheme"), "primaryColorPalette"), "midTone"));
            made.theme = Theme(Part(Part(info, "windowTheme"), "background"));
            made.profile = ProfileFolder(Part(space, "profile"));
            if (made.profile.empty()) made.profile = "Default";
            // The older list names the kinds as text.
            const bool newer = Part(space, "newContainerIDs").is_array();
            const auto& ids = Part(space, newer ? "newContainerIDs" : "containerIDs");
            for (size_t i = 0; ids.is_array() && i + 1 < ids.size(); ++i) {
                if (!ids[i + 1].is_string()) continue;
                const auto is = [&](const char* kind) { return ids[i].is_object() ? ids[i].contains(kind) : ids[i] == kind; };
                if (is("pinned")) reader.Add(ids[i + 1].get<std::string>(), made.pinned, made.left);
                else if (is("unpinned")) reader.Add(ids[i + 1].get<std::string>(), made.open, made.left);
            }
            found.spaces.push_back(std::move(made));
        }
        found.over = over;
        found.deep = reader.deep;
        return found;
    }
    return std::nullopt;
}

// "# space", "## folder" and "### folder in it", and lines "- address".
// What is under "## Favorites" are a space's favorites, its pinned tabs
// outside folders and its open tabs.
std::optional<Sidebar> ParseSidebarList(std::string_view text, std::string* error)
{
    const auto refuse = [&](std::string why) {
        if (error) *error = std::move(why);
        return std::nullopt;
    };
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    if (!IsUTF8(text)) return refuse("This is no list of links that Arc exported.");
    Sidebar found;
    found.list = true;
    size_t number = 0, entries = 0;
    // The names of the headings around a line; a folder is found by them again.
    std::vector<std::string> path;
    const auto into = [&]() -> std::vector<SidebarNode>& {
        auto* list = &found.spaces.back().pinned;
        for (size_t i = 1; i < path.size(); ++i) list = &list->back().children;
        return *list;
    };
    const auto id = [&](const std::string& last) {
        std::string made = "list\n" + found.spaces.back().id;
        for (size_t i = 1; i < path.size(); ++i) made += "\n" + path[i];
        return made + "\n" + last;
    };
    std::set<std::string> known;
    bool loose = true;
    for (size_t start = 0; start < text.size();) {
        const auto end = std::min(text.find('\n', start), text.size());
        auto line = text.substr(start, end - start);
        start = end + 1;
        ++number;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        if (line.empty()) continue;
        const auto level = std::min(line.find_first_not_of('#'), line.size());
        if (found.spaces.empty() && level != 1) return refuse("This is no list of links that Arc exported.");
        if (level && level < line.size() && line[level] == ' ') {
            if (++entries > kMaxItems) { ++found.over; continue; }
            auto name = CleanTabName(std::string(line.substr(level + 1)));
            if (level == 1) {
                SidebarSpace space;
                space.name = name.empty() ? "Space " + std::to_string(found.spaces.size() + 1) : name;
                space.id = "list\n" + space.name;
                while (!known.insert(space.id).second) space.id += "\n";
                space.profile = "Default";
                found.spaces.push_back(std::move(space));
                path = { found.spaces.back().id };
                loose = true;
                continue;
            }
            loose = level == 2 && name == "Favorites" && found.spaces.back().pinned.empty();
            path.resize(std::min(path.size(), level - 1));
            if (loose) continue;
            if (path.size() > size_t(kMaxDepth)) { ++found.deep; continue; }
            SidebarNode folder;
            folder.folder = true;
            folder.title = name.empty() ? "Folder" : name;
            folder.id = id(folder.title) + "\n";
            while (!known.insert(folder.id).second) folder.id += "\n";
            into().push_back(folder);
            path.push_back(folder.id);
        } else if (line.starts_with("- ") || line == "-") {
            if (++entries > kMaxItems) { ++found.over; continue; }
            SidebarNode page;
            page.url = std::string(line.substr(std::min<size_t>(2, line.size())));
            page.id = id(page.url);
            if (page.url.empty() || !known.insert(page.id).second) continue;
            into().push_back(std::move(page));
        } else
            return refuse("Line " + std::to_string(number) + " of this file is neither a heading nor a link. It may be damaged, or no list that Arc exported.");
    }
    if (found.spaces.empty()) return refuse("This file is empty.");
    if (std::all_of(found.spaces.begin(), found.spaces.end(), [](const auto& space) { return space.pinned.empty(); })) return refuse("There are no links in this file.");
    return found;
}

std::optional<Sidebar> ReadSidebarFile(const std::filesystem::path& file, std::string* error)
{
    const auto refuse = [&](const char* why) {
        if (error) *error = why;
        return std::nullopt;
    };
    std::string text;
    std::error_code failed;
    if (file.empty() || (std::filesystem::file_size(file, failed) > kMaxSidebarFile && !failed)) return refuse("This file is too large to be Arc’s.");
    if (failed || !ReadWhole(file, text)) return refuse("The file could not be read.");
    const auto first = text.find_first_not_of(" \t\r\n\xef\xbb\xbf");
    if (first == text.npos || text[first] != '{') return ParseSidebarList(text, error);
    auto read = ParseSidebar(text);
    return read ? std::move(read) : refuse("This file is damaged, or not Arc’s.");
}

std::optional<ArcSidebar> ReadArcSidebar(const Source& source)
{
    const auto sidebar = ReadSidebarFile(source.sidebar);
    if (!sidebar) return std::nullopt;
    const auto profile = PathText(source.folder.filename());
    ArcSidebar found;
    const auto folder = [&](const std::string& title, const std::vector<SidebarNode>& nodes) {
        if (nodes.empty()) return;
        BookmarkNode made;
        made.folder = true;
        made.title = title;
        made.children = Bookmarks(nodes);
        found.bookmarks.push_back(std::move(made));
    };
    Window first;
    if (const auto favorites = sidebar->favorites.find(profile); favorites != sidebar->favorites.end()) {
        Tabs(favorites->second.pages, true, first);
        folder("Favorites", favorites->second.pages);
        found.left += favorites->second.left;
    }
    for (const auto& space : sidebar->spaces) {
        if (space.profile != profile) continue;
        folder(space.name, space.pinned);
        found.left += space.left;
        Window window;
        std::swap(window, first); // the favorites, once
        window.selected = window.tabs.size();
        Tabs(space.open, false, window);
        if (window.selected >= window.tabs.size()) window.selected = 0;
        if (std::any_of(window.tabs.begin(), window.tabs.end(), [](const Tab& tab) { return !tab.pinned; })) found.windows.push_back(std::move(window));
        else std::swap(window, first);
    }
    if (!first.tabs.empty()) found.windows.push_back(std::move(first));
    return found;
}

bool ReadBookmarks(const Source& source, const BookmarkImportOptions& options, ImportedBookmarks& imported, std::string& error,
    std::vector<std::string>& notes)
{
    error.clear();
    imported = {};
    if (source.family == Family::Ardia) {
        imported.source = source.browser;
        std::error_code ec;
        std::string data;
        if (std::filesystem::is_regular_file(std::filesystem::symlink_status(source.bookmarks, ec)) && ReadWhole(source.bookmarks, data)
            && ParseArdiaBookmarks(data, imported.bookmarks)) return true;
        error = "Ardia's bookmark cache could not be read.";
        return false;
    }
    const bool read = source.bookmarks.empty() || ReadImport(source.bookmarks, options, imported, error);
    imported.source = source.browser;
    if (source.zen && (source.kinds & OpenTabs)) {
        auto sidebar = ReadZenSidebar(source);
        if (!sidebar) {
            const char* message = "Zen's pinned tabs could not be read. Close it and import again.";
            if (source.bookmarks.empty()) {
                error = message;
                return false;
            }
            notes.push_back(message);
            return read;
        }
        if (sidebar->recovered) notes.push_back("Zen's pinned tabs came from a backup. Some changes may be missing.");
        if (sidebar->skippedLocked) notes.push_back("Locked Zen spaces were left out of the pinned tabs.");
        if (!read) {
            if (sidebar->bookmarks.empty()) return false;
            notes.push_back("Zen's other bookmarks and history could not be read. " + error);
            imported = {};
            imported.source = source.browser;
            error.clear();
        }
        for (auto& folder : sidebar->bookmarks) imported.bookmarks.children.push_back(std::move(folder));
        return true;
    }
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
        notes.push_back(Count(sidebar->left, "item", "items") + " in " + source.browser + "’s sidebar " + (sidebar->left == 1 ? "isn’t a web page" : "aren’t web pages")
            + " (a note or an easel, for example) and " + (sidebar->left == 1 ? "was" : "were") + " left out.");
    return true;
}
}
