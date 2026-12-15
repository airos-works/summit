#pragma once

#include "AutoFill.h"
#include "FormHistory.h"
#include "LocalSignIns.h"

namespace summit::sync {

// Replies to Summit's existing isolated-world scripts. The host supplies
// the live URL and transport security independently of the script. It must
// cancel on navigation, suppress private pages and show its own chooser.
struct DetailOffer {
    enum Kind { None, Address, HistoryValue, Password, SaveAddress, SavePassword } kind = None;
    std::string origin, summary;
    std::vector<autofill::Entry> entries;
    AutoFillAddress address;
    Login login;
    bool update = false;
    bool Saving() const { return kind == SaveAddress || kind == SavePassword; }
    bool SignIn() const { return kind == Password || kind == SavePassword; }
    bool Matches(const std::string& url, bool secure) const;
};

// Call on the profile thread. The password store is queried separately,
// without holding any profile lock. Call only for explicitly chosen types.
DetailOffer Details(Profile&, FormHistory&, uint32_t enabled, const std::string& topURL, bool secure,
    bool passwords, const nlohmann::json& message);
bool PopulateSignIns(DetailOffer&, LocalSignIns&);
bool SaveAddress(const DetailOffer&, Profile&);
std::string FillDetail(const DetailOffer&, size_t choice, LocalSignIns&);
}
