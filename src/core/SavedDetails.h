#pragma once

#include "AutoFill.h"
#include "FormHistory.h"
#include "LocalCards.h"
#include "LocalSignIns.h"

namespace summit::sync {

// Replies to Summit's existing isolated-world scripts. The host supplies
// the live URL and transport security independently of the script. It must
// cancel on navigation, suppress private pages and show its own chooser.
struct DetailOffer {
    enum Kind { None, Address, HistoryValue, Password, NewPassword, Card, SaveAddress, SavePassword, SaveCard } kind = None;
    std::string origin, summary;
    std::vector<autofill::Entry> entries;
    AutoFillAddress address;
    AutoFillCard card;
    std::vector<std::string> keys; // the form's, for a card
    Login login; // for NewPassword the one suggested (#953)
    std::vector<int> newFields; // that take it
    bool update = false;
    bool Saving() const { return kind == SaveAddress || kind == SavePassword || kind == SaveCard; }
    bool OfPassword() const { return SignIn() || kind == NewPassword; }
    bool SignIn() const { return kind == Password || kind == SavePassword; }
    bool OfCard() const { return kind == Card || kind == SaveCard; }
    bool Matches(const std::string& url, bool secure) const;
};

// Call on the profile thread. The password store is queried separately,
// without holding any profile lock. Call only for explicitly chosen types.
// history false: addresses only. cards: also payment cards, which are
// listed without their numbers.
DetailOffer Details(Profile&, FormHistory&, uint32_t enabled, const std::string& topURL, bool secure,
    bool passwords, const nlohmann::json& message, bool history = true, LocalCards* cards = nullptr);
// Decode a reply request from Summit's isolated field helper. Only service
// live, top-level HTTPS pages, never private tabs or provider sign-in links.
DetailOffer WebDetailRequest(Profile&, FormHistory&, uint32_t enabled, const std::string& topURL, bool secure,
    bool privateMode, bool passwords, std::string_view message);
bool PopulateSignIns(DetailOffer&, LocalSignIns&);
bool SaveAddress(const DetailOffer&, Profile&);
std::string FillDetail(const DetailOffer&, size_t choice, LocalSignIns&, LocalCards* = nullptr);
}
