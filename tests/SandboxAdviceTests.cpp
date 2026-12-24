#include "common/SandboxAdvice.h"
#include <iostream>

using namespace summit::desktop;

static int gFailures;
static void Expect(const std::string& advice, const std::string& part)
{
    if (advice.find(part) == std::string::npos) { ++gFailures; std::cerr << "FAILED: \"" << part << "\" is not in \"" << advice << "\"\n"; }
}

int main()
{
    const std::string uidMap = "bwrap: setting up uid map: Permission denied", loopback = "bwrap: loopback: Failed RTM_NEWADDR: Operation not permitted";
    Expect(SandboxAdvice("", { .bubblewrap = false }), "Install the package bubblewrap,");
    Expect(SandboxAdvice("", { .dbusProxy = false }), "Install the package xdg-dbus-proxy,");
    Expect(SandboxAdvice(uidMap, { .maxUserNamespaces = 0 }), "user.max_user_namespaces is 0");
    Expect(SandboxAdvice(uidMap, { .userNamespaceClone = 0, .maxUserNamespaces = 1000 }), "kernel.unprivileged_userns_clone is 0");
    // Ubuntu: the AppImage has no profile, the package's may not be loaded.
    for (const auto& reason : { uidMap, loopback }) {
        Expect(SandboxAdvice(reason, { .appImage = true, .maxUserNamespaces = 1000, .appArmorRestricts = 1 }), "instead of the AppImage");
        Expect(SandboxAdvice(reason, { .maxUserNamespaces = 1000, .appArmorRestricts = 1 }), "/etc/apparmor.d/summit");
        Expect(SandboxAdvice(reason, { .maxUserNamespaces = 1000, .appArmorRestricts = 0 }), "may forbid");
    }
    Expect(SandboxAdvice("bwrap: No permissions to create new namespace", { }), "may forbid");
    // Not a matter of permissions.
    Expect(SandboxAdvice("bwrap: Unknown option --ro-bind-try", { .appArmorRestricts = 1 }), "up to date");
    return gFailures ? 1 : 0;
}
