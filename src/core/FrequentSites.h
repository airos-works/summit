#pragma once
// The sites a start page offers (#741): those visited most in the last 30
// days, recent visits counting more (half as much for each week gone by).
// From the profile's own history only.
#include "PageRecord.h"

#include <cstdint>
#include <string>
#include <vector>

namespace summit {

struct FrequentSite {
    std::string host;   // without "www."
    std::string title;  // what to call it: its front page's title, else the host
    std::string url;    // its front page if that was visited, else its most visited page
    bool operator==(const FrequentSite&) const = default;
};
// Best first. A site needs two visits. now in seconds since the epoch.
std::vector<FrequentSite> FrequentSites(const std::vector<PageRecord>& history, int64_t now, size_t limit);

} // namespace summit
