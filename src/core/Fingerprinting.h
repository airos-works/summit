#pragma once

#include <string>
#include <string_view>
#include <vector>

// Fingerprinting protection (#322, #323): what the browser needs besides the
// engine's own work, shared by air/OS and Android.
namespace summit::fingerprinting {

// The sites of a known-fingerprinting-scripts list
// (resources/fingerprinting/script-sites.txt): one registrable domain per
// line, '#' starts a comment. Lower-cased, without duplicates, in the
// list's order; a line that is not a host name ("a.b", letters, digits, '-'
// and '.') is skipped.
std::vector<std::string> ParseScriptSites(std::string_view text);

} // namespace summit::fingerprinting
