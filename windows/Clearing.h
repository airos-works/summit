#pragma once
#include <functional>
#include <set>
#include <string>

namespace summit::win {
// Deletes what sites keep (cookies and storage; nothing of extensions, and
// nothing of the sites in `kept`) and the caches. False with an engine that
// cannot; otherwise `done` is called once.
bool removeSiteData(bool siteData, bool caches, const std::set<std::string>& kept, std::function<void()> done);
}
