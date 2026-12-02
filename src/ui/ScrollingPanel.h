#pragma once

#include <ScrollView.h>

namespace summit {

// A preferences tab whose contents scroll when the window is shorter than they
// are (the Privacy tab, with three site lists, on a 1080-line screen): the
// tab asks for at most maxHeight and lays the contents out at their own
// height, with a scroll bar for the rest. The scroll view takes the content's
// name, which BTabView shows as the tab's label.
BScrollView* MakeScrollingPanel(BView* content, float maxHeight = 700);

} // namespace summit
