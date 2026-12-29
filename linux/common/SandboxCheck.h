#pragma once
// Summit for Linux: can bubblewrap make a sandbox here (#988)? The engine ends the whole program when it cannot start its
// first helper in one, as on a system that forbids user namespaces. So a start asks first, with the least of what the
// engine asks of bubblewrap, and the shell says what is wrong instead. Pages never run without the sandbox because of this.
#include <functional>
#include <string>

namespace summit::desktop {

struct SandboxProblem {
    std::string reason; // what bubblewrap wrote; empty when the sandbox works
    std::string advice; // what can be done about it
    std::string details() const; // both, to be copied
    explicit operator bool() const { return !reason.empty(); }
};

inline constexpr const char* kSandboxProblemTitle = "Summit cannot start its sandbox";
inline constexpr const char* kSandboxProblemText = "Web pages run in a sandbox that keeps them away from your files. It cannot be made on this system, and Summit does not run without it.";

// Begins to ask, in the background: the answer is there by the time the windows are.
void BeginSandboxCheck();
// The answer; waits for it, or asks when nobody did. No problem when the sandbox is off (a testing switch).
SandboxProblem CheckSandbox();

// Asks until the sandbox works: show says what is wrong and returns whether to try again. False: Summit is to end.
bool WaitForSandbox(const std::function<bool(const SandboxProblem&)>& show);

} // namespace summit::desktop
