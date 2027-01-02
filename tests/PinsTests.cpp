// Pinned tabs of the profile (#1030): the rules of folders and spaces, how
// older profiles get them, how a window follows them, and what a profile
// that an older version saved in between does.
#include "core/Pins.h"
#include "core/Profile.h"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;
static unsigned checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::cerr << "Failed on line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

static Pin Page(const std::string& name, const std::string& space, const std::string& parent = {})
{
    Pin pin;
    pin.url = "https://" + name + ".test/";
    pin.pageTitle = name;
    pin.space = space;
    pin.parent = parent;
    return pin;
}
static Pin Folder(const std::string& name, const std::string& space, const std::string& parent = {})
{
    Pin pin;
    pin.folder = true;
    pin.title = name;
    pin.space = space;
    pin.parent = parent;
    return pin;
}
// "a (b c) d": a folder's name, then what is in it.
static std::string Shape(const PinMap& pins, const std::vector<SpaceEntry>& spaces, const std::string& space)
{
    std::string text;
    int depth = 0;
    for (const auto& row : PinRows(PlacePins(pins, spaces), space)) {
        for (; depth > row.depth; --depth) text += ')';
        if (!text.empty() && text.back() != '(') text += ' ';
        text += PinLabel(pins.at(row.id));
        if (pins.at(row.id).folder) { text += '('; ++depth; }
    }
    for (; depth; --depth) text += ')';
    return text;
}
static nlohmann::json Json(const Profile& profile) { return nlohmann::json::parse(profile.Serialize()); }
static Profile Read(const nlohmann::json& json)
{
    std::string error;
    auto profile = Profile::FromJSON(json, error);
    CHECK(error.empty());
    return profile;
}
// What the version before this one keeps of a file: nothing of the pins.
static Profile SavedByOlder(const Profile& profile)
{
    auto json = Json(profile);
    json.erase("pins");
    json.erase("pinsJoined");
    for (auto& window : json["windows"]) window.erase("pinIDs"), window.erase("onlyPins");
    return Read(json);
}

static void Editing()
{
    std::cout << std::unitbuf; // what was said is there after a crash
    SpaceMap map;
    std::string home;
    const auto work = AddSpace(map, "Work", "blue", "", &home);
    const auto spaces = OrderedSpaces(map, {});
    PinMap pins;
    const auto mail = AddPin(pins, spaces, Page("mail", kFavorites));
    const auto a = AddPin(pins, spaces, Page("a", work));
    const auto outer = AddPin(pins, spaces, Folder("Outer", work));
    const auto inner = AddPin(pins, spaces, Folder("Inner", work, outer));
    const auto b = AddPin(pins, spaces, Page("b", work, inner));
    const auto c = AddPin(pins, spaces, Page("c", work), a);
    CHECK(Shape(pins, spaces, work) == "c a Outer(Inner(b))" && Shape(pins, spaces, kFavorites) == "mail" && Shape(pins, spaces, home).empty());
    CHECK(PinRows(PlacePins(pins, spaces), work, { outer }).size() == 3 && PinRows(PlacePins(pins, spaces), work, { inner }).size() == 4);
    // The selected one stays in sight, below the folder that hides it.
    const auto rows = PinRows(PlacePins(pins, spaces), work, { outer }, b);
    CHECK(rows.size() == 4 && rows[2].id == outer && rows[3].id == b && rows[3].depth == 1);
    CHECK(PinRows(PlacePins(pins, spaces), work, { outer }, a).size() == 3 && PinRows(PlacePins(pins, spaces), work, {}, b)[4].depth == 2);
    CHECK(PinFolderSays("Reading", 3) == "Reading, folder, 3 tabs" && PinFolderSays("Reading", 1) == "Reading, folder, 1 tab" && PinFolderSays("", 0) == "Folder, empty");

    // Not allowed: a script, a folder of another space, a folder in itself.
    auto script = Page("x", work);
    script.url = "javascript:alert(1)";
    CHECK(AddPin(pins, spaces, script).empty());
    // A password in an address is not kept.
    auto secret = pins;
    script.url = "https://name:word@secret.test/a@b";
    CHECK(secret.at(AddPin(secret, spaces, script)).url == "https://secret.test/a@b");
    CHECK(AddPin(pins, spaces, Page("x", home, outer)).empty() && AddPin(pins, spaces, Page("x", work, a)).empty());
    CHECK(!MovePin(pins, spaces, outer, work, inner) && !MovePin(pins, spaces, outer, work, outer) && !MovePin(pins, spaces, "gone", work, ""));

    // Moving. To where it is already changes nothing, so nothing is synced.
    CHECK(!MovePin(pins, spaces, c, work, "", a) && !MovePin(pins, spaces, outer, work, ""));
    CHECK(MovePin(pins, spaces, c, work, "") && Shape(pins, spaces, work) == "a Outer(Inner(b)) c");
    CHECK(MovePin(pins, spaces, a, work, inner, b) && Shape(pins, spaces, work) == "Outer(Inner(a b)) c");
    CHECK(MovePin(pins, spaces, outer, home, "") && Shape(pins, spaces, home) == "Outer(Inner(a b))" && Shape(pins, spaces, work) == "c");
    CHECK(pins.at(b).space == home);
    CHECK(MovePin(pins, spaces, b, kFavorites, "", mail) && Shape(pins, spaces, kFavorites) == "b mail");
    const auto untouched = pins.at(c);
    for (int i = 0; i < 60; ++i) { // no room left between two: new numbers for the others
        CHECK(!AddPin(pins, spaces, Page("n" + std::to_string(i), kFavorites), mail).empty());
    }
    CHECK(Shape(pins, spaces, kFavorites).starts_with("b n0 n1 n2 ") && Shape(pins, spaces, kFavorites).ends_with(" n59 mail") && pins.at(c) == untouched);

    // Removing a folder removes what is in it; Undo brings it back as it was.
    const auto before = pins;
    auto removed = RemovePin(pins, spaces, outer);
    CHECK(removed.size() == 3 && pins.size() == before.size() - 3 && RestorePins(pins, removed) && pins == before && !RestorePins(pins, removed));
    removed = UngroupPin(pins, spaces, outer);
    CHECK(Shape(pins, spaces, home) == "Inner(a)" && RestorePins(pins, removed) && pins == before);
    CHECK(UngroupPin(pins, spaces, a).empty() && RemovePin(pins, spaces, "gone").empty());

    // How deep folders go, also when a folder with others in it moves.
    PinMap deep;
    std::string parent, first;
    for (int i = 0; i < kMaxPinDepth; ++i) {
        parent = AddPin(deep, spaces, Folder("f", work, parent));
        CHECK(!parent.empty());
        if (!i) first = parent;
    }
    CHECK(!AddPin(deep, spaces, Page("bottom", work, parent)).empty() && !AddPin(deep, spaces, Folder("g", work, parent)).empty());
    const auto above = AddPin(deep, spaces, Folder("above", work));
    CHECK(!CanMovePin(deep, spaces, first, work, above));
}

// Two devices can change folders at once: whatever comes out is shown whole
// and the same everywhere, and showing it changes nothing.
static void Damage()
{
    SpaceMap map;
    std::string home;
    const auto work = AddSpace(map, "Work", "", "", &home);
    const auto spaces = OrderedSpaces(map, {});
    PinMap pins;
    const auto a = AddPin(pins, spaces, Folder("a", work)), b = AddPin(pins, spaces, Folder("b", work));
    const auto page = AddPin(pins, spaces, Page("page", work, a));
    pins.at(a).parent = b;
    pins.at(b).parent = a;
    const auto circle = pins;
    CHECK(PlacePins(pins, spaces).size() == 3 && pins == circle);
    CHECK(Shape(pins, spaces, work) == (a < b ? "a(page b())" : "b(a(page))") || Shape(pins, spaces, work) == "a(b() page)");
    pins.at(a).parent = "0123456789abcdef0123456789abcdef";
    pins.erase(b);
    CHECK(Shape(pins, spaces, work) == "a(page)");
    pins.erase(a);
    CHECK(Shape(pins, spaces, work) == "page");
    pins.at(page).space = "gone";
    CHECK(Shape(pins, spaces, home) == "page"); // as the tabs of a deleted space
    // What a folder holds is where the folder is.
    const auto folder = AddPin(pins, spaces, Folder("f", work));
    pins.at(page).parent = folder;
    CHECK(Shape(pins, spaces, work) == "f(page)" && Shape(pins, spaces, home).empty());

    PinMap odd = pins;
    odd["BAD"] = Page("bad", work);
    odd[std::string(32, 'a')] = Pin {};
    NormalizePins(odd);
    CHECK(odd == pins);
}

// A profile from before: its windows' pinned tabs become favourites, those
// that one space showed alone become that space's.
static void Making()
{
    Profile profile;
    WindowSession one;
    one.tabs = { { "https://mail.test/inbox", "Inbox" }, { "https://a.test/", "A" }, { "https://b.test/", "B" }, { "file:///boot/home/x.html", "X" }, { "https://open.test/", "Open" } };
    one.pinned = 4;
    one.pinTargets = { "https://mail.test/", "https://a.test/", "https://b.test/", "" };
    one.pinTitles = { "Mail" };
    one.pinFolders = { { "Work", "W", "blue" } };
    one.pinFolderOf = { 0, 1, 1 };
    one.selected = 4;
    auto two = one;
    two.pinTitles.clear();
    profile.windows = { one, two };
    auto json = Json(profile);
    CHECK(!json.contains("pins") && !json.contains("pinsJoined")); // nothing is written before
    auto made = Read(json);
    CHECK(!made.pinsKept && MakePins(made, {}) && made.pinsKept && !made.pinsJoined && !MakePins(made, {}));
    const auto spaces = OrderedSpaces(made.spaces, made.spaceContainers);
    CHECK(Shape(made.pins, spaces, kFavorites) == "Mail Work(A B) X" && made.pins.size() == 5); // two windows, each pin once
    CHECK(made.windows[0].pinIDs == made.windows[1].pinIDs && made.windows[0].pinIDs.size() == 4);
    CHECK(std::count_if(made.pins.begin(), made.pins.end(), [](const auto& pin) { return PinTravels(pin.second); }) == 4);
    // Fitting changes nothing about a window that has them all.
    auto window = made.windows[0];
    FitPins(window, made.pins, spaces, {});
    CHECK(window.tabs == made.windows[0].tabs && window.selected == 4 && window.pinned == 4 && window.pinIDs == made.windows[0].pinIDs
        && window.pinFolders == one.pinFolders && window.pinFolderOf == std::vector<uint32_t>({ 0, 1, 1, 0 }));

    // The same on another device gives the same ids.
    auto other = Read(json);
    MakePins(other, {});
    CHECK(other.pins == made.pins);

    // This version again, then an older one, then this one: each pin once.
    auto back = Read(Json(made));
    CHECK(back.pins == made.pins && back.pinsKept && back.windows[0].pinIDs == made.windows[0].pinIDs);
    back.pinsJoined = true;
    auto again = SavedByOlder(back);
    CHECK(!again.pinsKept && !again.pinsJoined && again.pins.empty() && MakePins(again, {}));
    CHECK(again.pins == made.pins && !again.pinsJoined);

    // A pinned tab whose address has a password.
    Profile secret;
    WindowSession only;
    only.tabs = { { "https://name:word@secret.test/", "S" } };
    only.pinned = 1;
    secret.windows = { only };
    CHECK(MakePins(secret, {}) && secret.pins.size() == 1 && secret.Serialize().find("name:word") == std::string::npos);

    // A file that lost its pins alone, or has something else there.
    json = Json(made);
    json["pins"] = 3;
    CHECK(!Read(json).pinsKept);

    // Containers: one that a single space uses makes its pins that space's.
    Profile spaced;
    const auto work = AddSpace(spaced.spaces, "Work", "", "");
    const auto play = AddSpace(spaced.spaces, "Play", "", "");
    spaced.spaceContainers[work] = 5;
    WindowSession third;
    third.tabs = { { "https://w.test/", "W" }, { "https://h.test/", "H" }, { "https://n.test/", "N" } };
    third.pinned = 3;
    third.containers = { 5, 0, 9 };
    spaced.windows = { third };
    MakePins(spaced, [](uint32_t id) { return id == 5 ? "Office" : ""; });
    const auto list = OrderedSpaces(spaced.spaces, spaced.spaceContainers);
    CHECK(Shape(spaced.pins, list, work) == "W" && Shape(spaced.pins, list, kFavorites) == "H N" && Shape(spaced.pins, list, play).empty());
    for (const auto& [id, pin] : spaced.pins) CHECK(pin.container == (pin.pageTitle == "W" ? "Office" : ""));
}

// A window follows what other windows and devices did to the pins.
static void Fitting()
{
    const auto spaces = OrderedSpaces({}, {});
    PinMap pins;
    const auto a = AddPin(pins, spaces, Page("a", kFavorites)), b = AddPin(pins, spaces, Page("b", "")), c = AddPin(pins, spaces, Page("c", kFavorites));
    WindowSession window;
    window.tabs = { { "https://a.test/", "a" }, { "https://c.test/elsewhere", "c" }, { "https://b.test/", "b" }, { "https://t.test/", "t" }, { "https://u.test/", "u" } };
    window.tabs[0].sessionState = "history";
    window.pinned = 3;
    window.pinIDs = { a, c, b };
    window.pinTargets = { "https://a.test/", "https://c.test/", "https://b.test/" };
    window.lastUsed = { 1, 2, 3, 4, 5 };
    window.tabGroups = { 0, 0, 0, 1, 1 };
    window.groups = { { "G", "red" } };
    window.hiddenTabs = { 4 };
    window.selected = 3;
    WindowSession::Tiling tiling;
    tiling.lines = { { 3, 4 } };
    window.tilings = { tiling };

    RemovePin(pins, spaces, b);
    RemovePin(pins, spaces, c);
    auto pin = Page("new", kFavorites);
    pin.container = "Office";
    const auto d = AddPin(pins, spaces, pin, a);
    FitPins(window, pins, spaces, [](const std::string& name) { return name == "Office" ? 7u : 0u; });
    // new (unloaded), a (with its page), then c, which was at another page, as
    // an ordinary tab; b was at its own address and is gone.
    CHECK(window.pinned == 2 && window.pinIDs == std::vector<std::string>({ d, a }) && window.tabs.size() == 5);
    CHECK(window.tabs[0].url == "https://new.test/" && window.tabs[1].sessionState == "history" && window.tabs[2].url == "https://c.test/elsewhere");
    CHECK(window.selected == 3 && window.tabs[3].title == "t" && window.lastUsed == std::vector<int64_t>({ 0, 1, 2, 4, 5 }));
    CHECK(window.tabGroups == std::vector<uint32_t>({ 0, 0, 0, 1, 1 }) && window.hiddenTabs == std::vector<uint32_t>({ 4 }));
    CHECK(window.tilings.size() == 1 && window.tilings[0].lines[0] == std::vector<uint32_t>({ 3, 4 }) && window.containers == std::vector<uint32_t>({ 7, 0, 0, 0, 0 }));
    // The selected pin went: the next tab is selected.
    window.selected = 1;
    RemovePin(pins, spaces, a);
    FitPins(window, pins, spaces, {});
    CHECK(window.selected == 1 && window.tabs[1].url == "https://c.test/elsewhere" && window.tabs.size() == 4);
    // Nested folders are one level with both names for older versions.
    const auto outer = AddPin(pins, spaces, Folder("Outer", kFavorites)), inner = AddPin(pins, spaces, Folder("Inner", kFavorites, outer));
    AddPin(pins, spaces, Page("deep", kFavorites, inner));
    WindowSession empty;
    FitPins(empty, pins, spaces, {});
    CHECK(empty.pinned == 2 && empty.tabs.size() == 2 && empty.pinFolders.size() == 1 && empty.pinFolders[0].title == "Outer \u200C\u203A Inner"
        && empty.pinFolderOf == std::vector<uint32_t>({ 0, 1 }));

    // The same for a window that is open, where not every pin has a tab.
    const auto placed = PlacePins(pins, spaces);
    std::vector<std::pair<int64_t, std::string>> have { { 11, empty.pinIDs[1] }, { 12, "gone" }, { 13, empty.pinIDs[1] }, { 14, "" }, { 15, outer } };
    auto plan = PlanPins(pins, placed, have);
    CHECK(plan.gone == std::vector<int64_t>({ 12, 13, 14, 15 }) && plan.order == std::vector<int64_t>({ 11 }) && !plan.same);
    have = { { 1, empty.pinIDs[0] }, { 2, empty.pinIDs[1] } };
    CHECK(PlanPins(pins, placed, have).same && PlanPins(pins, placed, {}).same && PlanPins(pins, placed, { have[1] }).same);
    std::swap(have[0], have[1]);
    plan = PlanPins(pins, placed, have);
    CHECK(!plan.same && plan.gone.empty() && plan.order == std::vector<int64_t>({ 1, 2 }));
}

// A window saved without the profile's pins, by a version that does not know
// them or before they were shown, and one from another browser.
static void Adopting()
{
    Profile profile;
    const auto work = AddSpace(profile.spaces, "Work", "", "");
    AddSpace(profile.spaces, "Play", "", "");
    profile.spaceContainers[work] = 5;
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    const auto name = [](uint32_t id) { return std::string(id == 5 ? "Office" : ""); };
    PinMap pins;
    const auto a = AddPin(pins, spaces, Page("a", kFavorites)), again = AddPin(pins, spaces, Page("a", work)), b = AddPin(pins, spaces, Page("b", kFavorites));
    WindowSession window;
    window.tabs = { { "https://b.test/", "b" }, { "https://a.test/elsewhere", "a" }, { "https://a.test/", "a" }, { "https://c.test/", "C" },
        { "https://a.test/", "a" }, { "https://t.test/", "t" } };
    window.pinned = 5;
    window.pinTargets = { "https://b.test/", "https://a.test/", "https://a.test/", "https://c.test/", "https://a.test/" };
    window.pinTitles = { "", "", "", "Mine", "" };
    window.pinIDs = { b };
    window.containers = { 0, 0, 0, 5, 5 };
    // One that reopens: only pins that are there, each for one tab, and none
    // with another container.
    auto reopened = window;
    CHECK(!AdoptPins(pins, spaces, reopened, name, false) && pins.size() == 3);
    CHECK(reopened.pinIDs == std::vector<std::string>({ b, a, again, "", "" }));
    CHECK(AdoptPins(pins, spaces, window, name, true) && pins.size() == 5);
    CHECK(window.pinIDs[1] == a && window.pinIDs[2] == again);
    const auto& made = pins.at(window.pinIDs[3]);
    CHECK(made.title == "Mine" && made.pageTitle == "C" && made.container == "Office" && made.space == work);
    // Then it fits, with every tab it had, and a second time changes nothing.
    const auto had = pins;
    FitPins(window, pins, spaces, [](const std::string& container) { return container == "Office" ? 5u : 0u; });
    CHECK(window.pinned == 5 && window.tabs.size() == 6 && window.tabs[5].url == "https://t.test/");
    const auto ids = window.pinIDs;
    CHECK(!AdoptPins(pins, spaces, window, name, true) && pins == had && window.pinIDs == ids);
    WindowSession none;
    CHECK(!AdoptPins(pins, spaces, none, name, true) && none.pinIDs.empty());
}

// A closed pinned tab that opens again.
static void Reopening()
{
    const auto spaces = OrderedSpaces({}, {});
    const auto name = [](uint32_t id) { return std::string(id == 5 ? "Office" : ""); };
    PinMap pins;
    const auto a = AddPin(pins, spaces, Page("a", kFavorites));
    auto second = Page("a", "");
    second.title = "Mine";
    const auto again = AddPin(pins, spaces, second);
    auto office = Page("a", kFavorites);
    office.container = "Office";
    const auto other = AddPin(pins, spaces, office);
    ClosedPlace place;
    place.pinned = true;
    place.pinTarget = "https://a.test/";
    CHECK(PinOfClosed(pins, spaces, place, name, {}) == a);
    CHECK(PinOfClosed(pins, spaces, place, name, { a }) == again && PinOfClosed(pins, spaces, place, name, { a, again }).empty());
    place.pinTitle = "Mine";
    CHECK(PinOfClosed(pins, spaces, place, name, {}) == again);
    place.container = 5;
    CHECK(PinOfClosed(pins, spaces, place, name, {}) == other && PinOfClosed(pins, spaces, place, name, { other }).empty());
    place.container = 0;
    // Removed meanwhile, never one, and a profile without its own pins.
    RemovePin(pins, spaces, a);
    RemovePin(pins, spaces, again);
    CHECK(PinOfClosed(pins, spaces, place, name, {}).empty() && pins.size() == 1);
    place.pinned = false;
    place.container = 5;
    CHECK(PinOfClosed(pins, spaces, place, name, {}).empty());
    place.pinned = true;
    CHECK(PinOfClosed({}, spaces, place, name, {}).empty());
    place.pinTarget.clear();
    CHECK(PinOfClosed(pins, spaces, place, name, {}).empty());
}

// To a version that does not know the pins and back: what is in which space
// and folder is still so, once each.
static void ThereAndBack()
{
    const auto number = [](const std::string& container) { return container == "Office" ? 5u : 0u; };
    const auto name = [](uint32_t id) { return std::string(id == 5 ? "Office" : ""); };
    Profile profile;
    const auto home = AddSpace(profile.spaces, "Play", "", ""), work = AddSpace(profile.spaces, "Work", "", ""), same = AddSpace(profile.spaces, "Work", "", "");
    profile.spaceContainers[same] = 5;
    profile.windows.resize(2);
    profile.windows[0].tabs = profile.windows[1].tabs = { { "https://t.test/", "t" } };
    MakePins(profile, name);
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    auto& pins = profile.pins;
    const auto office = [&](const char* title, const std::string& space, const std::string& parent = {}) {
        auto pin = Page(title, space, parent);
        pin.container = "Office";
        return AddPin(pins, spaces, pin);
    };
    AddPin(pins, spaces, Page("fav", kFavorites));
    office("ofav", kFavorites);
    AddPin(pins, spaces, Page("a", work));
    auto outer = Folder("Outer", work);
    outer.icon = "O";
    outer.color = "blue";
    const auto out = AddPin(pins, spaces, outer), in = AddPin(pins, spaces, Folder("Inner", work, out)), twin = AddPin(pins, spaces, Folder("Inner", work, out));
    AddPin(pins, spaces, Page("b", work, in));
    AddPin(pins, spaces, Page("c", work, twin));
    AddPin(pins, spaces, Page("d", work, out));
    AddPin(pins, spaces, Page("a", home)); // the same page in another space
    office("o", same);
    AddPin(pins, spaces, Page("e", same));
    AddPin(pins, spaces, Page("f", kFavorites, AddPin(pins, spaces, Folder("A / B", kFavorites, AddPin(pins, spaces, Folder("Read", kFavorites))))));
    AddPin(pins, spaces, Folder("Empty", work));
    const auto shape = [&](const PinMap& map) {
        std::string text;
        for (const auto& space : { std::string(kFavorites), home, work, same }) text += Shape(map, spaces, space) + "; ";
        return text;
    };
    CHECK(shape(pins) == "fav ofav Read(A / B(f)); a; a Outer(Inner(b) Inner(c) d) Empty(); o e; ");
    for (auto& window : profile.windows) FitPins(window, pins, spaces, number);
    const auto& window = profile.windows[0];
    std::set<std::string> titles;
    for (const auto& folder : window.pinFolders) titles.insert(folder.title);
    CHECK(titles == std::set<std::string>({ "Favorites \u200C\u00BB", "Play \u200C\u00BB", "Work \u200C\u00BB", "Work \u200C\u00BB Outer",
        "Work \u200C\u00BB Outer \u200C\u203A Inner", "Work 2 \u200C\u00BB", "Read \u200C\u203A A / B" }));
    auto back = SavedByOlder(profile);
    CHECK(back.windows[0].pinned == window.pinned && MakePins(back, name));
    CHECK(shape(back.pins) == "fav ofav Read(A / B(f)); a; a Outer(Inner(b) Inner(c) d); o e; ");
    const auto kept = std::find_if(back.pins.begin(), back.pins.end(), [](const auto& pin) { return pin.second.title == "Outer"; });
    CHECK(kept->second.icon == "O" && kept->second.color == "blue");
    // Again: the same ids, so that other devices see no change.
    for (auto& entry : back.windows) FitPins(entry, back.pins, spaces, number);
    auto twice = SavedByOlder(back);
    CHECK(MakePins(twice, name) && twice.pins == back.pins);
    // The space was renamed in the older version: its pins are in a folder with
    // its old name, none is lost.
    auto renamed = SavedByOlder(profile);
    CHECK(RenameSpace(renamed.spaces, home, "Job") && MakePins(renamed, name));
    CHECK(shape(renamed.pins) == "fav ofav Read(A / B(f)) Play(a); ; a Outer(Inner(b) Inner(c) d); o e; ");
    // One of two spaces with the same name: they may change places.
    renamed = SavedByOlder(profile);
    CHECK(RenameSpace(renamed.spaces, work, "Job") && MakePins(renamed, name));
    const auto count = [](const PinMap& map) { return std::count_if(map.begin(), map.end(), [](const auto& pin) { return !pin.second.folder; }); };
    CHECK(count(renamed.pins) == count(pins) && count(pins) == 10);

    // Names that a person typed stay names, whatever signs are in them, at the
    // first start and on the way there and back.
    Profile own;
    const auto tech = AddSpace(own.spaces, "Tech", "", "");
    WindowSession plain;
    const std::vector<std::string> typed { "News \u203A Tech", "Tech \u00BB x", "Tech \u00BB", "Home / Work", "Tech\u200C\u00BB y", "" };
    for (size_t i = 0; i < typed.size(); ++i) {
        plain.tabs.push_back({ "https://" + std::to_string(i) + ".test/", std::to_string(i) });
        plain.pinFolders.push_back({ typed[i], "", "" });
        plain.pinFolderOf.push_back(uint32_t(i) + 1);
    }
    plain.pinned = plain.tabs.size();
    own.windows = { plain };
    MakePins(own, {});
    const auto two = OrderedSpaces(own.spaces, own.spaceContainers);
    const std::string names = "News \u203A Tech(0) Tech \u00BB x(1) Tech \u00BB(2) Home / Work(3) Tech\u00BB y(4) Folder(5)"; // the mark itself goes
    CHECK(Shape(own.pins, two, kFavorites) == names);
    for (const auto& [id, pin] : PinMap(own.pins)) if (pin.folder && pin.title == typed[0]) CHECK(MovePin(own.pins, two, id, tech, ""));
    FitPins(own.windows[0], own.pins, two, {});
    CHECK(own.windows[0].pinFolders[0].title != typed[0] || own.windows[0].pinFolders.back().title != typed[0]);
    auto returned = SavedByOlder(own);
    MakePins(returned, {});
    CHECK(Shape(returned.pins, two, tech) == "News \u203A Tech(0)");
    CHECK(Shape(returned.pins, two, kFavorites) == "Tech \u00BB x(1) Tech \u00BB(2) Home / Work(3) Tech\u00BB y(4) Folder(5)");
}

// Names that are cut where an older version cuts them, at every length: each
// page is still there once, and nothing is no text.
static void LongNames()
{
    for (const auto* letter : { "x", "\u00E9", "\u4E2D", "\U0001F600" })
        for (size_t length = 1; length <= 40; ++length) {
            Profile profile;
            std::string word;
            for (size_t i = 0; i < length; ++i) word += letter;
            const auto space = AddSpace(profile.spaces, word, "", "");
            profile.windows.resize(1);
            MakePins(profile, {});
            const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
            std::string parent;
            std::multiset<std::string> pages;
            for (int depth = 0; depth < kMaxPinDepth; ++depth) {
                parent = AddPin(profile.pins, spaces, Folder((word + std::to_string(depth)).c_str(), space, parent));
                CHECK(!parent.empty() && !AddPin(profile.pins, spaces, Page(("p" + std::to_string(depth)).c_str(), space, parent)).empty());
                pages.insert("https://p" + std::to_string(depth) + ".test/");
            }
            FitPins(profile.windows[0], profile.pins, spaces, {});
            auto back = SavedByOlder(profile);
            CHECK(MakePins(back, {}));
            std::multiset<std::string> now;
            for (const auto& [id, pin] : back.pins) if (!pin.folder) now.insert(pin.url);
            CHECK(now == pages && back.Serialize() == Read(Json(back)).Serialize());
            CHECK(back.Serialize().find("\uFFFD") == std::string::npos);
        }
}

// Undo and Redo, and one place up or down.
static void Changes()
{
    SpaceMap map;
    std::string home;
    const auto work = AddSpace(map, "Work", "blue", "", &home);
    const auto spaces = OrderedSpaces(map, {});
    PinMap pins;
    const auto a = AddPin(pins, spaces, Page("a", work)), b = AddPin(pins, spaces, Page("b", work)), c = AddPin(pins, spaces, Page("c", work));
    const auto folder = AddPin(pins, spaces, Folder("F", work)), d = AddPin(pins, spaces, Page("d", work, folder));
    CHECK(Shape(pins, spaces, work) == "a b c F(d)");
    CHECK(!ShiftPin(pins, spaces, a, false) && !ShiftPin(pins, spaces, folder, true) && !ShiftPin(pins, spaces, d, true) && !ShiftPin(pins, spaces, "gone", true));
    CHECK(ShiftPin(pins, spaces, a, true) && Shape(pins, spaces, work) == "b a c F(d)");
    CHECK(ShiftPin(pins, spaces, c, true) && Shape(pins, spaces, work) == "b a F(d) c");
    CHECK(ShiftPin(pins, spaces, c, false) && ShiftPin(pins, spaces, a, false) && Shape(pins, spaces, work) == "a b c F(d)");

    // A folder goes with its pin; meanwhile another window pins and renames.
    const auto start = pins;
    PinChange change;
    auto step = pins;
    RemovePin(step, spaces, folder);
    AddPinChange(change, pins, step);
    pins = step;
    MovePin(step, spaces, c, work, "", a);
    AddPinChange(change, pins, step);
    pins = step;
    CHECK(Shape(pins, spaces, work) == "c a b");
    const auto fresh = AddPin(pins, spaces, Page("fresh", work));
    pins.at(b).title = "Mine";
    CHECK(StepPinChange(pins, change, false) && pins.at(folder) == start.at(folder) && pins.at(d) == start.at(d));
    auto others = pins;
    others.erase(fresh);
    CHECK(Shape(others, spaces, work) == "a Mine c F(d)");
    CHECK(pins.contains(fresh) && pins.at(b).title == "Mine" && !StepPinChange(pins, change, false));
    // The list of places from before Redo still shows all of its pins, those
    // that Redo removes too: a sidebar draws from it until it has the new one.
    const auto shown = PlacePins(pins, spaces);
    const auto old = pins;
    CHECK(StepPinChange(pins, change, true) && !pins.contains(folder) && !pins.contains(d) && Shape(pins, spaces, work) == "c a Mine fresh");
    CHECK(shown.size() == old.size());
    for (const auto& row : PinRows(shown, work)) CHECK(row.pin == old.at(row.id) && PinLabel(row.pin) == PinLabel(old.at(row.id)));
    // Changed again since, it is left alone.
    pins.at(c).title = "Named";
    const auto position = pins.at(c).position;
    CHECK(StepPinChange(pins, change, false) && pins.at(c).position == position && pins.contains(folder));
    // One that was made, and nothing at all.
    PinChange made;
    const auto before = pins;
    const auto one = AddPin(pins, spaces, Page("one", work));
    AddPinChange(made, before, pins);
    CHECK(made.size() == 1 && StepPinChange(pins, made, false) && !pins.contains(one) && pins == before && StepPinChange(pins, made, true) && pins.contains(one));
    CHECK(!StepPinChange(pins, {}, false));
}

// a, F open (b, G closed), c: where a drag drops.
// A pin that was made before its page had a title.
static void Titles()
{
    std::vector<SpaceEntry> spaces { { "home", {} } };
    PinMap pins, before;
    Pin page;
    page.url = page.pageTitle = "https://example.com/a";
    page.space = "home";
    const auto id = AddPin(pins, spaces, page);
    CHECK(!id.empty() && pins.at(id).pageTitle.empty());
    PinChange change;
    AddPinChange(change, before, pins);
    CHECK(!TitlePin(pins, id, "https://example.com/b", "Elsewhere") && !TitlePin(pins, "none", page.url, "A"));
    CHECK(!TitlePin(pins, id, page.url, page.url) && !TitlePin(pins, id, page.url, ""));
    for (int status : { 400, 404, 500, 503 }) {
        CHECK(!TitlePin(pins, id, page.url, "Not found", status));
        CHECK(pins.at(id).pageTitle.empty());
    }
    auto local = pins;
    CHECK(TitlePin(local, id, page.url, "Local", 0));
    CHECK(TitlePin(pins, id, page.url, "A page", 200) && !TitlePin(pins, id, page.url, "(1) A page") && pins.at(id).pageTitle == "A page");
    // The title is no change of anybody's: Undo still takes the pin back.
    PinChange name;
    auto named = pins;
    named.at(id).title = "Mine";
    AddPinChange(name, { { id, [&] { auto pin = pins.at(id); pin.pageTitle.clear(); return pin; }() } }, { { id, [&] { auto pin = named.at(id); pin.pageTitle.clear(); return pin; }() } });
    CHECK(StepPinChange(named, name, false) && named.at(id).title.empty() && named.at(id).pageTitle == "A page");
    CHECK(StepPinChange(pins, change, false) && pins.empty());
}

static void Drops()
{
    const std::vector<PinRowShape> rows { { 0 }, { 0, true }, { 1 }, { 1, true, true }, { 0 } };
    const auto at = [&](size_t row, double share, int dragged = -1) { return PinDropAt(rows, row, share, dragged); };
    using Drop = PinDrop;
    CHECK(at(0, 0.1) == Drop({ .before = 0, .line = 0 }) && at(0, 0.9) == Drop({ .before = 1, .line = 1 }));
    // Before the folder, into it, and first in it.
    CHECK(at(1, 0.1) == Drop({ .before = 1, .line = 1 }));
    CHECK(at(1, 0.5) == Drop({ .parent = 1, .into = true, .line = 4, .depth = 1 }));
    CHECK(at(1, 0.9) == Drop({ .parent = 1, .before = 2, .line = 2, .depth = 1 }));
    CHECK(at(2, 0.4) == Drop({ .parent = 1, .before = 2, .line = 2, .depth = 1 }) && at(2, 0.6) == Drop({ .parent = 1, .before = 3, .line = 3, .depth = 1 }));
    // Below the last one in the folder it is still in it, below them all at the top.
    CHECK(at(3, 0.9) == Drop({ .parent = 1, .line = 4, .depth = 1 }) && at(3, 0.5) == Drop({ .parent = 3, .into = true, .line = 4, .depth = 2 }));
    CHECK(at(4, 0.9) == Drop({ .line = 5 }) && at(9, 0) == Drop({ .line = 5 }) && PinDropAt({}, 0, 0) == Drop({}));
    // A folder not into itself nor into what is in it, but beside it.
    CHECK(!at(1, 0.5, 1) && !at(2, 0.4, 1) && !at(3, 0.5, 1) && at(4, 0.1, 1) && at(1, 0.1, 1) && at(1, 0.5, 0) && !at(3, 0.5, 3) && at(2, 0.4, 3));
}

// The window's last ordinary tab closes, or a pin's.
static void AfterClose()
{
    using Names = std::vector<std::string>;
    CHECK(PinAfterClose({}, {}).empty() && PinAfterClose({}, { "other" }).empty() && PinAfterClose({}, {}, "a").empty());
    // The one used last, among those that are shown.
    CHECK(PinAfterClose({ "a", "b", "c" }, { "elsewhere", "b", "a" }) == "b");
    // None was used: the nearest.
    CHECK(PinAfterClose({ "a", "b", "c" }, {}) == "c" && PinAfterClose({ "a", "b", "c" }, { "elsewhere" }) == "c");
    // A pin's own tab was closed.
    CHECK(PinAfterClose({ "a", "b", "c" }, { "b", "a" }, "b") == "a");
    CHECK(PinAfterClose({ "a", "b", "c" }, { "b" }, "b") == "c" && PinAfterClose({ "a", "b", "c" }, {}, "c") == "b" && PinAfterClose({ "a" }, { "a" }, "a") == "a");
    CHECK(PinAfterClose(Names { "a", "b" }, {}, "gone") == "b");
    // Which folders are closed is the window's.
    Profile profile;
    profile.windows.emplace_back();
    profile.windows[0].tabs.push_back({ "https://a.test/", "a" });
    profile.windows[0].closedPins = { "one", "two" };
    CHECK(Read(Json(profile)).windows.at(0).closedPins == Names({ "one", "two" }));
}

// Pins without a tab, and what is saved of them.
static void Unused()
{
    CHECK(NeedsNoTab({ .atPin = true }) && !NeedsNoTab({}) && !NeedsNoTab({ .atPin = true, .onScreen = true }) && !NeedsNoTab({ .atPin = true, .loaded = true }));
    CHECK(!NeedsNoTab({ .atPin = true, .history = true }) && !NeedsNoTab({ .atPin = true, .ownLook = true }) && !NeedsNoTab({ .atPin = true, .values = true })
        && !NeedsNoTab({ .atPin = true, .muted = true }));
    Profile profile;
    WindowSession window;
    for (const auto* name : { "plain", "state", "away", "named", "valued", "tiled", "tiled2", "last", "t", "u" }) window.tabs.push_back({ std::string("https://") + name + ".test/", name });
    window.pinned = 8;
    for (size_t i = 0; i < window.pinned; ++i) window.pinTargets.push_back(window.tabs[i].url);
    window.tabs[1].sessionState = "list";
    window.tabs[2].url = "https://away.test/further";
    window.tabs[3].tabName = "Mine";
    window.tabValues = { "", "", "", "", "{}" };
    WindowSession::Tiling tiling;
    tiling.lines = { { 5, 6 } };
    window.tilings = { tiling };
    window.lastUsed = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
    window.selected = 9;
    profile.windows = { window, window };
    profile.windows[1].tabs[8].url = "https://second.test/";
    CHECK(LoadPins(profile, {}) && profile.pins.size() == 8 && !LoadPins(profile, {}));
    const auto& open = profile.windows[0];
    CHECK(open.tabs.size() == 8 && open.pinned == 6 && open.pinIDs.size() == 6 && open.selected == 7 && open.tabs[7].title == "u");
    CHECK(open.tabs[0].title == "state" && open.tabs[1].url == "https://away.test/further" && open.pinTargets[1] == "https://away.test/" && open.tabs[2].tabName == "Mine");
    CHECK(open.tabValues[3] == "{}" && open.tilings[0].lines[0] == std::vector<uint32_t>({ 4, 5 }) && open.lastUsed == std::vector<int64_t>({ 2, 3, 4, 5, 6, 7, 9, 10 }));
    // The file has them all again, and read gives the same windows.
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    auto file = profile;
    WindowsForSaving(file.windows, file.pins, spaces, {});
    CHECK(file.windows.size() == 2 && file.windows[0].tabs.size() == 10 && file.windows[0].pinned == 8 && file.windows[0].selected == 9);
    auto read = Read(Json(file));
    CHECK(!LoadPins(read, {}) && read.pins == profile.pins);
    for (size_t i = 0; i < 2; ++i) CHECK(read.windows[i].tabs == profile.windows[i].tabs && read.windows[i].pinIDs == profile.windows[i].pinIDs && read.windows[i].selected == profile.windows[i].selected);
    // A window of pins alone keeps the tab that is on the screen.
    WindowSession only;
    only.tabs = { { "https://plain.test/", "plain" }, { "https://last.test/", "last" } };
    only.pinned = 2;
    only.selected = 1;
    profile.windows = { only };
    LoadPins(profile, {});
    CHECK(profile.windows[0].tabs.size() == 1 && profile.windows[0].tabs[0].title == "last" && profile.windows[0].pinned == 1 && profile.pins.size() == 8);
}

// More pins than a window of an older version has room for.
static void MoreThanOlderOpens()
{
    Profile profile;
    AddSpace(profile.spaces, "Work", "", "");
    WindowSession small, large;
    for (int i = 0; i < 20; ++i) small.tabs.push_back({ "https://s" + std::to_string(i) + ".test/", "s" });
    for (int i = 0; i < 450; ++i) large.tabs.push_back({ "https://l" + std::to_string(i) + ".test/", "l" });
    small.selected = 19;
    profile.windows = { small, large };
    LoadPins(profile, {});
    const auto spaces = OrderedSpaces(profile.spaces, profile.spaceContainers);
    std::string folder;
    for (int i = 0; i < 1200; ++i) {
        const auto space = i % 2 ? spaces[1].id : std::string(kFavorites);
        if (i % 100 == 1) folder = AddPin(profile.pins, spaces, Folder("f" + std::to_string(i), space));
        CHECK(!AddPin(profile.pins, spaces, Page("p" + std::to_string(i), space, i % 2 ? folder : "")).empty());
    }
    const auto shape = Shape(profile.pins, spaces, kFavorites) + Shape(profile.pins, spaces, spaces[1].id);
    auto file = profile;
    WindowsForSaving(file.windows, file.pins, spaces, {});
    CHECK(file.windows.size() == 4 && !file.windows[0].onlyPins && !file.windows[1].onlyPins && file.windows[2].onlyPins && file.windows[3].onlyPins);
    for (const auto& window : file.windows) CHECK(window.tabs.size() <= kOlderTabs);
    CHECK(file.windows[0].tabs.size() == 500 && file.windows[0].selected == 499 && file.windows[1].pinned == 50);
    // This version does not see the windows made for the others.
    CHECK(Read(Json(file)).windows.size() == 2);
    // An older one opens them. All pins and all ordinary tabs are there after it.
    auto back = SavedByOlder(file);
    CHECK(back.windows.size() == 4 && LoadPins(back, {}) && Shape(back.pins, spaces, kFavorites) + Shape(back.pins, spaces, spaces[1].id) == shape);
    const auto ordinary = [](const WindowSession& window) { return window.tabs.size() - window.pinned; };
    CHECK(ordinary(back.windows[0]) == 20 && ordinary(back.windows[1]) == 450);
}

static void Gone()
{
    CHECK(ClosesWithPin({ .atPin = true }) && !ClosesWithPin({}));
    CHECK(!ClosesWithPin({ .atPin = true, .onScreen = true }) && !ClosesWithPin({ .atPin = true, .loaded = true }));
}

static void Many()
{
    Profile profile;
    const auto spaces = OrderedSpaces({}, {});
    std::string parent;
    for (int i = 0; i < 300; ++i) {
        if (i % 40 == 0) parent = AddPin(profile.pins, spaces, Folder("f" + std::to_string(i), kFavorites, i % 120 ? parent : ""));
        CHECK(!AddPin(profile.pins, spaces, Page("p" + std::to_string(i), kFavorites, parent)).empty());
    }
    profile.pinsKept = true;
    profile.windows.resize(1);
    profile.windows[0].tabs = { { "https://open.test/", "Open" } }; // one without tabs is not read
    const auto start = std::chrono::steady_clock::now();
    auto read = Read(Json(profile));
    CHECK(read.windows.size() == 1);
    FitPins(read.windows[0], read.pins, spaces, {});
    const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    CHECK(read.pins == profile.pins && read.windows[0].pinned == 300 && read.windows[0].tabs.size() == 301);
    std::cout << "300 pins read and fitted in " << time << " ms\n";
    PinMap full = profile.pins;
    for (int i = 0; full.size() < kMaxPins; ++i) {
        char id[33];
        std::snprintf(id, sizeof id, "%032x", i);
        full.emplace(id, Page("q" + std::to_string(i), kFavorites));
    }
    CHECK(AddPin(full, spaces, Page("more", kFavorites)).empty());
}

static void Leaving()
{
    for (const auto& [pin, page] : std::vector<std::pair<const char*, const char*>> {
             { "https://mail.test/", "https://mail.test" }, { "http://mail.test/inbox", "https://www.mail.test/inbox/" }, { "https://mail.test/", "https://mail.test/#top" },
             { "https://mail.test/", "https://mail.test/#/inbox" }, { "https://mail.test/app", "https://mail.test/app?session=7&lang=en" },
             { "https://mail.test/app?box=a", "https://mail.test/app?lang=en&box=a" }, { "https://mail.test/app", "" }, { "https://mail.test/app", "about:blank" }, { "", "https://mail.test/" } })
        CHECK(!LeftPin(pin, page));
    for (const auto& [pin, page] : std::vector<std::pair<const char*, const char*>> {
             { "https://mail.test/", "https://mail.test/inbox" }, { "https://mail.test/", "https://news.test/" }, { "https://a.mail.test/", "https://mail.test/" },
             { "https://news.test/item?id=1", "https://news.test/item?id=2" }, { "https://news.test/item?id=1", "https://news.test/item" },
             { "https://app.test/#/a", "https://app.test/#/b" }, { "https://mail.test/", "summit:history" } })
        CHECK(LeftPin(pin, page));
}

// A pin whose container this device doesn't have: asked once, and the answer
// changes nothing that the other devices get.
static void MissingContainer()
{
    Profile profile;
    const std::string a(32, 'a'), b(32, 'b'), c(32, 'c'), d(32, 'd');
    profile.pinsKept = true;
    profile.pins[a] = Page("a", kFavorites);
    profile.pins[b] = Page("b", kFavorites);
    profile.pins[b].container = "Work";
    profile.pins[c] = profile.pins[b];
    profile.pins[c].url = "file:///boot/c.html";
    profile.pins[d] = profile.pins[b];
    const auto opens = [&](const std::string& id, uint32_t work = 0) {
        return ContainerOfPin(id, profile.pins.at(id), profile.pinsWithoutContainer, [=](const std::string& name) { return name == "Work" ? work : 0; });
    };
    CHECK(opens(a) == 0 && opens(b, 2) == 2 && opens(b) == kUnknownContainer && opens(c) == 0);
    CHECK(ContainerOfPinTab(7, true, profile.pins[a], 0) == 7 && ContainerOfPinTab(7, true, profile.pins[b], 2) == 2
        && ContainerOfPinTab(3, false, profile.pins[b], 2) == 3 && ContainerOfPinTab(0, false, profile.pins[b], kUnknownContainer) == kUnknownContainer
        && ContainerOfPinTab(7, true, profile.pins[b], 0) == 0);
    const auto before = profile.pins;
    CHECK(!OpenPinWithoutContainer(profile, a) && !OpenPinWithoutContainer(profile, "x") && OpenPinWithoutContainer(profile, b) && !OpenPinWithoutContainer(profile, b));
    CHECK(profile.pins == before && opens(b) == 0 && opens(b, 2) == 0 && opens(d) == kUnknownContainer);
    profile = Read(Json(profile));
    CHECK(opens(b) == 0 && opens(d) == kUnknownContainer);
    auto forgotten = profile;
    CHECK(ForgetPinAnswer(forgotten, b) && Read(Json(forgotten)).pinsWithoutContainer.empty());
    // Another device put it in another container: a new question.
    profile.pins[b].container = "Bank";
    CHECK(opens(b) == kUnknownContainer && Read(Json(profile)).pinsWithoutContainer.empty());
    profile.pins[b].container = "Work";
    CHECK(ForgetPinAnswer(profile, b) && !ForgetPinAnswer(profile, b) && opens(b, 2) == 2);
    OpenPinWithoutContainer(profile, b);
    profile.pins.erase(b);
    OpenPinWithoutContainer(profile, d);
    CHECK(profile.pinsWithoutContainer.size() == 1);
}

// A pin finds a container that was renamed on this device.
static void RenamedContainer()
{
    Profile profile;
    auto& earlier = profile.earlierContainerNames;
    ContainerNames now { { 2, "Work" }, { 3, "Bank" } };
    const auto change = [&](const ContainerNames& next) { return NoteContainerNames(earlier, std::exchange(now, next), next); };
    const auto named = [&](const char* name) { return ContainerNamed(name, now, earlier); };
    CHECK(named("Work") == 2 && !named("Office") && !named(""));
    CHECK(change({ { 2, "Office" }, { 3, "Bank" } }) && named("Work") == 2 && named("Office") == 2);
    CHECK(!change({ { 2, "Office" }, { 3, "Bank" } }));
    profile = Read(Json(profile));
    CHECK(earlier.size() == 1 && named("Work") == 2);
    // What was read and is empty now is not written again.
    auto emptied = profile;
    emptied.earlierContainerNames.clear();
    CHECK(Read(Json(emptied)).earlierContainerNames.empty());
    // Twice, and back.
    CHECK(change({ { 2, "Job" }, { 3, "Bank" } }) && named("Work") == 2 && named("Office") == 2);
    CHECK(change({ { 2, "Work" }, { 3, "Bank" } }) && named("Work") == 2 && named("Job") == 2 && !earlier.contains("Work"));
    // Another one gets an old name, and keeps it when the first is deleted.
    CHECK(change({ { 2, "Office" }, { 3, "Bank" } }) && change({ { 2, "Office" }, { 3, "Bank" }, { 5, "Work" } }));
    CHECK(named("Work") == 5 && named("Office") == 2 && named("Job") == 2);
    CHECK(change({ { 3, "Bank" }, { 5, "Work" } }) && named("Work") == 5 && !named("Job") && !named("Office") && earlier.empty());
    // It gives the name up, and two change names at once.
    CHECK(!change({ { 3, "Work" }, { 5, "Bank" } }) && named("Work") == 3 && named("Bank") == 5 && earlier.empty());
    // A list that was lost and came back; a new one with an old one's number.
    earlier = { { "Old", 7 } };
    now.clear();
    CHECK(!change({ { 1, "Personal" } }) && !named("Old"));
    now.clear();
    CHECK(!change({ { 1, "Personal" }, { 7, "New" } }) && named("Old") == 7);
    now = { { 1, "Personal" } };
    CHECK(change({ { 1, "Personal" }, { 7, "New" } }) && !named("Old"));
    // Deleted by an older version.
    earlier = { { "Old", 7 }, { "Older", 1 } };
    CHECK(profile.ForgetContainers([](uint32_t id) { return id == 7; }) && earlier.size() == 1);
}

int main()
{
    MissingContainer();
    RenamedContainer();
    Leaving();
    if (!std::getenv("SUMMIT_PINS")) CHECK(PinsWanted());
    Editing();
    Damage();
    Making();
    Fitting();
    Adopting();
    Reopening();
    ThereAndBack();
    LongNames();
    Changes();
    Titles();
    Drops();
    AfterClose();
    Unused();
    MoreThanOlderOpens();
    Gone();
    Many();
    std::cout << checks << " pin checks passed\n";
    return 0;
}
