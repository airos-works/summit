#pragma once

#include <string>

namespace summit {

// A tab's back list as the engine saves it here (PageRecord::sessionState),
// without the address of a page that was still on its way: for the lists of
// closed tabs. Empty when the data isn't of the expected form, so that the tab
// is kept with its address and title alone.
std::string SessionStateWithoutPendingPage(const std::string& state);

}
