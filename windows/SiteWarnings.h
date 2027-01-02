#pragma once

#include "Browser.h"
#include "core/ContentBlockerService.h"
#include "core/SafeBrowsingUpdater.h"

namespace summit::win {

// The question in place of a page that was stopped (SiteWarnings.cpp).
struct SiteWarning {
    std::string url;
    safebrowsing::Threat threat = safebrowsing::Threat::None;
    // The filter lists' block, where threat is None.
    ContentBlockerService::PageBlock block;
    // The site asks for a visit off the record (#902): a question, no warning.
    bool offTheRecord = false;
    // The page was the answer to a sent form (#912): not sent again by itself.
    bool form = false;
    // The tab's container is not in the list any more (#1382).
    bool missingContainer = false;
    bool question() const { return offTheRecord || form || missingContainer; }
};
}
