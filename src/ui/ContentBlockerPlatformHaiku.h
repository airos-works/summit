#pragma once
#include "core/ContentBlockerService.h"
#include <memory>

namespace summit {
// The content blocker on air/OS (#318): the engine's content rule lists
// (BWebKitCompileContentRuleList and the others in WebKitView.h), the texts
// built into Summit's resources, the Locale preferences' languages and
// downloads through the block list updater's curl (SafeBrowsingService).
std::unique_ptr<ContentBlockerPlatform> MakeContentBlockerPlatformHaiku();
} // namespace summit
