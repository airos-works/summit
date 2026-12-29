#pragma once

#include "Browser.h"

namespace summit::win {

// Page Tweaks (#948, docs/page-tweaks.md): a site's own look, chosen by the
// user. The rules, the style sheets and the scripts are core/PageTweaks.h's.
// The sheets are given to the pages by PageTools; the scripts run as a page
// arrives, in its main frame.
void showPageTweaks(Tab&);
void closePageTweaksOfPrivate(); // when its windows are locked
void pageTweaksGone(const Tab&);
// Another page, or its text can be changed now or no longer.
void pageTweaksArrived(Tab&);
void runSiteScript(Tab&);
// The site's text size, beside the page's zoom.
double tweakTextFactor(const Tab&);
}
