#include "PlaceLinks.h"
#include "Address.h"
#include "BookmarkIO.h"
#include "PageLinks.h"
#include "Profile.h"
#include "SpaceLock.h"

namespace summit {
namespace {
// Those below one folder, or at the top of the space.
std::vector<BookmarkNode> Below(const std::vector<PlacedPin>& places, const std::string& space, const std::string& parent)
{
    std::vector<BookmarkNode> nodes;
    for (const auto& place : places) {
        if (place.parent != parent || (parent.empty() && place.space != space)) continue;
        BookmarkNode node;
        node.title = PinLabel(place.pin);
        node.folder = place.pin.folder;
        if (node.folder) node.children = Below(places, space, place.id);
        else node.url = WithoutUserInfo(place.pin.url);
        nodes.push_back(std::move(node));
    }
    return nodes;
}

std::vector<PlacedPin> Shown(const Profile& profile)
{
    auto places = PlacePins(profile.pins, OrderedSpaces(profile.spaces, {}));
    std::erase_if(places, [&](const auto& place) { return !spacelock::MayShow(profile, place); });
    return places;
}

void Write(const std::vector<BookmarkNode>& nodes, size_t depth, std::string& text)
{
    for (const auto& node : nodes) {
        text += std::string(2 * depth, ' ') + "- ";
        if (node.folder) {
            // Escaped as a link's text is.
            const auto link = MarkdownLink(node.title, "x:");
            text += link.substr(1, link.size() - 6) + "\n";
            Write(node.children, depth + 1, text);
        } else text += MarkdownLink(node.title, node.url) + "\n";
    }
}
}

std::vector<BookmarkNode> PinLinks(const Profile& profile, const std::string& space, const std::string& folder)
{
    return Below(Shown(profile), space, folder);
}

std::vector<BookmarkNode> TabLinks(const std::vector<PageRecord>& tabs, const std::string& name)
{
    std::vector<BookmarkNode> nodes;
    for (const auto& tab : tabs) {
        if (tab.url.empty() || tab.url.starts_with("about:") || tab.url.starts_with("summit:")) continue;
        BookmarkNode node;
        node.title = tab.tabName.empty() ? tab.title : tab.tabName;
        node.url = WithoutUserInfo(tab.url);
        if (node.title.empty() || node.title == tab.url) node.title = node.url;
        nodes.push_back(std::move(node));
    }
    if (name.empty() || nodes.empty()) return nodes;
    BookmarkNode folder;
    folder.title = name;
    folder.folder = true;
    folder.children = std::move(nodes);
    return { std::move(folder) };
}

std::string LinksMarkdown(const std::vector<BookmarkNode>& nodes)
{
    std::string text;
    Write(nodes, 0, text);
    return text;
}

std::string SpacesFile(const Profile& profile, const std::map<std::string, std::vector<PageRecord>>& tabs, bool* locked)
{
    const auto spaces = OrderedSpaces(profile.spaces, {});
    const auto places = Shown(profile);
    std::vector<BookmarkNode> folders;
    const auto add = [&](const std::string& title, std::vector<BookmarkNode> nodes) {
        BookmarkNode folder;
        folder.title = title;
        folder.folder = true;
        folder.children = std::move(nodes);
        folders.push_back(std::move(folder));
    };
    if (auto favorites = Below(places, kFavorites, {}); !favorites.empty()) add("Favorites", std::move(favorites));
    if (locked) *locked = false;
    for (const auto& entry : spaces) {
        if (!spacelock::MayShow(profile, entry.id)) {
            if (locked) *locked = true;
            continue;
        }
        auto nodes = Below(places, entry.id, {});
        if (const auto open = tabs.find(entry.id); open != tabs.end())
            for (auto& tab : TabLinks(open->second)) nodes.push_back(std::move(tab));
        add(entry.space.name, std::move(nodes));
    }
    return WriteNetscapeBookmarks(folders);
}

std::vector<PlacedPin> PinsIn(const Profile& profile, const std::string& folder)
{
    std::vector<PlacedPin> pages;
    std::set<std::string> folders { folder };
    // A folder comes before what is in it.
    for (auto& place : Shown(profile)) {
        if (folder.empty() || !folders.contains(place.parent)) continue;
        if (place.pin.folder) folders.insert(place.id);
        else pages.push_back(std::move(place));
    }
    return pages;
}
}
