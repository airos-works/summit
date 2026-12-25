#include "SidebarImport.h"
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

struct Storing {
    Profile& profile;
    StoredSidebar& done;
    size_t left = 0, full = 0;
    std::vector<SpaceEntry> spaces {};

    void Add(const std::vector<SidebarNode>& nodes, const std::string& space, const std::string& parent)
    {
        for (const auto& node : nodes) {
            if (!node.folder && !WebPage(node.url)) { ++left; continue; }
            const auto id = OwnID("pin", node.id);
            auto pin = profile.pins.find(id);
            if (pin == profile.pins.end()) {
                Pin made;
                made.folder = node.folder;
                made.url = node.url;
                made.title = node.title;
                made.pageTitle = node.pageTitle;
                made.space = space;
                made.parent = parent;
                if (!node.folder && space == kFavorites && Favorite(node.url)) continue;
                const auto added = AddPin(profile.pins, spaces, std::move(made));
                if (added.empty()) {
                    ++full;
                    Add(node.children, space, parent);
                    continue;
                }
                auto entry = profile.pins.extract(added);
                entry.key() = id;
                pin = profile.pins.insert(std::move(entry)).position;
                done.pins.insert(*pin);
            }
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
    void Open(const std::vector<SidebarNode>& nodes, const std::string& space, std::set<std::pair<std::string, std::string>>& open)
    {
        for (const auto& node : nodes) {
            if (node.folder) Open(node.children, space, open);
            else if (!WebPage(node.url)) ++left;
            else if (done.tabs.size() >= kMaxTabs) ++full;
            else if (open.emplace(space, node.url).second) done.tabs.push_back({ node.url, node.title.empty() ? node.pageTitle : node.title, space });
        }
    }
};
}

std::string StoredSidebar::Summary() const
{
    const size_t folders = std::count_if(pins.begin(), pins.end(), [](const auto& pin) { return pin.second.folder; });
    std::vector<std::string> parts;
    if (!spaces.empty()) parts.push_back(CountText(spaces.size(), "space", "spaces"));
    if (pins.size() > folders) parts.push_back(CountText(pins.size() - folders, "pinned tab", "pinned tabs"));
    if (folders) parts.push_back(CountText(folders, "folder", "folders"));
    if (!tabs.empty()) parts.push_back(CountText(tabs.size(), "open tab", "open tabs"));
    std::string text;
    for (size_t i = 0; i < parts.size(); ++i) text += (i ? i + 1 == parts.size() ? " and " : ", " : "") + parts[i];
    return text;
}

StoredSidebar StoreSidebar(Profile& profile, const Sidebar& sidebar, const std::set<std::pair<std::string, std::string>>& open)
{
    StoredSidebar done;
    if (!profile.pinsKept) return done;
    Storing storing { profile, done };
    const auto before = profile.spaces;
    if (profile.spaces.empty() && !sidebar.spaces.empty()) {
        // The space that is there unsaved becomes a real one: the tabs that
        // are open stay in it.
        Space home;
        home.name = kDefaultSpaceName;
        profile.spaces[kDefaultSpaceID] = home;
    }
    // Only spaces that were there: two of Arc's can have one name.
    std::map<std::string, std::string> named;
    for (const auto& entry : OrderedSpaces(profile.spaces, profile.spaceContainers)) named.emplace(entry.space.name, entry.id);
    std::vector<std::string> ids;
    size_t noRoom = 0;
    for (const auto& space : sidebar.spaces) {
        auto id = OwnID("space", space.id);
        if (!profile.spaces.contains(id)) {
            if (const auto same = named.find(space.name); same != named.end()) {
                id = same->second;
                named.erase(same);
            } else if (const auto added = AddSpace(profile.spaces, space.name, space.color, space.icon); !added.empty()) {
                auto entry = profile.spaces.extract(added);
                entry.key() = id;
                profile.spaces.insert(std::move(entry));
            } else {
                id.clear();
                ++noRoom;
            }
        }
        ids.push_back(id);
    }
    for (const auto& [id, space] : profile.spaces) if (!before.contains(id)) done.spaces.emplace(id, space);
    storing.spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);

    std::set<std::string> profiles;
    for (const auto& [name, favorites] : sidebar.favorites) {
        storing.Add(favorites.pages, kFavorites, "");
        storing.left += favorites.left;
        if (!favorites.pages.empty()) profiles.insert(name);
    }
    auto seen = open;
    for (size_t i = 0; i < ids.size(); ++i) {
        const auto& space = sidebar.spaces[i];
        profiles.insert(space.profile);
        if (ids[i].empty()) continue;
        storing.Add(space.pinned, ids[i], "");
        storing.Open(space.open, ids[i], seen);
        storing.left += space.left;
    }

    if (storing.left)
        done.notes.push_back(CountText(storing.left, "thing in Arc’s sidebar is", "things in Arc’s sidebar are")
            + " no web page (a note or an easel, for example) and stayed there.");
    if (noRoom)
        done.notes.push_back(CountText(noRoom, "space was", "spaces were") + " left out: Summit has room for " + std::to_string(kMaxSpaces) + ".");
    if (storing.full)
        done.notes.push_back(CountText(storing.full, "tab or folder was", "tabs or folders were") + " left out: there are too many, or they are in too many folders.");
    if (profiles.size() > 1)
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
