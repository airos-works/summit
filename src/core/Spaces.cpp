#include "Spaces.h"

#include <algorithm>
#include <random>

namespace summit {
namespace {
const char* const kColors[] = { "grey", "blue", "red", "yellow", "green", "pink", "purple", "cyan", "orange" };

std::string Trim(std::string text, size_t limit)
{
    for (auto& c : text) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
    const auto first = text.find_first_not_of(' ');
    if (first == std::string::npos) return {};
    text = text.substr(first, text.find_last_not_of(' ') - first + 1);
    if (text.size() <= limit) return text;
    // Cut on a character boundary.
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    return text.substr(0, end);
}

bool ValidID(const std::string& id)
{
    return !id.empty() && id.size() <= kMaxSpaceID
        && std::all_of(id.begin(), id.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); });
}

std::string NewID(const SpaceMap& spaces)
{
    static std::random_device device;
    for (;;) {
        static const char digits[] = "0123456789abcdef";
        std::string id;
        for (int i = 0; i < 12; ++i) id += digits[device() % 16];
        if (!spaces.contains(id)) return id;
    }
}

void Renumber(SpaceMap& spaces, const std::vector<std::string>& order)
{
    for (size_t i = 0; i < order.size(); ++i) spaces[order[i]].order = int32_t(i);
}

std::vector<std::string> Order(const SpaceMap& spaces)
{
    std::vector<std::string> ids;
    for (const auto& entry : OrderedSpaces(spaces, {})) ids.push_back(entry.id);
    return ids;
}
}

bool ValidSpaceColor(const std::string& color)
{
    return std::find(std::begin(kColors), std::end(kColors), color) != std::end(kColors);
}

SpaceContainerSources ValidSpaceContainerSources(const SpaceMap& spaces, const SpaceContainers& owners,
    const SpaceContainerSources& sources)
{
    SpaceContainerSources valid;
    for (const auto& [id, source] : sources) {
        if (!spaces.contains(id) || id == source) continue;
        if (source.empty()) {
            if (owners.contains(id)) valid[id] = {};
        } else if (spaces.contains(source) && owners.contains(source) && owners.at(source))
            valid[id] = source;
    }
    return valid;
}

SpaceContainers NewTabContainers(const SpaceMap& spaces, const SpaceContainers& owners, const SpaceContainerSources& sources)
{
    SpaceContainers result;
    for (const auto& [id, container] : owners)
        if (spaces.contains(id) && container) result[id] = container;
    // Always look up the actual owner. Reciprocal choices never form a loop.
    for (const auto& [id, source] : ValidSpaceContainerSources(spaces, owners, sources)) {
        if (source.empty()) result.erase(id);
        else result[id] = owners.at(source);
    }
    return result;
}

std::vector<SpaceEntry> OrderedSpaces(const SpaceMap& spaces, const SpaceContainers& containers)
{
    std::vector<SpaceEntry> list;
    for (const auto& [id, space] : spaces) {
        auto container = containers.find(id);
        list.push_back({id, space, container == containers.end() ? 0 : container->second});
    }
    std::stable_sort(list.begin(), list.end(), [](const SpaceEntry& a, const SpaceEntry& b) {
        if (a.space.order != b.space.order) return a.space.order < b.space.order;
        if (a.space.name != b.space.name) return a.space.name < b.space.name;
        return a.id < b.id;
    });
    if (list.empty()) list.push_back({"", Space { kDefaultSpaceName, "", "", 0 }, 0});
    return list;
}

const SpaceEntry& ResolveSpace(const std::vector<SpaceEntry>& spaces, const std::string& id)
{
    for (const auto& entry : spaces) if (entry.id == id) return entry;
    return spaces.front();
}

bool HasSpace(const std::vector<SpaceEntry>& spaces, const std::string& id)
{
    return !id.empty() && std::any_of(spaces.begin(), spaces.end(), [&](const SpaceEntry& entry) { return entry.id == id; });
}

std::string SpaceAfterChange(const std::vector<SpaceEntry>& spaces, const std::string& id)
{
    if (HasSpace(spaces, id)) return id;
    if (id.empty() && HasSpace(spaces, kDefaultSpaceID)) return kDefaultSpaceID;
    return ResolveSpace(spaces, id).id;
}

bool TabInSpace(const std::vector<SpaceEntry>& spaces, const std::string& active, const std::string& tabSpace,
    bool pinned, uint32_t tabContainer)
{
    if (spaces.empty()) return true;
    const auto& shown = ResolveSpace(spaces, active);
    if (!pinned) return ResolveSpace(spaces, tabSpace).id == shown.id;
    if (tabContainer == shown.container) return true;
    return std::none_of(spaces.begin(), spaces.end(), [&](const SpaceEntry& entry) { return entry.container == tabContainer; });
}

std::string NeighbourSpace(const std::vector<SpaceEntry>& spaces, const std::string& from, int direction)
{
    if (spaces.empty()) return {};
    const auto& current = ResolveSpace(spaces, from);
    size_t index = 0;
    while (index < spaces.size() && spaces[index].id != current.id) ++index;
    const size_t count = spaces.size();
    return spaces[(index + count + (direction < 0 ? count - 1 : 1)) % count].id;
}

int64_t PreferredSpaceTab(const std::vector<SpaceCandidate>& tabs)
{
    const SpaceCandidate* best = nullptr;
    for (const auto& tab : tabs) {
        if (!best || (best->shared && !tab.shared)
            || (best->shared == tab.shared && tab.selectionOrder > best->selectionOrder))
            best = &tab;
    }
    return best ? best->id : 0;
}

std::string UnusedSpaceColor(const SpaceMap& spaces)
{
    for (const char* name : {"blue", "green", "purple", "orange", "red", "cyan", "pink", "yellow", "grey"})
        if (std::none_of(spaces.begin(), spaces.end(), [&](const auto& entry) { return entry.second.color == name; }))
            return name;
    return {};
}

std::string AddSpace(SpaceMap& spaces, const std::string& name, const std::string& color, const std::string& icon,
    std::string* home)
{
    const auto trimmed = Trim(name, kMaxSpaceName);
    if (trimmed.empty() || spaces.size() >= kMaxSpaces) return {};
    // The same id on every device, so that two devices that each add a
    // first space have one Home between them once synced.
    if (spaces.empty()) spaces[kDefaultSpaceID] = Space { kDefaultSpaceName, "", "", 0 };
    if (home) *home = OrderedSpaces(spaces, {}).front().id;
    auto order = Order(spaces);
    const auto id = NewID(spaces);
    spaces[id] = Space { trimmed, Trim(icon, kMaxSpaceIcon), ValidSpaceColor(color) ? color : "", 0 };
    order.push_back(id);
    Renumber(spaces, order);
    return id;
}

bool RenameSpace(SpaceMap& spaces, const std::string& id, const std::string& name)
{
    const auto trimmed = Trim(name, kMaxSpaceName);
    auto found = spaces.find(id);
    if (trimmed.empty() || found == spaces.end() || found->second.name == trimmed) return false;
    found->second.name = trimmed;
    return true;
}

bool SetSpaceColor(SpaceMap& spaces, const std::string& id, const std::string& color)
{
    auto found = spaces.find(id);
    if (found == spaces.end() || (!color.empty() && !ValidSpaceColor(color)) || (found->second.color == color && !found->second.theme)) return false;
    found->second.color = color;
    found->second.theme.reset();
    return true;
}

bool SetSpaceHours(SpaceMap& spaces, const std::string& id, int hours)
{
    const auto found = spaces.find(id);
    hours = std::clamp(hours, -1, 365 * 24);
    if (found == spaces.end() || found->second.hours == hours) return false;
    found->second.hours = hours;
    return true;
}

bool SetSpaceTheme(SpaceMap& spaces, const std::string& id, const SpaceTheme& theme)
{
    auto found = spaces.find(id);
    if (found == spaces.end()) return false;
    auto next = found->second;
    next.theme.reset();
    if (!theme.colors.empty()) {
        next.theme = CleanTheme(theme);
        next.color = next.theme->color;
    }
    if (next == found->second) return false;
    found->second = std::move(next);
    return true;
}

bool SetSpaceIcon(SpaceMap& spaces, const std::string& id, const std::string& icon)
{
    auto found = spaces.find(id);
    const auto trimmed = Trim(icon, kMaxSpaceIcon);
    if (found == spaces.end() || found->second.icon == trimmed) return false;
    found->second.icon = trimmed;
    return true;
}

bool MoveSpace(SpaceMap& spaces, const std::string& id, int direction)
{
    auto order = Order(spaces);
    auto at = std::find(order.begin(), order.end(), id);
    if (at == order.end() || !spaces.contains(id)) return false;
    const auto index = size_t(at - order.begin());
    if ((direction < 0 && index == 0) || (direction > 0 && index + 1 >= order.size()) || direction == 0) return false;
    std::swap(order[index], order[direction < 0 ? index - 1 : index + 1]);
    Renumber(spaces, order);
    return true;
}

bool RemoveSpace(SpaceMap& spaces, SpaceContainers& containers, const std::string& id)
{
    if (spaces.size() <= 1 || !spaces.erase(id)) return false;
    containers.erase(id);
    Renumber(spaces, Order(spaces));
    return true;
}

bool RestoreSpace(SpaceMap& spaces, SpaceContainers& containers, const SpaceEntry& entry)
{
    if (entry.id.empty() || spaces.size() >= kMaxSpaces || spaces.contains(entry.id)) return false;
    auto order = Order(spaces);
    order.insert(order.begin() + std::clamp<std::ptrdiff_t>(entry.space.order, 0, std::ptrdiff_t(order.size())), entry.id);
    spaces[entry.id] = entry.space;
    if (entry.container) containers[entry.id] = entry.container;
    Renumber(spaces, order);
    return true;
}

std::string SpaceMark(const Space& space)
{
    if (!space.icon.empty()) return space.icon;
    if (space.name.empty()) return "?";
    const unsigned char first = space.name[0];
    if (first < 0x80) return std::string(1, char(first >= 'a' && first <= 'z' ? first - 32 : first));
    size_t length = 1;
    while (length < space.name.size() && (static_cast<unsigned char>(space.name[length]) & 0xC0) == 0x80) ++length;
    return space.name.substr(0, length);
}

void NormalizeSpaces(SpaceMap& spaces)
{
    SpaceMap kept;
    for (auto& [id, space] : spaces) {
        if (!ValidID(id) || kept.size() >= kMaxSpaces) continue;
        space.name = Trim(space.name, kMaxSpaceName);
        if (space.name.empty()) space.name = kDefaultSpaceName;
        space.icon = Trim(space.icon, kMaxSpaceIcon);
        if (!ValidSpaceColor(space.color)) space.color.clear();
        if (space.theme && (!ValidSpaceColor(space.theme->color) || space.theme->color != space.color)) space.theme.reset();
        kept[id] = space;
    }
    spaces = std::move(kept);
}
}
