#include "Pins.h"
#include "Address.h"
#include "ContainerRules.h"
#include "Profile.h"
#include "SyncVault.h"
#include "TabOrganizer.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <climits>

namespace summit {
namespace {
constexpr int64_t kStep = 1024;
constexpr int64_t kMaxPosition = int64_t(1) << 52; // exact in JSON readers of every kind

bool ValidID(const std::string& id)
{
    return id.size() == 32 && id.find_first_not_of("0123456789abcdef") == id.npos;
}
std::string PageAddress(const std::string& url)
{
    if (url.empty() || url.size() > 65536 || url.find('\0') != url.npos || SyncAuthorizationURL(url)) return {};
    // Without a user name and a password (#800).
    if (auto page = WebActionURL(WithoutUserInfo(url)); !page.empty()) return page;
    auto scheme = url.substr(0, url.find(':'));
    std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return scheme.size() == url.size() || scheme == "javascript" || scheme == "data" || scheme == "blob" || scheme == "about" ? std::string() : url;
}
std::string Cut(const std::string& text, size_t limit)
{
    if (text.size() <= limit) return text;
    size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    return text.substr(0, end);
}
bool Clean(Pin& pin)
{
    if (pin.folder) {
        pin.url.clear();
        pin.pageTitle.clear();
        pin.container.clear();
    } else {
        pin.url = PageAddress(pin.url);
        if (pin.url.empty()) return false;
    }
    pin.title = CleanTabName(pin.title);
    pin.icon = CleanTabIcon(pin.icon);
    if (!pin.color.empty() && !ValidSpaceColor(pin.color)) pin.color.clear();
    if (pin.space.empty()) pin.space = kDefaultSpaceID;
    if (pin.space.size() > 32) return false;
    if (!pin.parent.empty() && !ValidID(pin.parent)) pin.parent.clear();
    pin.pageTitle = Cut(pin.pageTitle, 1024);
    if (pin.container.size() > kMaxContainerNameLength) pin.container.clear();
    pin.position = std::clamp(pin.position, -kMaxPosition, kMaxPosition);
    return true;
}
std::string SpaceOf(const std::vector<SpaceEntry>& spaces, const std::string& space)
{
    return space == kFavorites || spaces.empty() ? space : ResolveSpace(spaces, space).id;
}
// As it is saved: the unsaved Home has the id it gets once it is.
std::string SavedSpace(const std::vector<SpaceEntry>& spaces, const std::string& space)
{
    const auto shown = SpaceOf(spaces, space);
    return shown.empty() ? kDefaultSpaceID : shown;
}
const PlacedPin* Find(const std::vector<PlacedPin>& placed, const std::string& id)
{
    for (const auto& pin : placed) if (pin.id == id) return &pin;
    return nullptr;
}
// A folder's place in the list and the place after what is in it.
std::pair<size_t, size_t> Range(const std::vector<PlacedPin>& placed, const std::string& id)
{
    size_t from = 0;
    while (from < placed.size() && placed[from].id != id) ++from;
    size_t to = from;
    if (from < placed.size()) for (++to; to < placed.size() && placed[to].depth > placed[from].depth && placed[to].space == placed[from].space; ++to) { }
    return { from, to };
}
std::vector<std::string> Siblings(const std::vector<PlacedPin>& placed, const std::string& space, const std::string& parent, const std::string& but = {})
{
    std::vector<std::string> ids;
    for (const auto& pin : placed) if (pin.space == space && pin.parent == parent && pin.id != but) ids.push_back(pin.id);
    return ids;
}
// The position in front of one of the siblings, or behind them all. Only when
// there is no number left between two do the siblings get new ones.
int64_t PositionFor(PinMap& pins, const std::vector<std::string>& siblings, const std::string& before)
{
    const auto at = size_t(std::find(siblings.begin(), siblings.end(), before) - siblings.begin());
    if (siblings.empty()) return 0;
    if (at == siblings.size()) {
        if (const auto last = pins.at(siblings.back()).position; last <= kMaxPosition - kStep) return last + kStep;
    } else {
        const auto next = pins.at(siblings[at]).position;
        if (!at) {
            if (next >= kStep - kMaxPosition) return next - kStep;
        } else if (const auto last = pins.at(siblings[at - 1]).position; next - last >= 2) return last + (next - last) / 2;
    }
    for (size_t i = 0; i < siblings.size(); ++i) pins.at(siblings[i]).position = int64_t(i < at ? i : i + 1) * kStep;
    return int64_t(at) * kStep;
}
}

std::vector<PlacedPin> PlacePins(const PinMap& pins, const std::vector<SpaceEntry>& spaces)
{
    std::map<std::string, std::string> parents;
    for (const auto& [id, pin] : pins) {
        const auto parent = pins.find(pin.parent);
        parents[id] = parent != pins.end() && parent->second.folder && pin.parent != id ? pin.parent : "";
    }
    // Each circle is opened at its smallest id, whatever order the changes
    // arrived in; then what is in too deep goes to the top.
    for (auto& [id, parent] : parents) {
        std::set<std::string> seen;
        for (auto step = parent; !step.empty() && seen.insert(step).second; step = parents.at(step))
            if (step == id) { parent.clear(); break; }
    }
    const auto depth = [&](const std::string& id) {
        int count = 0;
        for (auto step = parents.at(id); !step.empty(); step = parents.at(step)) ++count;
        return count;
    };
    for (auto& [id, parent] : parents) if (depth(id) > kMaxPinDepth) parent.clear();

    std::map<std::pair<std::string, std::string>, std::vector<std::string>> inside;
    for (const auto& [id, parent] : parents) {
        auto root = id;
        while (!parents.at(root).empty()) root = parents.at(root);
        inside[{ SpaceOf(spaces, pins.at(root).space), parent }].push_back(id);
    }
    for (auto& [place, ids] : inside)
        std::stable_sort(ids.begin(), ids.end(), [&](const std::string& a, const std::string& b) { return pins.at(a).position < pins.at(b).position; });
    std::vector<PlacedPin> placed;
    const auto add = [&](auto&& self, const std::string& space, const std::string& parent, int level) -> void {
        const auto found = inside.find({ space, parent });
        if (found == inside.end()) return;
        for (const auto& id : found->second) {
            placed.push_back({ id, space, parent, level });
            if (pins.at(id).folder) self(self, space, id, level + 1);
        }
    };
    add(add, kFavorites, "", 0);
    if (spaces.empty()) add(add, "", "", 0);
    for (const auto& entry : spaces) add(add, entry.id, "", 0);
    return placed;
}

std::vector<PlacedPin> PinRows(const std::vector<PlacedPin>& placed, const std::string& space, const std::set<std::string>& closed)
{
    std::vector<PlacedPin> rows;
    int hidden = INT_MAX; // deeper than this is in a closed folder
    for (const auto& pin : placed) {
        if (pin.space != space) continue;
        if (pin.depth > hidden) continue;
        hidden = closed.contains(pin.id) ? pin.depth : INT_MAX;
        rows.push_back(pin);
    }
    return rows;
}

bool PinTravels(const Pin& pin)
{
    return pin.folder || WebActionURL(pin.url) == pin.url;
}

std::string PinLabel(const Pin& pin)
{
    if (pin.folder) return pin.title.empty() ? "Folder" : pin.title;
    return TabLabel(pin.title, pin.pageTitle, pin.url);
}

std::string AddPin(PinMap& pins, const std::vector<SpaceEntry>& spaces, Pin pin, const std::string& before)
{
    if (pins.size() >= kMaxPins || !Clean(pin)) return {};
    const auto placed = PlacePins(pins, spaces);
    const auto space = SpaceOf(spaces, pin.space);
    if (!pin.parent.empty()) {
        const auto* folder = Find(placed, pin.parent);
        if (!folder || !pins.at(pin.parent).folder || folder->space != space || folder->depth >= kMaxPinDepth) return {};
    }
    pin.space = SavedSpace(spaces, pin.space);
    pin.position = PositionFor(pins, Siblings(placed, space, pin.parent), before);
    std::string id;
    do id = sync::Hex(sync::RandomBytes(16)); while (pins.contains(id));
    pins[id] = std::move(pin);
    return id;
}

bool CanMovePin(const PinMap& pins, const std::vector<SpaceEntry>& spaces, const std::string& id, const std::string& space, const std::string& parent)
{
    const auto placed = PlacePins(pins, spaces);
    const auto [from, to] = Range(placed, id);
    if (from == placed.size()) return false;
    if (parent.empty()) return true;
    const auto [folder, end] = Range(placed, parent);
    if (folder == placed.size() || !pins.at(parent).folder || placed[folder].space != SpaceOf(spaces, space)) return false;
    if (folder >= from && folder < to) return false; // itself, or in it
    int height = 0;
    for (size_t i = from; i < to; ++i) height = std::max(height, placed[i].depth - placed[from].depth);
    return placed[folder].depth + 1 + height <= kMaxPinDepth;
}

bool MovePin(PinMap& pins, const std::vector<SpaceEntry>& spaces, const std::string& id, const std::string& space, const std::string& parent,
    const std::string& before)
{
    if (id == before || !CanMovePin(pins, spaces, id, space, parent)) return false;
    const auto old = pins;
    const auto placed = PlacePins(pins, spaces);
    const auto [from, to] = Range(placed, id);
    const auto target = SpaceOf(spaces, space);
    const auto siblings = Siblings(placed, target, parent, id);
    // Where it is already: no change, so nothing to sync.
    if (placed[from].space == target && placed[from].parent == parent) {
        const auto all = Siblings(placed, target, parent);
        const auto next = std::next(std::find(all.begin(), all.end(), id));
        if (next == all.end() ? std::find(siblings.begin(), siblings.end(), before) == siblings.end() : *next == before) return false;
    }
    pins.at(id).position = PositionFor(pins, siblings, before);
    pins.at(id).parent = parent;
    for (size_t i = from; i < to; ++i) pins.at(placed[i].id).space = SavedSpace(spaces, space);
    return pins != old;
}

PinList RemovePin(PinMap& pins, const std::vector<SpaceEntry>& spaces, const std::string& id)
{
    PinList removed;
    const auto placed = PlacePins(pins, spaces);
    const auto [from, to] = Range(placed, id);
    for (size_t i = from; i < to; ++i) {
        const auto found = pins.find(placed[i].id);
        removed.emplace_back(found->first, std::move(found->second));
        pins.erase(found);
    }
    return removed;
}

PinList UngroupPin(PinMap& pins, const std::vector<SpaceEntry>& spaces, const std::string& id)
{
    const auto placed = PlacePins(pins, spaces);
    const auto* folder = Find(placed, id);
    if (!folder || !pins.at(id).folder) return {};
    std::vector<std::string> order;
    for (const auto& sibling : Siblings(placed, folder->space, folder->parent)) {
        if (sibling != id) { order.push_back(sibling); continue; }
        for (const auto& inner : Siblings(placed, folder->space, id)) order.push_back(inner);
    }
    PinList before { { id, pins.at(id) } };
    pins.erase(id);
    for (size_t i = 0; i < order.size(); ++i) {
        auto& pin = pins.at(order[i]);
        auto changed = pin;
        changed.position = int64_t(i) * kStep;
        if (changed.parent == id) changed.parent = folder->parent;
        if (changed == pin) continue;
        before.emplace_back(order[i], pin);
        pin = std::move(changed);
    }
    return before;
}

bool RestorePins(PinMap& pins, const PinList& before)
{
    bool changed = false;
    for (const auto& [id, pin] : before) {
        const auto found = pins.find(id);
        if (found != pins.end() ? found->second == pin : pins.size() >= kMaxPins) continue;
        pins[id] = pin;
        changed = true;
    }
    return changed;
}

void NormalizePins(PinMap& pins)
{
    std::erase_if(pins, [](auto& entry) { return !ValidID(entry.first) || !Clean(entry.second); });
    while (pins.size() > kMaxPins) pins.erase(std::prev(pins.end()));
}

bool MakePins(Profile& profile, const ContainerName& name)
{
    if (profile.pinsKept) return false;
    profile.pinsKept = true;
    profile.pinsJoined = false;
    profile.pins.clear();
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    const auto makeID = [](const nlohmann::json& content) {
        return sync::Hash(content.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace)).substr(0, 32);
    };
    int64_t position = 0;
    for (auto& window : profile.windows) {
        // Copies are counted in one window: the same pin in two is one.
        std::map<std::string, int> copies;
        std::map<std::pair<uint32_t, std::string>, std::string> folders;
        window.pinIDs.assign(window.pinned, "");
        for (size_t i = 0; i < window.pinned; ++i) {
            Pin pin;
            pin.url = window.PinTarget(i).empty() ? window.tabs[i].url : window.PinTarget(i);
            pin.title = window.PinTitle(i);
            pin.pageTitle = window.tabs[i].title;
            const auto container = i < window.containers.size() ? window.containers[i] : 0;
            if (container && name) pin.container = name(container);
            const auto showing = std::count_if(spaces.begin(), spaces.end(), [&](const SpaceEntry& space) { return space.container == container; });
            pin.space = kFavorites;
            if (spaces.size() > 1 && showing == 1)
                pin.space = std::find_if(spaces.begin(), spaces.end(), [&](const SpaceEntry& space) { return space.container == container; })->id;
            if (!Clean(pin)) continue; // no address to come back to
            const auto number = i < window.pinFolderOf.size() ? window.pinFolderOf[i] : 0;
            if (number && number <= window.pinFolders.size()) {
                auto& folder = folders[{ number, pin.space }];
                if (folder.empty()) {
                    const auto& old = window.pinFolders[number - 1];
                    Pin made;
                    made.folder = true;
                    made.title = old.title;
                    made.icon = old.icon;
                    made.color = old.color;
                    made.space = pin.space;
                    Clean(made);
                    const auto what = nlohmann::json::array({ "folder", made.space, made.title }).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
                    const auto id = makeID({ what, copies[what]++ });
                    if (!profile.pins.contains(id)) {
                        if (profile.pins.size() >= kMaxPins) continue;
                        made.position = position += kStep;
                        profile.pins[id] = std::move(made);
                    }
                    folder = id;
                }
                pin.parent = folder;
            }
            const auto what = nlohmann::json::array({ "page", pin.space, pin.parent, pin.url, pin.container }).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
            const auto id = makeID({ what, copies[what]++ });
            if (!profile.pins.contains(id)) {
                if (profile.pins.size() >= kMaxPins) continue;
                pin.position = position += kStep;
                profile.pins[id] = std::move(pin);
            }
            window.pinIDs[i] = id;
        }
    }
    return true;
}

void FitPins(WindowSession& window, const PinMap& pins, const std::vector<SpaceEntry>& spaces, const ContainerNumber& number)
{
    constexpr size_t kNew = SIZE_MAX;
    window.pinned = std::min(window.pinned, window.tabs.size());
    const auto placed = PlacePins(pins, spaces);
    std::map<std::string, size_t> open;
    for (size_t i = 0; i < window.pinned && i < window.pinIDs.size(); ++i)
        if (!window.pinIDs[i].empty()) open.emplace(window.pinIDs[i], i);
    std::vector<size_t> from;       // each new tab's old place
    std::vector<const PlacedPin*> pages;
    std::set<size_t> used;
    for (const auto& pin : placed) {
        if (pins.at(pin.id).folder) continue;
        const auto found = open.find(pin.id);
        from.push_back(found == open.end() ? kNew : found->second);
        if (found != open.end()) used.insert(found->second);
        pages.push_back(&pin);
    }
    for (size_t i = 0; i < window.pinned; ++i) {
        if (used.contains(i)) continue;
        // Removed elsewhere: a page the user went on to stays open.
        const bool known = i < window.pinIDs.size() && !window.pinIDs[i].empty();
        if (!known || window.tabs[i].url != window.PinTarget(i)) from.push_back(i);
    }
    for (size_t i = window.pinned; i < window.tabs.size(); ++i) from.push_back(i);

    std::map<size_t, size_t> now;
    for (size_t i = 0; i < from.size(); ++i) if (from[i] != kNew) now[from[i]] = i;
    WindowSession old = std::move(window);
    window = old;
    const auto take = [&](const auto& list, const auto& none) {
        auto result = list;
        result.clear();
        if (list.empty()) return result;
        for (const auto place : from) result.push_back(place != kNew && place < list.size() ? list[place] : none);
        return result;
    };
    window.tabs = take(old.tabs, PageRecord {});
    if (window.tabs.size() != from.size()) window.tabs.assign(from.size(), PageRecord {});
    window.lastUsed = take(old.lastUsed, int64_t(0));
    window.tabGroups = take(old.tabGroups, uint32_t(0));
    window.tabValues = take(old.tabValues, std::string());
    window.containers = take(old.containers, uint32_t(0));
    window.tabSpaces = take(old.tabSpaces, std::string());
    window.pinned = pages.size();
    window.pinIDs.clear();
    window.pinTargets.clear();
    window.pinTitles.clear();
    window.pinFolders.clear();
    window.pinFolderOf.clear();
    std::map<std::string, uint32_t> folders;
    for (size_t i = 0; i < pages.size(); ++i) {
        const auto& pin = pins.at(pages[i]->id);
        window.pinIDs.push_back(pages[i]->id);
        window.pinTargets.push_back(pin.url);
        window.pinTitles.push_back(pin.title);
        // Older versions know folders of one level.
        uint32_t folder = 0;
        if (!pages[i]->parent.empty()) {
            auto& known = folders[pages[i]->parent];
            if (!known) {
                const auto& around = pins.at(pages[i]->parent);
                std::string title;
                for (auto step = pages[i]->parent; !step.empty(); step = Find(placed, step)->parent)
                    title = title.empty() ? PinLabel(pins.at(step)) : PinLabel(pins.at(step)) + " / " + title;
                window.pinFolders.push_back({ CleanTabName(title), around.icon, around.color });
                known = uint32_t(window.pinFolders.size());
            }
            folder = known;
        }
        window.pinFolderOf.push_back(folder);
        if (i < window.tabGroups.size()) window.tabGroups[i] = 0;
        if (from[i] != kNew) continue;
        window.tabs[i] = PageRecord { pin.url, pin.pageTitle };
        if (const auto container = pin.container.empty() || !number ? 0 : number(pin.container)) {
            window.containers.resize(window.tabs.size());
            window.containers[i] = container;
        }
    }
    if (window.pinFolders.empty()) window.pinFolderOf.clear();
    // Whatever names tabs by their place.
    std::vector<uint32_t> hidden;
    for (const auto place : old.hiddenTabs) if (const auto at = now.find(place); at != now.end()) hidden.push_back(uint32_t(at->second));
    window.hiddenTabs = std::move(hidden);
    window.tilings.clear();
    for (auto tiling : old.tilings) {
        bool whole = true;
        const auto move = [&](auto& place) {
            const auto at = now.find(size_t(place));
            if (at == now.end()) whole = false;
            else place = std::remove_reference_t<decltype(place)>(at->second);
        };
        for (auto& line : tiling.lines) for (auto& place : line) move(place);
        if (tiling.leader >= 0) move(tiling.leader);
        if (tiling.follower >= 0) move(tiling.follower);
        if (whole) window.tilings.push_back(std::move(tiling));
    }
    window.selected = 0;
    if (!now.empty()) {
        auto at = now.lower_bound(old.selected);
        if (at == now.end()) --at;
        window.selected = at->second;
    }
}

bool PinPlan::Empty(const std::vector<std::pair<int64_t, std::string>>& have) const
{
    return gone.empty() && missing.empty()
        && std::equal(order.begin(), order.end(), have.begin(), have.end(), [](const std::string& id, const auto& tab) { return id == tab.second; });
}

PinPlan PlanPins(const PinMap& pins, const std::vector<PlacedPin>& placed, const std::vector<std::pair<int64_t, std::string>>& have)
{
    PinPlan plan;
    std::set<std::string> pages, open;
    for (const auto& pin : placed) if (!pins.at(pin.id).folder) pages.insert(pin.id), plan.order.push_back(pin.id);
    for (const auto& [tab, id] : have) if (!pages.contains(id) || !open.insert(id).second) plan.gone.push_back(tab);
    for (const auto& id : plan.order) if (!open.contains(id)) plan.missing.push_back(id);
    return plan;
}
}
