#pragma once
#include "CloudSync.h"

#include <algorithm>
#include <map>
#include <tuple>

namespace summit::sync {
inline auto Identity(const Login& item) { return std::tie(item.origin, item.user); }
inline auto Identity(const Passkey& item) { return std::tie(item.site, item.id); }

template<class Item>
void Sort(std::vector<Item>& records)
{
    std::sort(records.begin(), records.end(), [](auto& a, auto& b) { return Identity(a) < Identity(b); });
}

// Work with the verified replacement only. Do not clear and repopulate a
// keyring. Other records (including non-exportable passkeys) are invisible
// to the merge and must survive it.
template<class Item, class Write, class Remove>
bool UpdateRecords(const std::vector<Item>& expected, const std::vector<Item>& replacement,
    Write write, Remove remove, bool markBackup = false)
{
    std::map<decltype(Identity(std::declval<const Item&>())), const Item*> old;
    for (const auto& item : expected)
        if (!old.emplace(Identity(item), &item).second) return false;
    for (const auto& item : replacement) {
        const auto found = old.find(Identity(item));
        const Item* previous = found == old.end() ? nullptr : found->second;
        if ((!previous || item != *previous || markBackup) && !write(item, previous)) return false;
        if (previous) old.erase(found);
    }
    for (const auto& [key, record] : old)
        if (!remove(*record)) return false;
    return true;
}
}
