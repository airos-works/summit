#pragma once

#include <ScrollView.h>

namespace summit {

// Keep settings at their usable size when the preferences window is smaller.
BScrollView* MakeScrollingPanel(BView* content);

// Scrolls such a panel to a view in its content and draws a frame around it
// (#727); nullptr takes the frame away.
void HighlightInPanel(BView* content, BView* view);

// Scrolls the panel that a view is in, if it is in one, so that the view is
// visible: for the control that the keyboard moved to.
void ShowInPanel(BView* view);

} // namespace summit
