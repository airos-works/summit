#pragma once
// AutoFill (#149): what both the Linux interfaces and, in time, air/OS's
// BrowserWindowAutoFill (whose helpers in src/ui/AutoFillStore.cpp these
// are, #552) need about saved addresses and the page script's messages.
#include "core/Profile.h"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace summit::autofill {

// A new identifier for an address or card: 16 hex digits.
std::string NewID();
// "Jane Doe, Example Ltd", and the address as one line.
std::string AddressName(const AutoFillAddress&);
std::string AddressSummary(const AutoFillAddress&);
// Whether saved has every field submitted has (compared without case and
// extra spaces): a form filled from it, or with less, adds nothing new.
bool AddressCovers(const AutoFillAddress& saved, const AutoFillAddress& submitted);
// A street with a city or postal code, or a name with an e-mail address or
// telephone number.
bool AddressWorthSaving(const AutoFillAddress&);

// The page script's (kAutoFillScript) address object, and back.
AutoFillAddress AddressFromJSON(const nlohmann::json&);
nlohmann::json AddressValues(const AutoFillAddress&);
// The saved field a form's key fills from ("name", "line2", "city"...).
std::string AddressValueFor(const AutoFillAddress&, const std::string& key);
// Only the values the form has a field for (keys: the form's, as the page
// script names them), so a form shows everything it receives.
std::string ValuesForKeys(const std::string& values, const std::string& kind, const std::vector<std::string>& keys);

// One entry of the list under a field: what shows, the line below it, what
// typing filters it by, and the values the page gets when it is chosen.
struct Entry {
    std::string label, detail, match, values;
};
// The saved addresses that have something for the form's keys, most recent
// first, labelled for the focused field.
std::vector<Entry> AddressEntries(const std::vector<AutoFillAddress>&, const std::vector<std::string>& keys, const std::string& focused);
// Form history values as entries.
std::vector<Entry> HistoryEntries(const std::vector<std::string>& values);
// The entries typing text keeps: those whose match starts with it (case
// ignored), all while text is empty; of form history, not the value the
// field holds.
std::vector<size_t> Filtered(const std::vector<Entry>&, const std::string& text, bool history);

// The host of an origin or address ("https://example.com:8443/a": example.com).
std::string HostOf(const std::string& origin);

} // namespace summit::autofill
