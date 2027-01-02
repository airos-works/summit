// Summit for Linux: asks for the system's password (#1377), with the desktop's
// own dialog through polkit: Summit never sees it. The action is
// works.airos.Summit.unlock-space (linux/data/works.airos.Summit.policy), which
// the packages install; without it (the AppImage), or where a rule answers
// without asking, there is nothing to ask with.
#pragma once

#include <functional>
#include <string>

namespace summit::desktop::password {

// Whether it can ask, looked up again; done comes on the main loop, always.
void CanAsk(std::function<void(bool)> done);
// Asks. Empty: the right password was given. Else why not, "cancelled" when the
// person closed the dialog.
void Ask(std::function<void(const std::string& problem)> done);

} // namespace summit::desktop::password
