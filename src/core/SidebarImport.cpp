#include "SidebarImport.h"
#include "Address.h"
#include "BrowserImportParts.h"
#include "Profile.h"
#include "SyncVault.h"
#include <algorithm>

namespace summit::importing {
namespace {
// The same on every device and in every import, so nothing comes twice.
std::string OwnID(const char* kind, const std::string& id)
{
    return sync::Hash(std::string("arc ") + kind + "\n" + id).substr(0, 32);
}

// Without a user name and a password, as a pin's (Pins.cpp).
std::string TabAddress(const std::string& url)
{
    const auto page = url.size() <= 32768 ? WebActionURL(WithoutUserInfo(url)) : std::string();
    return WebPage(page) ? page : std::string();
}

struct Storing {
    Profile& profile;
    StoredSidebar& done;
    size_t left = 0, full = 0, there = 0;
    std::vector<SpaceEntry> spaces {};
    std::optional<ManyPins> pins {};
    bool list = false;
    OpenAddresses had {}; // the pins from before, for a list

    void Add(const std::vector<SidebarNode>& nodes, const std::string& space, const std::string& parent)
    {
        for (const auto& node : nodes) {
            const auto url = node.folder ? std::string() : TabAddress(node.url);
            if (!node.folder && url.empty()) { ++left; continue; }
            const auto id = OwnID("pin", node.id);
            auto pin = profile.pins.find(id);
            if (pin == profile.pins.end()) {
                Pin made;
                made.folder = node.folder;
                made.url = url;
                made.title = node.title;
                made.pageTitle = node.pageTitle;
                made.space = space;
                made.parent = parent;
                if (!node.folder && space == kFavorites && Favorite(url)) { ++there; continue; }
                // Both of Arc's files have it, under another id.
                if (!node.folder && list && had.contains({ space, url })) { ++there; continue; }
                if (!pins->Add(id, std::move(made))) {
                    ++full;
                    Add(node.children, space, parent);
                    continue;
                }
                pin = profile.pins.find(id);
                done.pins.insert(*pin);
            } else ++there;
            // Where the user moved the folder to, when it was there already.
            if (node.folder) {
                const bool folder = pin->second.folder;
                Add(node.children, folder ? pin->second.space : space, folder ? id : parent);
            }
        }
    }
    bool Favorite(const std::string& url) const
    {
        return std::any_of(profile.pins.begin(), profile.pins.end(),
            [&](const auto& pin) { return !pin.second.folder && pin.second.space == kFavorites && pin.second.url == url; });
    }
    void Open(const std::vector<SidebarNode>& nodes, const std::string& space, OpenAddresses& open)
    {
        for (const auto& node : nodes) {
            if (node.folder) Open(node.children, space, open);
            else if (const auto url = TabAddress(node.url); url.empty()) ++left;
            else if (open.contains({ space, url })) ++there;
            else if (done.tabs.size() >= room) ++unopened;
            else {
                open.emplace(space, url);
                done.tabs.push_back({ url, node.title.empty() ? node.pageTitle : node.title, space });
            }
        }
    }
    size_t unopened = 0, room = kMaxSidebarTabs;
};

// Which of the user's spaces one of Arc's goes into: the one that an earlier
// import made of it, or that has its name. Only spaces that were there: two of
// Arc's can have one name.
struct Places {
    const SpaceMap& spaces;
    std::map<std::string, std::string> named {};
    explicit Places(const SpaceMap& mine) : spaces(mine)
    {
        for (const auto& entry : OrderedSpaces(mine, {})) named.emplace(entry.space.name, entry.id);
    }
    std::string Of(const SidebarSpace& space)
    {
        if (const auto id = OwnID("space", space.id); spaces.contains(id)) return id;
        const auto same = named.find(space.name);
        if (same == named.end()) return {};
        const auto id = same->second;
        named.erase(same);
        return id;
    }
};
// The space that is there unsaved is a real one from now on: the tabs that
// are open stay in it.
void MakeHome(SpaceMap& spaces, const Sidebar& sidebar)
{
    if (!spaces.empty() || sidebar.spaces.empty()) return;
    Space home;
    home.name = kDefaultSpaceName;
    spaces[kDefaultSpaceID] = home;
}

std::string Listed(const std::vector<std::string>& parts)
{
    std::string text;
    for (size_t i = 0; i < parts.size(); ++i) text += (i ? i + 1 == parts.size() ? " and " : ", " : "") + parts[i];
    return text;
}
void CountIn(const std::vector<SidebarNode>& nodes, size_t& pages, size_t& folders, size_t& left)
{
    for (const auto& node : nodes)
        if (node.folder) {
            ++folders;
            CountIn(node.children, pages, folders, left);
        } else if (!TabAddress(node.url).empty()) ++pages;
        else ++left;
}
std::string LeftText(size_t left)
{
    return CountText(left, "item isn’t a web page", "items aren’t web pages") + " (a note or an easel, for example) and ";
}
// "Home was added to your space of this name."
std::string MergedText(const std::vector<std::string>& names)
{
    if (names.size() == 1) return names[0] + " was added to your space of this name.";
    return (names.size() > 4 ? std::to_string(names.size()) + " spaces" : Listed(names)) + " were added to your spaces of these names.";
}
}

SidebarContents ListSidebar(const Sidebar& sidebar, const SpaceMap& mine)
{
    SidebarContents contents;
    std::map<std::string, SidebarContents::Part> parts;
    for (const auto& [profile, favorites] : sidebar.favorites) {
        size_t folders = 0;
        CountIn(favorites.pages, parts[profile].favorites, folders, contents.left);
        contents.left += favorites.left;
    }
    auto spaces = mine;
    MakeHome(spaces, sidebar);
    Places places(spaces);
    for (const auto& space : sidebar.spaces) {
        SidebarContents::Space made { space.name, space.icon, 0, 0, 0, !places.Of(space).empty() };
        size_t none = 0;
        CountIn(space.pinned, made.pinned, made.folders, contents.left);
        CountIn(space.open, made.open, none, contents.left);
        contents.left += space.left;
        parts[space.profile].spaces.push_back(std::move(made));
    }
    size_t none = 0;
    CountIn(sidebar.loose, contents.loose, none, contents.left);
    for (auto& [profile, part] : parts) {
        part.profile = profile;
        if (part.favorites || !part.spaces.empty()) contents.parts.push_back(std::move(part));
    }
    return contents;
}

size_t SidebarContents::Favorites() const
{
    size_t count = 0;
    for (const auto& part : parts) count += part.favorites;
    return count;
}
size_t SidebarContents::Spaces() const
{
    size_t count = 0;
    for (const auto& part : parts) count += part.spaces.size();
    return count;
}
static size_t Sum(const std::vector<SidebarContents::Part>& parts, size_t SidebarContents::Space::* what)
{
    size_t count = 0;
    for (const auto& part : parts) for (const auto& space : part.spaces) count += space.*what;
    return count;
}
size_t SidebarContents::Pinned() const { return Sum(parts, &Space::pinned); }
size_t SidebarContents::Folders() const { return Sum(parts, &Space::folders); }
size_t SidebarContents::Open() const { return Sum(parts, &Space::open) + loose; }
std::string SidebarContents::SpacesText() const
{
    std::vector<std::string> counts;
    if (Spaces()) counts.push_back(CountText(Spaces(), "space", "spaces"));
    if (Pinned()) counts.push_back(CountText(Pinned(), "pinned tab", "pinned tabs"));
    if (Folders()) counts.push_back(CountText(Folders(), "folder", "folders"));
    return counts.empty() ? "none" : Listed(counts);
}
std::string SidebarContents::Text() const
{
    std::string text;
    for (const auto& part : parts) {
        if (parts.size() > 1) text += (text.empty() ? "Profile “" : "\nProfile “") + part.profile + "”\n";
        if (part.favorites) text += CountText(part.favorites, "favorite", "favorites") + "\n";
        for (const auto& space : part.spaces) {
            std::vector<std::string> counts;
            if (space.pinned) counts.push_back(CountText(space.pinned, "pinned tab", "pinned tabs"));
            if (space.folders) counts.push_back(CountText(space.folders, "folder", "folders"));
            if (space.open) counts.push_back(CountText(space.open, "open tab", "open tabs"));
            text += (space.icon.empty() ? "" : space.icon + " ") + space.name + ": " + (counts.empty() ? "empty" : Listed(counts))
                + (space.there ? ". Goes into your space of this name." : ". Becomes a new space.") + "\n";
        }
    }
    if (loose) text += CountText(loose, "open tab goes", "open tabs go") + " into the space on show.\n";
    if (Open() > kMaxSidebarTabs) text += "Of the open tabs only the first " + std::to_string(kMaxSidebarTabs) + " come over in one import.\n";
    if (left) text += (text.empty() ? "" : "\n") + LeftText(left) + "will be left out.\n";
    return text;
}

// Without the folders around them.
static std::vector<SidebarNode> Pages(const std::vector<SidebarNode>& nodes)
{
    std::vector<SidebarNode> pages;
    for (const auto& node : nodes) {
        if (!node.folder) { pages.push_back(node); continue; }
        const auto inner = Pages(node.children);
        pages.insert(pages.end(), inner.begin(), inner.end());
    }
    return pages;
}

std::vector<std::string> ProfilesForContainers(const Sidebar& sidebar, const SpaceMap& mine)
{
    auto spaces = mine;
    MakeHome(spaces, sidebar);
    Places places(spaces);
    std::set<std::string> added;
    for (const auto& space : sidebar.spaces) if (places.Of(space).empty()) added.insert(space.profile);
    // The first is the one that Arc began with.
    const auto first = std::any_of(sidebar.spaces.begin(), sidebar.spaces.end(), [](const auto& space) { return space.profile == "Default"; })
        ? std::string("Default") : sidebar.spaces.empty() ? std::string() : sidebar.spaces[0].profile;
    added.erase(first);
    return { added.begin(), added.end() };
}

Sidebar ChooseSidebar(const Sidebar& sidebar, const SidebarChoice& choice)
{
    Sidebar chosen;
    chosen.over = sidebar.over;
    chosen.deep = sidebar.deep;
    chosen.list = sidebar.list;
    if (choice.favorites)
        for (const auto& [profile, favorites] : sidebar.favorites) if (choice.profiles.contains(profile)) chosen.favorites[profile] = favorites;
    for (const auto& space : sidebar.spaces) {
        if (!choice.profiles.contains(space.profile)) continue;
        if (choice.spaces) {
            chosen.spaces.push_back(space);
            if (!choice.open) chosen.spaces.back().open.clear();
            if (sidebar.list && choice.asOpen) {
                chosen.spaces.back().open = Pages(space.pinned);
                chosen.spaces.back().pinned.clear();
            }
        } else if (choice.open) chosen.loose.insert(chosen.loose.end(), space.open.begin(), space.open.end());
    }
    return chosen;
}

OpenAddresses TabsOpenIn(const Profile& profile)
{
    OpenAddresses open;
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    for (const auto& window : profile.windows)
        for (size_t i = 0; i < window.tabs.size(); ++i)
            open.emplace(ResolveSpace(spaces, i < window.tabSpaces.size() ? window.tabSpaces[i] : "").id, TabAddress(window.tabs[i].url));
    return open;
}

std::string StoredSidebar::Summary() const
{
    // As SidebarContents counts them.
    size_t folders = 0, favorites = 0;
    for (const auto& [id, pin] : pins) pin.folder ? ++folders : pin.space == kFavorites ? ++favorites : 0;
    const size_t pinned = pins.size() - folders - favorites;
    // The user's own Home, when it was not saved yet, is not new to them.
    const size_t added = spaces.size() - spaces.count(kDefaultSpaceID);
    std::vector<std::string> parts;
    if (favorites) parts.push_back(CountText(favorites, "favorite", "favorites"));
    if (added) parts.push_back(CountText(added, "new space", "new spaces"));
    if (pinned) parts.push_back(CountText(pinned, "pinned tab", "pinned tabs"));
    if (folders) parts.push_back(CountText(folders, "folder", "folders"));
    if (!tabs.empty()) parts.push_back(CountText(tabs.size(), "open tab", "open tabs"));
    return Listed(parts);
}

StoredSidebar StoreSidebar(Profile& profile, const Sidebar& sidebar, const OpenAddresses& open, const std::string& shown, size_t room, const ProfileContainers& containers)
{
    StoredSidebar done;
    if (!profile.pinsKept) return done;
    Storing storing { profile, done };
    storing.room = std::min(room, kMaxSidebarTabs);
    storing.list = sidebar.list;
    if (sidebar.list) for (const auto& [id, pin] : profile.pins) if (!pin.folder) storing.had.emplace(pin.space, pin.url);
    const auto before = profile.spaces;
    MakeHome(profile.spaces, sidebar);
    const auto mine = profile.spaces;
    Places places(mine);
    std::vector<std::string> ids;
    size_t noRoom = 0;
    for (const auto& space : sidebar.spaces) {
        auto id = places.Of(space);
        if (id.empty()) {
            if (const auto added = AddSpace(profile.spaces, space.name, space.color, space.icon); !added.empty()) {
                id = OwnID("space", space.id);
                auto entry = profile.spaces.extract(added);
                entry.key() = id;
                if (space.theme) {
                    entry.mapped().theme = space.theme;
                    entry.mapped().color = space.theme->color;
                }
                profile.spaces.insert(std::move(entry));
                if (const auto container = containers.find(space.profile); container != containers.end() && container->second) profile.spaceContainers[id] = container->second;
            } else ++noRoom;
        }
        ids.push_back(id);
    }
    for (const auto& [id, space] : profile.spaces) if (!before.contains(id)) done.spaces.emplace(id, space);
    storing.spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    storing.pins.emplace(profile.pins, storing.spaces);

    std::set<std::string> profiles;
    for (const auto& [name, favorites] : sidebar.favorites) {
        storing.Add(favorites.pages, kFavorites, "");
        storing.left += favorites.left;
        if (!favorites.pages.empty()) profiles.insert(name);
    }
    // The space that is there unsaved has no id yet in some of these.
    OpenAddresses seen;
    for (const auto& [space, url] : open) seen.emplace(ResolveSpace(storing.spaces, space).id, url);
    storing.Open(sidebar.loose, ResolveSpace(storing.spaces, shown).id, seen);
    std::vector<std::string> merged;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto& space = sidebar.spaces[i];
        profiles.insert(space.profile);
        if (ids[i].empty()) continue;
        const size_t before = done.pins.size() + done.tabs.size();
        storing.Add(space.pinned, ids[i], "");
        storing.Open(space.open, ids[i], seen);
        storing.left += space.left;
        if (const auto own = mine.find(ids[i]); own != mine.end() && own->second.name == space.name && done.pins.size() + done.tabs.size() > before)
            merged.push_back(space.name);
    }

    if (!merged.empty()) done.notes.push_back(MergedText(merged));
    if (storing.left)
        done.notes.push_back(LeftText(storing.left) + (storing.left == 1 ? "was left out." : "were left out."));
    if (storing.there)
        done.notes.push_back(CountText(storing.there, "tab or folder was there already.", "tabs or folders were there already."));
    if (noRoom)
        done.notes.push_back(CountText(noRoom, "space was", "spaces were") + " left out: Summit has room for " + std::to_string(kMaxSpaces) + ".");
    if (storing.full)
        done.notes.push_back(CountText(storing.full, "tab or folder was", "tabs or folders were") + " left out: there are too many, or they are in too many folders.");
    if (storing.unopened)
        done.notes.push_back(CountText(storing.unopened, "open tab was", "open tabs were") + " left out: "
            + (storing.room < kMaxSidebarTabs ? "the window has room for " + std::to_string(storing.room) + " more." : "one import opens " + std::to_string(kMaxSidebarTabs) + "."));
    if (sidebar.over)
        done.notes.push_back(CountText(sidebar.over, "entry", "entries") + " at the end of the file were not read: it is too long.");
    if (sidebar.deep)
        done.notes.push_back(CountText(sidebar.deep, "folder was", "folders were") + " in too many others: what they held is in the folder around them.");
    if (profiles.size() > 1 && containers.empty())
        done.notes.push_back("Arc kept the sign-ins of these spaces apart in " + std::to_string(profiles.size())
            + " profiles. To do the same here, give a space a container of its own.");
    return done;
}

bool UndoSidebar(Profile& profile, const StoredSidebar& stored)
{
    bool changed = false;
    // A folder stays while there is something else in it.
    for (bool again = true; again;) {
        again = false;
        std::set<std::string> parents;
        for (const auto& [id, pin] : profile.pins) parents.insert(pin.parent);
        for (const auto& [id, pin] : stored.pins) {
            const auto now = profile.pins.find(id);
            if (now == profile.pins.end() || now->second != pin || parents.contains(id)) continue;
            profile.pins.erase(now);
            changed = again = true;
        }
    }
    std::set<std::string> used;
    for (const auto& [id, pin] : profile.pins) used.insert(pin.space);
    const auto remove = [&](const std::string& id) {
        const auto now = profile.spaces.find(id);
        const auto was = stored.spaces.find(id);
        if (now == profile.spaces.end() || was == stored.spaces.end() || used.contains(id)) return;
        if (now->second.name != was->second.name || now->second.icon != was->second.icon || now->second.color != was->second.color) return;
        profile.spaces.erase(now);
        profile.spaceContainers.erase(id);
        changed = true;
    };
    for (const auto& [id, space] : stored.spaces) if (id != kDefaultSpaceID && profile.spaces.size() > 1) remove(id);
    if (profile.spaces.size() == 1) remove(kDefaultSpaceID); // it was there unsaved
    return changed;
}
}
