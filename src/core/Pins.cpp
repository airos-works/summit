#include "Pins.h"
#include "Address.h"
#include "ContainerRules.h"
#include "Profile.h"
#include "SyncVault.h"
#include "TabHygiene.h"
#include "TabOrganizer.h"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>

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
    // The address is no title: the page's own comes later (TitlePin).
    if (pin.pageTitle == pin.url) pin.pageTitle.clear();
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
// Where a pinned tab was shown before there were favourites: in every space
// with its container.
std::string SpaceShowing(const std::vector<SpaceEntry>& spaces, uint32_t container)
{
    const auto shows = [&](const SpaceEntry& space) { return space.container == container; };
    if (spaces.size() < 2 || std::count_if(spaces.begin(), spaces.end(), shows) != 1) return kFavorites;
    return std::find_if(spaces.begin(), spaces.end(), shows)->id;
}
// Names of folders for versions without the profile's pins (KeepForOlder). In
// front of the sign is one that is not seen (U+200C, the one of them that
// CleanTabName keeps in all versions): a name with a sign that a person typed
// is just a name.
constexpr std::string_view kInFolder = " \u200C\u203A ", kInSpace = " \u200C\u00BB";
std::string WithoutMarks(std::string name)
{
    for (const auto sign : { std::string_view("\u200C\u203A"), std::string_view("\u200C\u00BB") })
        for (size_t at; (at = name.find(sign)) != name.npos;) name.erase(at, std::string_view("\u200C").size());
    return name;
}
constexpr size_t kOlderFolders = 512; // more than these they read as none
// Spaces by a name each, as two can have the same.
std::map<std::string, std::string> SpaceNames(const std::vector<SpaceEntry>& spaces)
{
    std::map<std::string, std::string> names { { "Favorites", kFavorites } };
    for (const auto& space : spaces) {
        const auto name = WithoutMarks(CleanTabName(space.space.name));
        auto own = name;
        for (int number = 2; names.contains(own); ++number) own = name + " " + std::to_string(number);
        names[own] = space.id;
    }
    return names;
}
// The space such a name says (empty: none), and the folders, outermost first.
std::pair<std::string, std::vector<std::string>> ReadFolderName(const std::map<std::string, std::string>& spaces, std::string_view title)
{
    std::string space;
    std::vector<std::string> path;
    const auto add = [&](std::string_view name) {
        // What is left of a mark where a long name was cut.
        if (auto clean = CleanTabName(WithoutMarks(std::string(name))); int(path.size()) < kMaxPinDepth && !clean.empty() && clean != "\u200C") path.push_back(std::move(clean));
    };
    if (const auto mark = title.find(kInSpace); mark != title.npos) {
        const auto named = spaces.find(std::string(title.substr(0, mark)));
        // Its space was renamed or deleted meanwhile: a folder with its name.
        if (named != spaces.end()) space = named->second;
        else add(title.substr(0, mark));
        title.remove_prefix(mark + kInSpace.size());
    }
    for (size_t at; (at = title.find(kInFolder)) != title.npos; title.remove_prefix(at + kInFolder.size())) add(title.substr(0, at));
    add(title);
    return { space, path };
}
const PlacedPin* Find(const std::vector<PlacedPin>& placed, const std::string& id)
{
    for (const auto& pin : placed) if (pin.id == id) return &pin;
    return nullptr;
}
// The pin of a page, one with its name first, that is none of those taken.
std::string SamePage(const PinMap& pins, const std::vector<PlacedPin>& placed, const Pin& wanted, const std::set<std::string>& taken)
{
    std::string found;
    for (const auto& entry : placed) {
        const auto& pin = pins.at(entry.id);
        if (pin.folder || pin.url != wanted.url || pin.container != wanted.container || taken.contains(entry.id)) continue;
        if (pin.title == wanted.title) return entry.id;
        if (found.empty()) found = entry.id;
    }
    return found;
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
            placed.push_back({ id, space, parent, level, pins.at(id) });
            if (placed.back().pin.folder) self(self, space, id, level + 1);
        }
    };
    add(add, kFavorites, "", 0);
    if (spaces.empty()) add(add, "", "", 0);
    for (const auto& entry : spaces) add(add, entry.id, "", 0);
    return placed;
}

std::vector<PlacedPin> PinRows(const std::vector<PlacedPin>& placed, const std::string& space, const std::set<std::string>& closed, const std::string& selected)
{
    std::vector<PlacedPin> rows;
    int hidden = INT_MAX; // deeper than this is in a closed folder
    for (const auto& pin : placed) {
        if (pin.space != space) continue;
        if (pin.depth > hidden) {
            if (selected.empty() || pin.id != selected) continue;
            rows.push_back(pin);
            rows.back().depth = hidden + 1;
            continue;
        }
        hidden = closed.contains(pin.id) ? pin.depth : INT_MAX;
        rows.push_back(pin);
    }
    return rows;
}

bool LeftPin(std::string_view pin, std::string_view page)
{
    struct Place {
        std::string path, route;
        std::vector<std::string> query;
    };
    const auto place = [](std::string_view url) {
        Place place { DuplicateKey(url), {}, {} };
        auto& path = place.path;
        if (const auto hash = path.find('#'); hash != path.npos) {
            place.route = path.substr(hash);
            path.resize(hash);
        }
        if (const auto mark = path.find('?'); mark != path.npos) {
            for (size_t at = mark + 1; at < path.size();) {
                const auto end = std::min(path.find('&', at), path.size());
                if (end > at) place.query.push_back(path.substr(at, end - at));
                at = end + 1;
            }
            path.resize(mark);
        }
        if (path.starts_with("http://")) path.erase(0, 7);
        else if (path.starts_with("https://")) path.erase(0, 8);
        else return place;
        if (path.starts_with("www.")) path.erase(0, 4);
        while (path.ends_with('/')) path.pop_back();
        return place;
    };
    const auto from = place(pin), to = place(page);
    if (from.path.empty() || to.path.empty()) return false; // no pin, or nothing loaded yet
    return from.path != to.path || (!from.route.empty() && from.route != to.route)
        || !std::all_of(from.query.begin(), from.query.end(), [&](const auto& part) {
            return std::find(to.query.begin(), to.query.end(), part) != to.query.end();
        });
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

std::string PinFolderSays(const std::string& title, size_t pages)
{
    return (title.empty() ? "Folder" : title + ", folder") + (pages ? ", " + std::to_string(pages) + (pages == 1 ? " tab" : " tabs") : ", empty");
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

ManyPins::ManyPins(PinMap& pins, const std::vector<SpaceEntry>& spaces) : fPins(pins), fSpaces(spaces)
{
    for (const auto& placed : PlacePins(pins, spaces)) {
        const auto& pin = pins.at(placed.id);
        if (pin.folder) fFolders[placed.id] = { placed.space, placed.depth };
        fLast[{ placed.space, placed.parent }] = pin.position;
    }
}
bool ManyPins::Add(const std::string& id, Pin pin)
{
    if (fPins.size() >= kMaxPins || !ValidID(id) || fPins.contains(id) || !Clean(pin)) return false;
    const auto space = SpaceOf(fSpaces, pin.space);
    int depth = 0;
    if (!pin.parent.empty()) {
        const auto folder = fFolders.find(pin.parent);
        if (folder == fFolders.end() || folder->second.space != space || folder->second.depth >= kMaxPinDepth) return false;
        depth = folder->second.depth + 1;
    }
    const auto last = fLast.find({ space, pin.parent });
    pin.space = SavedSpace(fSpaces, pin.space);
    pin.position = last == fLast.end() ? 0 : std::min(last->second + kStep, kMaxPosition);
    fLast[{ space, pin.parent }] = pin.position;
    if (pin.folder) fFolders[id] = { space, depth };
    fPins[id] = std::move(pin);
    return true;
}

bool TitlePin(PinMap& pins, const std::string& id, const std::string& url, const std::string& title, int httpStatus)
{
    if (httpStatus >= 400) return false;
    const auto found = pins.find(id);
    if (found == pins.end() || found->second.folder || !found->second.pageTitle.empty() || found->second.url != url) return false;
    found->second.pageTitle = title;
    return Clean(found->second) && !found->second.pageTitle.empty();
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

std::optional<PinDrop> PinDropAt(const std::vector<PinRowShape>& rows, size_t row, double share, int dragged)
{
    PinDrop drop;
    if (row >= rows.size()) {
        // Below them all: the last at the top.
        drop.line = rows.size();
        return drop;
    }
    const auto parentOf = [&](size_t of) {
        for (size_t i = of; i-- > 0;) if (rows[i].folder && rows[i].depth < rows[of].depth) return int(i);
        return -1;
    };
    // The first row after this one and what is in it.
    const auto pastOf = [&](size_t of) {
        size_t next = of + 1;
        while (next < rows.size() && rows[next].depth > rows[of].depth) ++next;
        return next;
    };
    const auto& over = rows[row];
    drop.depth = over.depth;
    drop.parent = parentOf(row);
    if (over.folder && share >= 0.25 && share < 0.75) {
        drop.into = true;
        drop.parent = int(row);
        drop.depth = over.depth + 1;
        drop.line = pastOf(row);
    } else if (share < 0.5) {
        drop.before = int(row);
        drop.line = row;
    } else if (over.folder && !over.closed && row + 1 < rows.size() && rows[row + 1].depth > over.depth) {
        // Below an open folder's row: the first in it.
        drop.parent = int(row);
        drop.before = int(row) + 1;
        drop.line = row + 1;
        drop.depth = over.depth + 1;
    } else {
        const size_t next = pastOf(row);
        drop.line = next;
        if (next < rows.size() && rows[next].depth == over.depth) drop.before = int(next);
    }
    if (dragged >= 0 && size_t(dragged) < rows.size()) {
        const int past = int(pastOf(size_t(dragged)));
        if (drop.parent >= dragged && drop.parent < past) return std::nullopt;
    }
    return drop;
}

bool ShiftPin(PinMap& pins, const std::vector<SpaceEntry>& spaces, const std::string& id, bool down)
{
    const auto placed = PlacePins(pins, spaces);
    const auto* place = Find(placed, id);
    if (!place) return false;
    const auto all = Siblings(placed, place->space, place->parent);
    const size_t at = std::find(all.begin(), all.end(), id) - all.begin();
    if (down ? at + 1 >= all.size() : at == 0) return false;
    const std::string before = !down ? all[at - 1] : at + 2 < all.size() ? all[at + 2] : std::string();
    return MovePin(pins, spaces, id, place->space, place->parent, before);
}

void AddPinChange(PinChange& change, const PinMap& before, const PinMap& after)
{
    const auto note = [&](const std::string& id, const Pin* was, const Pin* is) {
        if (was && is && *was == *is) return;
        auto [entry, first] = change.try_emplace(id);
        if (first && was) entry->second.first = *was;
        entry->second.second = is ? std::optional(*is) : std::nullopt;
    };
    for (const auto& [id, pin] : before) {
        const auto found = after.find(id);
        note(id, &pin, found == after.end() ? nullptr : &found->second);
    }
    for (const auto& [id, pin] : after) if (!before.contains(id)) note(id, nullptr, &pin);
}

bool StepPinChange(PinMap& pins, const PinChange& change, bool redo)
{
    bool changed = false;
    for (const auto& [id, both] : change) {
        const auto& from = redo ? both.first : both.second;
        const auto& to = redo ? both.second : both.first;
        const auto found = pins.find(id);
        const bool there = found != pins.end();
        if (from == to || there != from.has_value()) continue;
        // Nobody chose the page's title: it may have come since.
        const std::string titled = there ? found->second.pageTitle : std::string();
        if (there) {
            auto same = *from;
            same.pageTitle = titled;
            if (found->second != same) continue;
        }
        if (!to) pins.erase(found);
        else if (there || pins.size() < kMaxPins) {
            const bool late = there && from->pageTitle != titled;
            auto& pin = pins[id] = *to;
            if (late && pin.url == from->url) pin.pageTitle = titled;
        } else continue;
        changed = true;
    }
    return changed;
}

void NormalizePins(PinMap& pins)
{
    std::erase_if(pins, [](auto& entry) { return !ValidID(entry.first) || !Clean(entry.second); });
    while (pins.size() > kMaxPins) pins.erase(std::prev(pins.end()));
}

bool PinsWanted()
{
    static const bool wanted = [] {
        const char* value = std::getenv("SUMMIT_PINS");
        return !value || std::string_view(value) != "0";
    }();
    return wanted;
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
    const auto names = SpaceNames(spaces);
    int64_t position = 0;
    for (auto& window : profile.windows) {
        // Copies are counted in one window: the same pin in two is one.
        std::map<std::string, int> copies;
        // By space and path: their ids, and which of the window's they are.
        std::map<std::pair<std::string, std::vector<std::string>>, std::vector<std::pair<std::string, uint32_t>>> folders;
        window.pinIDs.assign(window.pinned, "");
        for (size_t i = 0; i < window.pinned; ++i) {
            Pin pin;
            pin.url = window.PinTarget(i).empty() ? window.tabs[i].url : window.PinTarget(i);
            pin.title = window.PinTitle(i);
            pin.pageTitle = window.tabs[i].title;
            const auto container = i < window.containers.size() ? window.containers[i] : 0;
            if (container && name) pin.container = name(container);
            pin.space = SpaceShowing(spaces, container);
            if (!Clean(pin)) continue; // no address to come back to
            const auto number = i < window.pinFolderOf.size() ? window.pinFolderOf[i] : 0;
            if (number && number <= window.pinFolders.size()) {
                const auto& old = window.pinFolders[number - 1];
                auto [space, path] = ReadFolderName(names, old.title);
                // One without a name stays a folder.
                if (path.empty() && space.empty()) path.push_back(old.title);
                if (!space.empty()) pin.space = space;
                std::vector<std::string> walked;
                bool full = false;
                for (size_t depth = 0; depth < path.size() && !full; ++depth) {
                    walked.push_back(path[depth]);
                    const bool own = depth + 1 == path.size();
                    // Two folders of the same name stay two; one that was
                    // made only for what is in it is the one that comes later.
                    auto& known = folders[{ pin.space, walked }];
                    auto found = std::find_if(known.begin(), known.end(), [&](const auto& folder) { return !own || !folder.second || folder.second == number; });
                    if (found == known.end()) {
                        Pin made;
                        made.folder = true;
                        made.title = path[depth];
                        made.space = pin.space;
                        made.parent = pin.parent;
                        Clean(made);
                        auto content = nlohmann::json::array({ "folder", made.space, made.title });
                        if (!made.parent.empty()) content.push_back(made.parent);
                        const auto what = content.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
                        const auto id = makeID({ what, copies[what]++ });
                        if (!profile.pins.contains(id)) {
                            if (profile.pins.size() >= kMaxPins) { full = true; break; }
                            made.position = position += kStep;
                            profile.pins[id] = std::move(made);
                        }
                        known.emplace_back(id, 0);
                        found = std::prev(known.end());
                    }
                    if (own && !found->second) {
                        found->second = number;
                        auto& folder = profile.pins.at(found->first);
                        if (folder.icon.empty()) folder.icon = CleanTabIcon(old.icon);
                        if (folder.color.empty() && ValidSpaceColor(old.color)) folder.color = old.color;
                    }
                    pin.parent = found->first;
                }
                if (full) continue;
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

bool AdoptPins(PinMap& pins, const std::vector<SpaceEntry>& spaces, WindowSession& window, const ContainerName& name, bool add)
{
    const size_t count = std::min(window.pinned, window.tabs.size());
    window.pinIDs.resize(count);
    std::set<std::string> taken(window.pinIDs.begin(), window.pinIDs.end());
    std::vector<PlacedPin> placed;
    bool added = false;
    for (size_t i = 0; i < count; ++i) {
        if (!window.pinIDs[i].empty()) continue;
        if (placed.empty()) placed = PlacePins(pins, spaces);
        Pin wanted;
        wanted.url = window.PinTarget(i).empty() ? window.tabs[i].url : window.PinTarget(i);
        const auto container = i < window.containers.size() ? window.containers[i] : 0;
        if (container && name) wanted.container = name(container);
        wanted.title = window.PinTitle(i);
        if (!Clean(wanted)) continue;
        window.pinIDs[i] = SamePage(pins, placed, wanted, taken);
        if (window.pinIDs[i].empty() && add) {
            wanted.pageTitle = window.tabs[i].title;
            wanted.space = SpaceShowing(spaces, container);
            window.pinIDs[i] = AddPin(pins, spaces, std::move(wanted));
            added |= !window.pinIDs[i].empty();
        }
        taken.insert(window.pinIDs[i]);
    }
    return added;
}

bool NoteContainerNames(std::map<std::string, uint32_t>& earlier, const ContainerNames& before, const ContainerNames& now)
{
    const auto was = earlier;
    if (!before.empty())
        // One that is new has nothing of an older one with its number.
        std::erase_if(earlier, [&](const auto& entry) { return !before.contains(entry.second) || !now.contains(entry.second); });
    for (const auto& [id, name] : before)
        if (const auto found = now.find(id); found != now.end() && found->second != name) earlier[name] = id;
    for (const auto& [id, name] : now) earlier.erase(name);
    return earlier != was;
}

uint32_t ContainerNamed(const std::string& name, const ContainerNames& names, const std::map<std::string, uint32_t>& earlier)
{
    if (name.empty()) return 0;
    for (const auto& [id, each] : names)
        if (each == name) return id;
    const auto found = earlier.find(name);
    return found != earlier.end() && names.contains(found->second) ? found->second : 0;
}

uint32_t ContainerOfPin(const std::string& id, const Pin& pin, const std::map<std::string, std::string>& withoutContainer, const ContainerNumber& number)
{
    if (pin.folder || pin.container.empty()) return 0;
    if (const auto answer = withoutContainer.find(id); answer != withoutContainer.end() && answer->second == pin.container) return 0;
    if (const auto container = number ? number(pin.container) : 0) return container;
    // Only a web page has anything to do with cookies.
    return WebActionURL(pin.url).empty() ? 0 : kUnknownContainer;
}

uint32_t ContainerOfPinTab(uint32_t container, bool gone, const Pin& pin, uint32_t ofPin)
{
    return !pin.container.empty() && (gone || ofPin == kUnknownContainer) ? ofPin : container;
}

bool OpenPinWithoutContainer(Profile& profile, const std::string& id)
{
    const auto pin = profile.pins.find(id);
    if (pin == profile.pins.end() || pin->second.container.empty()) return false;
    // Those of pins that are gone go with it.
    std::erase_if(profile.pinsWithoutContainer, [&](const auto& answer) { return !profile.pins.contains(answer.first); });
    auto& answer = profile.pinsWithoutContainer[id];
    return std::exchange(answer, pin->second.container) != pin->second.container;
}

bool ForgetPinAnswer(Profile& profile, const std::string& id)
{
    return profile.pinsWithoutContainer.erase(id);
}

std::string PinOfClosed(const PinMap& pins, const std::vector<SpaceEntry>& spaces, const ClosedPlace& place, const ContainerName& name,
    const std::set<std::string>& open)
{
    if (!place.pinned) return {};
    Pin wanted;
    wanted.url = place.pinTarget;
    wanted.title = place.pinTitle;
    if (place.container && name) wanted.container = name(place.container);
    return Clean(wanted) ? SamePage(pins, PlacePins(pins, spaces), wanted, open) : std::string();
}

void KeepForOlder(WindowSession& window, const PinMap& pins, const std::vector<SpaceEntry>& spaces, const ContainerNumber& number)
{
    const auto placed = PlacePins(pins, spaces);
    std::map<std::string, const PlacedPin*> places;
    for (const auto& pin : placed) places[pin.id] = &pin;
    std::map<std::string, std::string> names;
    for (const auto& [name, id] : SpaceNames(spaces)) names[id] = name;
    // Folders with a pin that MakePins() would put in another space say theirs.
    const auto said = [&](const PlacedPin& place) {
        const auto& container = pins.at(place.id).container;
        return SpaceShowing(spaces, container.empty() || !number ? 0 : number(container)) == place.space;
    };
    std::set<std::string> unsaid;
    const size_t count = std::min(window.pinned, window.pinIDs.size());
    const auto placeOf = [&](size_t i) -> const PlacedPin* {
        const auto found = places.find(window.pinIDs[i]);
        return found == places.end() || pins.at(found->first).folder ? nullptr : found->second;
    };
    for (size_t i = 0; i < count; ++i)
        if (const auto* place = placeOf(i); place && !said(*place)) unsaid.insert(place->parent.empty() ? place->space : place->parent);

    auto targets = std::exchange(window.pinTargets, {});
    auto titles = std::exchange(window.pinTitles, {});
    targets.resize(window.pinned);
    titles.resize(window.pinned);
    window.pinFolders.clear();
    window.pinFolderOf.clear();
    std::map<std::string, uint32_t> folders; // by a folder's id, or a space's for its top
    for (size_t i = 0; i < window.pinned; ++i) {
        const auto* place = i < count ? placeOf(i) : nullptr;
        if (!place) { // a pin of a page that is kept nowhere: as it was
            window.pinTargets.push_back(std::move(targets[i]));
            window.pinTitles.push_back(std::move(titles[i]));
            window.pinFolderOf.push_back(0);
            continue;
        }
        const auto& pin = pins.at(place->id);
        window.pinTargets.push_back(pin.url);
        window.pinTitles.push_back(pin.title);
        const bool top = place->parent.empty();
        const auto key = top ? place->space : place->parent;
        if (top && said(*place)) { window.pinFolderOf.push_back(0); continue; }
        auto& folder = folders[key];
        if (!folder && window.pinFolders.size() < kOlderFolders) {
            WindowSession::PinFolder made;
            for (auto step = place->parent; !step.empty(); step = places.at(step)->parent)
                made.title = WithoutMarks(PinLabel(pins.at(step))) + (made.title.empty() ? "" : std::string(kInFolder)) + made.title;
            if (unsaid.contains(key)) made.title = names[place->space] + std::string(kInSpace) + (made.title.empty() ? "" : " ") + made.title;
            made.title = CleanTabName(made.title);
            if (!top) made.icon = pins.at(key).icon, made.color = pins.at(key).color;
            window.pinFolders.push_back(std::move(made));
            folder = uint32_t(window.pinFolders.size());
        }
        window.pinFolderOf.push_back(folder);
    }
    if (window.pinFolders.empty()) window.pinFolderOf.clear();
}

namespace {
constexpr size_t kNew = SIZE_MAX;
// Makes the window's tabs those named by their old places (kNew: an empty
// one), with all that goes by a tab's place.
void Arrange(WindowSession& window, const std::vector<size_t>& from)
{
    std::map<size_t, size_t> now;
    for (size_t i = 0; i < from.size(); ++i) if (from[i] != kNew) now[from[i]] = i;
    const WindowSession old = window;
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
// The place in the window of each pin that has a tab there.
std::map<std::string, size_t> PinPlaces(const WindowSession& window)
{
    std::map<std::string, size_t> places;
    for (size_t i = 0; i < std::min(window.pinned, window.pinIDs.size()); ++i)
        if (!window.pinIDs[i].empty()) places.emplace(window.pinIDs[i], i);
    return places;
}
}

void FitPins(WindowSession& window, const PinMap& pins, const std::vector<SpaceEntry>& spaces, const ContainerNumber& number, size_t limit)
{
    window.pinned = std::min(window.pinned, window.tabs.size());
    const auto placed = PlacePins(pins, spaces);
    const auto open = PinPlaces(window);
    std::set<size_t> used;
    for (const auto& pin : placed)
        if (const auto found = open.find(pin.id); found != open.end() && !pins.at(pin.id).folder) used.insert(found->second);
    std::vector<size_t> others;
    for (size_t i = 0; i < window.pinned; ++i) {
        if (used.contains(i)) continue;
        // Removed elsewhere: a page the user went on to stays open.
        const bool known = i < window.pinIDs.size() && !window.pinIDs[i].empty();
        if (!known || window.tabs[i].url != window.PinTarget(i)) others.push_back(i);
    }
    for (size_t i = window.pinned; i < window.tabs.size(); ++i) others.push_back(i);
    // The tabs that are there go before pins without one.
    size_t room = limit - std::min(limit, others.size() + used.size());
    std::vector<size_t> from; // each new tab's old place
    std::vector<const PlacedPin*> pages;
    for (const auto& pin : placed) {
        if (pins.at(pin.id).folder) continue;
        const auto found = open.find(pin.id);
        if (found == open.end() && !room) continue;
        if (found == open.end()) --room;
        from.push_back(found == open.end() ? kNew : found->second);
        pages.push_back(&pin);
    }
    from.insert(from.end(), others.begin(), others.end());
    Arrange(window, from);
    window.pinned = pages.size();
    window.pinIDs.clear();
    for (size_t i = 0; i < pages.size(); ++i) {
        const auto& pin = pins.at(pages[i]->id);
        window.pinIDs.push_back(pages[i]->id);
        if (i < window.tabGroups.size()) window.tabGroups[i] = 0;
        if (from[i] != kNew) continue;
        window.tabs[i] = PageRecord { pin.url, pin.pageTitle };
        if (const auto container = pin.container.empty() || !number ? 0 : number(pin.container)) {
            window.containers.resize(window.tabs.size());
            window.containers[i] = container;
        }
    }
    KeepForOlder(window, pins, spaces, number);
}

void LeaveUnusedPins(WindowSession& window, const PinMap& pins)
{
    window.pinned = std::min(window.pinned, window.tabs.size());
    window.pinIDs.resize(window.pinned);
    window.pinTargets.resize(window.pinned);
    window.pinTitles.resize(window.pinned);
    if (!window.pinFolderOf.empty()) window.pinFolderOf.resize(window.pinned);
    std::set<size_t> kept(window.hiddenTabs.begin(), window.hiddenTabs.end());
    kept.insert(window.selected);
    for (const auto& tiling : window.tilings) for (const auto& line : tiling.lines) kept.insert(line.begin(), line.end());
    std::vector<size_t> from;
    for (size_t i = 0; i < window.tabs.size(); ++i) {
        const auto pin = i < window.pinned && !kept.contains(i) ? pins.find(window.pinIDs[i]) : pins.end();
        PinnedTab tab;
        if (pin != pins.end()) {
            const auto& page = window.tabs[i];
            tab.atPin = page.url == pin->second.url;
            tab.history = !page.sessionState.empty();
            tab.ownLook = !page.tabName.empty() || !page.tabIcon.empty();
            tab.values = i < window.tabValues.size() && !window.tabValues[i].empty();
        }
        if (pin == pins.end() || !NeedsNoTab(tab)) from.push_back(i);
    }
    if (from.size() == window.tabs.size()) return;
    const auto keep = [&](auto& list) {
        auto old = std::move(list);
        list.clear();
        for (const auto place : from) if (place < old.size()) list.push_back(std::move(old[place]));
    };
    const auto pinned = size_t(std::count_if(from.begin(), from.end(), [&](size_t place) { return place < window.pinned; }));
    keep(window.pinIDs);
    keep(window.pinTargets);
    keep(window.pinTitles);
    keep(window.pinFolderOf);
    Arrange(window, from);
    window.pinned = pinned;
}

bool NeedsNoTab(const PinnedTab& tab)
{
    return tab.atPin && !tab.onScreen && !tab.loaded && !tab.history && !tab.ownLook && !tab.values && !tab.muted;
}

bool LoadPins(Profile& profile, const ContainerName& name)
{
    bool changed = MakePins(profile, name);
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    for (auto& window : profile.windows) {
        changed |= AdoptPins(profile.pins, spaces, window, name, true);
        LeaveUnusedPins(window, profile.pins);
    }
    return changed;
}

void WindowsForSaving(std::vector<WindowSession>& windows, const PinMap& pins, const std::vector<SpaceEntry>& spaces, const ContainerNumber& number)
{
    if (windows.empty()) return;
    std::set<std::string> left;
    for (const auto& [id, pin] : pins) if (!pin.folder) left.insert(id);
    for (auto& window : windows) {
        FitPins(window, pins, spaces, number, kOlderTabs);
        for (const auto& id : window.pinIDs) left.erase(id);
    }
    std::vector<std::string> order;
    if (!left.empty()) for (const auto& pin : PlacePins(pins, spaces)) if (left.contains(pin.id)) order.push_back(pin.id);
    for (size_t at = 0; at < order.size(); at += kOlderTabs) {
        WindowSession rest;
        rest.onlyPins = true;
        for (size_t i = at; i < std::min(order.size(), at + kOlderTabs); ++i) {
            const auto& pin = pins.at(order[i]);
            rest.pinIDs.push_back(order[i]);
            rest.tabs.push_back({ pin.url, pin.pageTitle });
            rest.containers.push_back(pin.container.empty() || !number ? 0 : number(pin.container));
        }
        rest.pinned = rest.tabs.size();
        KeepForOlder(rest, pins, spaces, number);
        windows.push_back(std::move(rest));
    }
}

PinPlan PlanPins(const PinMap& pins, const std::vector<PlacedPin>& placed, const std::vector<std::pair<int64_t, std::string>>& have)
{
    PinPlan plan;
    std::map<std::string, int64_t> open;
    const auto page = [&](const std::string& id) { const auto pin = pins.find(id); return pin != pins.end() && !pin->second.folder; };
    for (const auto& [tab, id] : have) if (!page(id) || !open.emplace(id, tab).second) plan.gone.push_back(tab);
    for (const auto& pin : placed) if (const auto tab = open.find(pin.id); tab != open.end()) plan.order.push_back(tab->second);
    plan.same = plan.gone.empty() && std::equal(plan.order.begin(), plan.order.end(), have.begin(), have.end(), [](int64_t tab, const auto& each) { return tab == each.first; });
    return plan;
}

bool ClosesWithPin(const GonePin& tab)
{
    return tab.atPin && !tab.onScreen && !tab.loaded;
}

std::string PinAfterClose(const std::vector<std::string>& shown, const std::vector<std::string>& used, const std::string& closed)
{
    for (const auto& pin : used)
        if (pin != closed && std::find(shown.begin(), shown.end(), pin) != shown.end()) return pin;
    if (shown.empty()) return {};
    const auto at = closed.empty() ? shown.end() : std::find(shown.begin(), shown.end(), closed);
    if (at == shown.end()) return shown.back();
    // Beside the one that was closed; that one itself when it is the only one.
    return at + 1 != shown.end() ? at[1] : at != shown.begin() ? at[-1] : *at;
}
}
