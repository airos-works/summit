#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace summit {
// Password health (#423), computed on this computer. Shared with the other
// ports: no Haiku APIs.

// A password that is easy to guess: short, one of the most common ones, one
// character repeated, a run of a keyboard row or of digits, or a word with
// digits after it and little else.
bool WeakPassword(std::string_view password);

// The site (registrable domain) the user probably meant when host is not it:
// one of known (registrable domains of sites the user uses) that host's
// registrable domain is one edit away from, or the same after common
// look-alike swaps (0/o, 1/l/i, rn/m, vv/w, a hyphen). Empty when there is
// none, when host is one of known, or when the names are short.
std::string LookAlikeOf(std::string_view host, const std::vector<std::string>& known);

// Have I Been Pwned's range API (k-anonymity): of a password's SHA-1 in
// upper-case hexadecimal, only the first 5 characters are sent. How often the
// hash's suffix appears in a range answer ("SUFFIX:COUNT" lines; padding rows
// with a count of 0 do not count), 0 when not.
unsigned long BreachCount(std::string_view rangeAnswer, std::string_view sha1);
}
