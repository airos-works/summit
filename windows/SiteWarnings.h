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
};
}
