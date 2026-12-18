#pragma once
// First-run setup (#647): a new profile's first window asks, before any of
// Summit's own connections (OwnConnections.h) is made: Use Recommended
// Settings (today's defaults, unchanged) or Customise: those connections,
// the search engine, the protection level, importing, passwords and the
// default browser. The choices land in the profile; Help › Run Setup Again
// asks again. Skipped (and nothing held) for automation, WebDriver and MCP
// test profiles and with --no-first-run. docs/first-run.md.
#include "Profile.h"
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace summit::firstrun {
struct Choices {
    // Summit's own connections (#625): the master switch and those off.
    bool ownConnections = true;
    std::set<std::string> ownConnectionsOff;
    std::string searchEngine;
    // Trackers and ads: "off", "standard" or "aggressive" (#318).
    std::string contentBlocking;
    bool fingerprintingProtection = true;
    // "summit" (Summit saves passwords), or a password manager's id
    // (PasswordManagers(): Summit then does not offer to save them), or
    // "none".
    std::string passwords = "summit";
    // Done by the front end when the setup completes.
    bool makeDefaultBrowser = false;
    bool operator==(const Choices&) const = default;
};
// What the profile has: Use Recommended Settings applies exactly this.
Choices Recommended(const Profile&);
// The choices into the profile, and the setup marked done. False when the
// profile already had them all (setupDone included).
bool Apply(Profile&, const Choices&);

// The protection levels the setup offers, in order.
struct Level {
    std::string_view id, label, blurb;
};
const std::vector<Level>& Levels();
// A search engine's one-line description (factual, as of December 2026);
// "" for others (extensions' engines).
std::string_view EngineBlurb(std::string_view id);
// The search engines in the order the setup shows them: those that keep
// no search history first, then the others, as SearchEngines() has them.
std::vector<std::string> EngineOrder(const std::vector<std::string>& available);

struct PasswordManager {
    std::string_view id, name, storeURL;
};
// Extensions the setup offers to install (their store pages, where Summit's
// own install button is).
const std::vector<PasswordManager>& PasswordManagers();

// Why the setup is not shown at this start ("" when it is): a profile that
// has done it, --no-first-run, automation (WebDriver), the MCP server on
// (a test profile, or SUMMIT_MCP=1).
struct Start {
    bool noFirstRun = false, automation = false, mcp = false, privateOnly = false;
};
std::string SkipReason(const Profile&, const Start&);
}
