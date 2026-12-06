#pragma once

#include <ScrollView.h>

namespace summit {

// Keep settings at their usable size when the preferences window is smaller.
BScrollView* MakeScrollingPanel(BView* content);

} // namespace summit
