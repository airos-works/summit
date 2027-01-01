#pragma once
#include "Browser.h"
#include "Downloads.h"
#include <WebKit/WKWebsiteDataStoreRef.h>
#include <map>
#include <set>
#include <vector>

namespace summit::win {
// An off-the-record visit (#902; docs/off-the-record.md): one site, in tabs of
// an ordinary window, in a session of its own that only these tabs hold.
struct OffTheRecordVisit {
    std::string site; // requestotr::VisitSite
    Owned<WKWebsiteDataStoreRef> store;
    // Sites that may download several files, and the addresses that wait for
    // that answer (Downloads.cpp): not those of another visit or a private window.
    std::map<std::string, bool> downloadSites;
    std::map<std::string, std::vector<HeldDownload>> heldDownloads; // DownloadList::fHeld
    std::map<std::string, std::set<std::string>> certificates; // accepted in it (#938)
    OffTheRecordVisit() = default;
    OffTheRecordVisit(const OffTheRecordVisit&) = delete;
    ~OffTheRecordVisit();
    // The address is a page of the visit's site.
    bool covers(const std::string& url) const;
};
}
