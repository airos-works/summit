#include "SpaceLock.h"
#include <algorithm>

namespace summit::spacelock {
namespace {
bool Shut(const Profile& profile, const std::string& space)
{
    return profile.spaceLocks.spaces.contains(space) && !profile.spaceLocks.open.contains(space);
}
}

bool MayShow(const Profile& profile, const std::string& space, bool recorded)
{
    const auto& locks = profile.spaceLocks;
    if (locks.spaces.empty() || space == kFavorites) return true;
    if (recorded && space.empty())
        return std::none_of(locks.spaces.begin(), locks.spaces.end(), [&](const auto& id) { return Shut(profile, id); });
    // Itself, and the space that shows it: another one when its own is gone.
    return !Shut(profile, space.empty() ? kDefaultSpaceID : space)
        && !Shut(profile, ResolveSpace(OrderedSpaces(profile.spaces, {}), space).id);
}

bool MayShow(const Profile& profile, const PlacedPin& place)
{
    return MayShow(profile, place.space) && MayShow(profile, place.pin.space);
}

bool MayShow(const Profile& profile, const PageRecord& closed)
{
    return MayShow(profile, closed.closedPlace ? closed.closedPlace->space : std::string(), true);
}

bool MayShow(const Profile& profile, const ClosedSession& session)
{
    return std::all_of(session.tabs.begin(), session.tabs.end(), [&](const auto& tab) { return MayShow(profile, tab); });
}

bool HasLock(const Profile& profile, const std::string& space)
{
    return profile.spaceLocks.spaces.contains(space);
}

bool AddLock(Profile& profile, const std::string& space)
{
    if (!profile.spaces.contains(space)) return false;
    profile.spaceLocks.spaces.insert(space);
    profile.spaceLocks.open.erase(space);
    return true;
}

bool RemoveLock(Profile& profile, const std::string& space)
{
    if (!HasLock(profile, space) || Shut(profile, space)) return false;
    profile.spaceLocks.open.erase(space);
    return profile.spaceLocks.spaces.erase(space) > 0;
}

void Unlock(Profile& profile, const std::string& space, int64_t now)
{
    if (HasLock(profile, space)) profile.spaceLocks.open[space] = now;
}

bool Lock(Profile& profile, const std::string& space)
{
    return profile.spaceLocks.open.erase(space) > 0;
}

bool LockAll(Profile& profile)
{
    const bool any = !profile.spaceLocks.open.empty();
    profile.spaceLocks.open.clear();
    return any;
}

void Used(Profile& profile, int64_t now)
{
    for (auto& [space, used] : profile.spaceLocks.open) used = now;
}

bool LockUnused(Profile& profile, int64_t now)
{
    const int64_t limit = int64_t(profile.spaceLocks.minutes) * 60;
    // A clock that was set back a lot says nothing about the time since.
    return limit > 0 && std::erase_if(profile.spaceLocks.open, [&](const auto& open) {
        return now - open.second >= limit || open.second - now >= limit;
    }) > 0;
}

int64_t NextLock(const Profile& profile)
{
    int64_t next = 0;
    if (profile.spaceLocks.minutes > 0)
        for (const auto& [space, used] : profile.spaceLocks.open)
            if (const int64_t at = used + int64_t(profile.spaceLocks.minutes) * 60; !next || at < next) next = at;
    return next;
}

std::vector<std::string> GoneSpaces(const Profile& profile)
{
    std::vector<std::string> gone;
    for (const auto& id : profile.spaceLocks.spaces)
        if (!profile.spaces.contains(id)) gone.push_back(id);
    return gone;
}
}
