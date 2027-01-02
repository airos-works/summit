// Locked spaces (#1377): the one question, the lock's times, every place of
// core that lists tabs, pins or closed pages, and the file.
#include "core/SpaceLock.h"
#include "core/Suggest.h"
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;
namespace lock = summit::spacelock;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

static PageRecord Closed(const std::string& url, const std::string& space)
{
    PageRecord page { url, "Title" };
    auto place = std::make_shared<ClosedPlace>();
    place->space = space;
    page.closedPlace = place;
    return page;
}

int main()
{
    Profile profile;
    Check(!lock::AddLock(profile, "") && !lock::AddLock(profile, "home"), "no space, no lock");
    std::string home;
    const auto work = AddSpace(profile.spaces, "Work", "blue", "", &home);
    const auto bank = AddSpace(profile.spaces, "Bank", "red", "");
    Check(lock::MayShow(profile, work) && lock::MayShow(profile, "") && lock::MayShow(profile, "", true), "without a lock everything shows");
    const auto reading = AddPin(profile.pins, OrderedSpaces(profile.spaces, {}), { .folder = true, .title = "Wages", .space = bank });
    const auto inside = AddPin(profile.pins, OrderedSpaces(profile.spaces, {}), { .url = "https://bank.test/", .space = bank, .parent = reading });
    AddPin(profile.pins, OrderedSpaces(profile.spaces, {}), { .folder = true, .title = "Wages of work", .space = work });
    Check(!reading.empty() && !inside.empty(), "pins of the space");

    // Each place, locked, and as a control unlocked.
    const auto places = [&](std::string_view typed) {
        AddressMatches matches;
        AddPlaces(matches, profile, typed, 8);
        return matches.pages;
    };
    const auto tabs = [&] {
        std::vector<OpenTab> open { { 1, "https://bank.test/", "Account", {}, bank }, { 2, "https://work.test/", "Account", {}, work },
            { 3, "https://old.test/", "Account", {}, "" } };
        DropLockedTabs(open, profile);
        return open;
    };
    const auto placed = [&](const std::string& id) {
        for (const auto& place : PlacePins(profile.pins, OrderedSpaces(profile.spaces, {})))
            if (place.id == id) return lock::MayShow(profile, place);
        return false;
    };
    ClosedSession session { 1, 1, { Closed("https://work.test/", work), Closed("https://bank.test/", bank) }, true };
    Check(lock::AddLock(profile, bank) && lock::HasLock(profile, bank) && !lock::HasLock(profile, work), "a lock");
    for (const bool open : { false, true }) {
        if (open) lock::Unlock(profile, bank, 1000);
        Check(lock::MayShow(profile, bank) == open && lock::MayShow(profile, work) && lock::MayShow(profile, kFavorites), "the space");
        Check(places("wages").size() == (open ? 2 : 1) && places("wages").front().title == "Wages of work", "folders in the address field");
        Check(places("bank").size() == 1 && places("bank")[0].kind == Suggestion::Kind::Space && places("bank")[0].command == bank, "its name stays");
        Check(tabs().size() == (open ? 3 : 2) && tabs().back().id == 3, "open tabs in the address field");
        Check(placed(reading) == open && placed(inside) == open, "pins");
        Check(lock::MayShow(profile, Closed("https://bank.test/", bank)) == open && lock::MayShow(profile, Closed("https://work.test/", work)), "a closed tab");
        // A closed tab of an older version says nothing of its space.
        Check(lock::MayShow(profile, PageRecord { "https://bank.test/", "" }) == open && lock::MayShow(profile, Closed("https://a.test/", "")) == open, "a closed tab of an unknown space");
        Check(lock::MayShow(profile, session) == open, "a closed window with one such tab");
    }

    // Tabs of the first space name none, or one that is gone.
    Check(!lock::RemoveLock(profile, home) && lock::AddLock(profile, home), "the first space can be locked");
    Check(!lock::MayShow(profile, "") && !lock::MayShow(profile, "gone") && lock::MayShow(profile, work), "what the first space shows");
    lock::Unlock(profile, home, 1000);
    Check(lock::MayShow(profile, "") && lock::MayShow(profile, "gone"), "and unlocked");

    // Times.
    profile.spaceLocks.minutes = 5;
    lock::Used(profile, 2000);
    Check(lock::NextLock(profile) == 2300 && !lock::LockUnused(profile, 2299) && lock::MayShow(profile, bank), "not before its time");
    Check(lock::LockUnused(profile, 2300) && !lock::MayShow(profile, bank) && !lock::NextLock(profile), "after five minutes");
    lock::Unlock(profile, bank, 5000);
    Check(lock::LockUnused(profile, 100), "a clock that was set back locks");
    lock::Unlock(profile, bank, 5000);
    profile.spaceLocks.minutes = 0;
    Check(!lock::LockUnused(profile, 500000) && !lock::NextLock(profile), "not by time");
    Check(lock::LockAll(profile) && !lock::LockAll(profile) && !lock::MayShow(profile, bank), "with the screen");
    Check(!lock::RemoveLock(profile, bank), "a shut lock doesn't come off");
    lock::Unlock(profile, work, 1);
    Check(profile.spaceLocks.open.empty(), "a space without a lock isn't unlocked");

    // The file: the lock stays, and every start is locked.
    lock::Unlock(profile, bank, 5000);
    std::string error;
    auto read = Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    Check(error.empty() && read.spaceLocks.spaces == profile.spaceLocks.spaces && read.spaceLocks.minutes == 0 && read.spaceLocks.withScreen, "the lock is saved");
    Check(!lock::MayShow(read, bank) && lock::MayShow(profile, bank), "a start is locked");
    Check(profile.Serialize().find("5000") == std::string::npos, "not what is unlocked");

    // Deleted on another device: hidden, where the first space would show it.
    Check(RemoveSpace(read.spaces, read.spaceContainers, bank), "deleted elsewhere");
    lock::Unlock(read, home, 1);
    Check(lock::MayShow(read, "") && !lock::MayShow(read, bank) && lock::GoneSpaces(read) == std::vector<std::string> { bank }, "a gone space stays hidden");
    for (const auto& place : PlacePins(read.pins, OrderedSpaces(read.spaces, {})))
        Check((place.pin.space != bank) == lock::MayShow(read, place), "and its pins");
    lock::Unlock(read, bank, 1);
    Check(lock::RemoveLock(read, bank) && lock::MayShow(read, bank) && lock::GoneSpaces(read).empty(), "until it is unlocked");

    std::cout << checks << " space lock checks passed\n";
    return 0;
}
