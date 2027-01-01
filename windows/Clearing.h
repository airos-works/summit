#pragma once
#include <windows.h>
#include <WebKit/WKBase.h>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace summit::win {
// Deletes what sites keep (cookies and storage; nothing of extensions, and
// nothing of the sites in `kept`) and the caches, in containers as well. False with an engine that
// cannot; otherwise `done` is called once.
bool removeSiteData(bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done);
// The same in these stores alone.
bool removeSiteData(const std::vector<WKWebsiteDataStoreRef>& stores, bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done);

// Calls done when it was called count times itself: once for each store.
std::function<void()> afterAll(size_t count, std::function<void()> done);

// What the caches took in since then (seconds since 1970).
void clearCachesSince(int64_t since, std::function<void()> done);

// Clear History's question: from when on (seconds since 1970; 0 for
// everything), and whether the downloads list goes too. None when cancelled.
struct ClearQuestion {
    int64_t since;
    bool downloads;
    std::optional<uint32_t> container {}; // its own history alone (0: the shared one); none: all
};
std::optional<ClearQuestion> askWhatToClear(HWND owner);
// Beside a choice that clears form values (#1321): that sync deletes them on
// the other devices too, or nothing.
std::wstring formsSyncedText();
}
