#pragma once

#include <ScrollView.h>

namespace summit {

// Keep settings at their usable size when the preferences window is smaller.
BScrollView* MakeScrollingPanel(BView* content);

// Scrolls such a panel to a view in its content and draws a frame around it
// (#727); nullptr takes the frame away.
void HighlightInPanel(BView* content, BView* view);

} // namespace summit
