#pragma once
// Locked spaces (#1377, docs/spaces.md): a space whose tabs, pins and pages
// show only after the system's password. Which spaces have a lock, and when it
// falls shut, is this device's (Profile::spaceLocks): never synced, and an
// older version carries it along without obeying it. What is unlocked now is
// only in memory, so that every start begins locked. Nothing is encrypted.
//
// How a front end uses it:
//  - Whatever lists or names a tab, a pin, a closed tab or its page asks
//    MayShow first: the strip, tab cards and switcher, window titles, media
//    cards, the task manager, Reopen Closed Tab, Recently Cleaned, the MCP
//    server. Of core, AddPlaces, DropLockedTabs, the archive page and the
//    exports ask it. Don't load a page that may not be shown.
//  - Without a way to ask for a password the lock can't be turned on.
//    Unlock() only after the person was asked; Cancel or an error: nothing.
//    Turning it off, and deleting, exporting or emptying the space, first ask.
//  - Used() at input in any window (every few seconds is enough), LockUnused()
//    with a timer that aims at NextLock(), LockAll() when the screen locks
//    (locks.withScreen). All under the lock that guards the profile.
#include "Profile.h"

namespace summit::spacelock {
// Minutes without input; 0: not by time.
constexpr int kMinutes[] = { 0, 1, 5, 15, 30, 60 };

// The one question. space: a tab's or a window's own id for it, not the one
// ResolveSpace found: what belongs to a locked space stays hidden when that
// space was deleted on another device. Empty means the first space, or, of
// something that was recorded, that its space isn't known: hidden then while
// any space is locked. kFavorites belong to none and show.
bool MayShow(const Profile&, const std::string& space, bool recorded = false);
bool MayShow(const Profile&, const PlacedPin&);
bool MayShow(const Profile&, const PageRecord& closed); // of closedSessions or recentlyCleaned
bool MayShow(const Profile&, const ClosedSession&);     // all of its tabs

bool HasLock(const Profile&, const std::string& space); // locked now or not
// Gives the space a lock, which is shut at once. False without such a space.
bool AddLock(Profile&, const std::string& space);
// Takes the lock off. False while it is shut.
bool RemoveLock(Profile&, const std::string& space);
void Unlock(Profile&, const std::string& space, int64_t now);
bool Lock(Profile&, const std::string& space); // false: it was, or has no lock
bool LockAll(Profile&);
void Used(Profile&, int64_t now);
// True when a space was locked.
bool LockUnused(Profile&, int64_t now);
int64_t NextLock(const Profile&); // seconds since the epoch, 0: none (CleanUpDelay)
// Locks of spaces that are gone (deleted on another device). Tabs and pins that
// still name one stay hidden: offer to unlock it, then RemoveLock.
std::vector<std::string> GoneSpaces(const Profile&);
}
