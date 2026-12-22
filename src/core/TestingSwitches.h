#pragma once
// Environment variables that switch protections off or hand Summit to
// someone else (#411): tracking prevention, HTTPS-First, the content blocker,
// Safe Browsing feeds, the update server, the MCP server, input synthesis,
// software security keys, helper binaries from another folder, traces that
// write addresses out... They exist for tests and development.
//
// A release install (the system's package) ignores them: GateEnvironment
// unsets them before anything reads them, so the engine's processes never see
// them either, unless Summit was started with --testing. Then they stay, and
// every window says which are on (ActiveSwitches). A copy run from a folder of
// its own (a developer's or a test kit's bundle) keeps them as before.
#include <string>
#include <string_view>
#include <vector>

namespace summit::testing {

// Whether name is one of those variables.
bool IsTestingSwitch(std::string_view name);

// The command-line flag that keeps them in a release install.
inline constexpr std::string_view kTestingArgument = "--testing";

// Called first in main(). environment is the process's environment (names are
// read from "NAME=value" entries); ownFolder is the folder of Summit's
// binary, where WEBKIT_EXEC_PATH may point (a bundle's own helpers).
// Returns the switches that stay on in a release install started with
// --testing (and records them for ActiveSwitches); without --testing it
// unsets every switch and returns nothing. In other copies nothing changes.
std::vector<std::string> GateEnvironment(bool releaseInstall, bool testingFlag, char** environment,
    const std::string& ownFolder);

// Whether the browser adds its page script NAME to pages (#614, for measuring
// what each costs): SUMMIT_PAGE_SCRIPTS unset adds every one; otherwise only
// those in its comma-separated list ("none" adds none). Names: popups, drm,
// pip, history, passwords, passkeys, forms, embeds, autofill,
// sincelastvisit; on Linux also selection and follow.
bool PageScriptEnabled(std::string_view name);

// What GateEnvironment left on in a release install ("" entries never).
const std::vector<std::string>& ActiveSwitches();

// The names GateEnvironment removed (for one line on standard error).
const std::vector<std::string>& IgnoredSwitches();

} // namespace summit::testing
