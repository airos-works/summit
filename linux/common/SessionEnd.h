#pragma once

#include <functional>

namespace summit::desktop {

// Registers with the desktop's session manager (org.gnome.SessionManager), where one is running already (#842). At a
// logout it closes the display and only then ends the programs, too late for the last two seconds' changes. Summit
// saves when it asks whether the session may end, and when it does end Summit quits as Quit does and only then answers,
// after two seconds at most. Call once, with Browser started; end() then closes the windows and ends the program.
void FollowSessionEnd(std::function<void()> end);

} // namespace summit::desktop
