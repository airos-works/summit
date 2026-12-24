#pragma once
// Summit for Linux: what can be done about a sandbox that cannot be made (SandboxCheck.h).
#include <string>

namespace summit::desktop {

// What the system says about it, for the advice.
struct SandboxSystem {
    bool bubblewrap = true; // installed, or carried by Summit
    bool dbusProxy = true;
    bool appImage = false;
    int userNamespaceClone = -1; // kernel.unprivileged_userns_clone (Debian's kernels); -1 when there is none
    int maxUserNamespaces = -1; // user.max_user_namespaces
    int appArmorRestricts = -1; // kernel.apparmor_restrict_unprivileged_userns (Ubuntu)
};

// reason: what bubblewrap wrote.
inline std::string SandboxAdvice(const std::string& reason, const SandboxSystem& system)
{
    if (!system.bubblewrap)
        return "Install the package bubblewrap, then try again.";
    if (!system.dbusProxy)
        return "Install the package xdg-dbus-proxy, then try again.";
    if (!system.maxUserNamespaces)
        return "The system setting user.max_user_namespaces is 0, so no program can make the user namespaces that the sandbox needs. An administrator can raise it.";
    if (!system.userNamespaceClone)
        return "The system setting kernel.unprivileged_userns_clone is 0, so programs cannot make the user namespaces that the sandbox needs. An administrator can set it to 1.";
    const bool refused = reason.find("ermission") != std::string::npos || reason.find("not permitted") != std::string::npos;
    if (refused && system.appArmorRestricts > 0)
        return system.appImage
            ? "AppArmor lets only programs with a profile make the user namespaces that the sandbox needs. Summit’s .deb package installs its profile: use it instead of the AppImage."
            : "AppArmor lets only programs with a profile make the user namespaces that the sandbox needs. Summit’s .deb package installs its profile as /etc/apparmor.d/summit: install the package again, or ask an administrator to load the profile.";
    if (refused)
        return "The system may forbid programs to make the user namespaces that the sandbox needs, as in some containers. An administrator can allow them.";
    return "Bring the package bubblewrap up to date or install it again, then try again.";
}

} // namespace summit::desktop
