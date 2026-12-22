#pragma once
// Where links open (#715) on air/OS: the profile's rules (core/LinkRouting.h)
// for links from other applications, which the application opens, and for
// links between sites, which the engine asks about.
#include "core/LinkRouting.h"
#include "core/Spaces.h"
#include <SupportDefs.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit {

// The rules in use, with the spaces their names mean. Any thread.
void SetLinkRules(routing::Rules rules, std::vector<SpaceEntry> spaces);
std::shared_ptr<const routing::Rules> LinkRules();

// Where a rule sends a link here. Nothing when no rule catches it, or when
// this computer has no container, space or profile of the name.
struct LinkPlace {
    routing::Target target = routing::Target::Tab;
    std::string profile, space; // identifiers; empty: this one, the usual one
    uint32 container = 0;
};
std::optional<LinkPlace> PlaceOfLink(const std::string& url, const std::string& source, bool external);
// Known redirectors are skipped, as when the page loads.
std::string WithoutRedirector(const std::string& url);
// The engine's question about links that leave a site (WebKit's main thread).
bool RoutesPageLink(const char* url, const char* page);

// The application that started this process, in lower case; empty when it
// has no signature (a shell), or is this one.
std::string StartingApplication();

} // namespace summit
