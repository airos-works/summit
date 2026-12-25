#pragma once
#include "Browser.h"
#include <WebKit/WKWebsiteDataStoreRef.h>

namespace summit::win {
// An off-the-record visit (#902; docs/off-the-record.md): one site, in tabs of
// an ordinary window, in a session of its own that only these tabs hold.
struct OffTheRecordVisit {
    std::string site; // requestotr::VisitSite
    Owned<WKWebsiteDataStoreRef> store;
    OffTheRecordVisit() = default;
    OffTheRecordVisit(const OffTheRecordVisit&) = delete;
    ~OffTheRecordVisit();
    // The address is a page of the visit's site.
    bool covers(const std::string& url) const;
};
}
