#include "SavedDetails.h"
#include "Address.h"
#include "ExtensionPrivacy.h"
#include "Protocol.h"
#include "SyncRecords.h"
#include "SyncVault.h"

#include <algorithm>
#include <ctime>

namespace summit::sync {
namespace {
std::string Field(const Json& data, const char* field, size_t limit = 1024)
{
    auto it = data.find(field);
    if (it == data.end() || !it->is_string()) return {};
    const auto& value = it->get_ref<const std::string&>();
    return value.size() <= limit && value.find('\0') == value.npos ? value : std::string();
}
}

bool DetailOffer::Matches(const std::string& url, bool secure) const
{
    return WebsiteOrigin(origin) && ProtocolOrigin(url) == origin && SecureOrigin(origin)
        && (secure || origin.starts_with("http://"));
}

DetailOffer Details(Profile& profile, FormHistory& forms, uint32_t enabled, const std::string& url,
    bool secure, bool passwords, const Json& message)
{
    using namespace autofill;
    DetailOffer offer;
    if (!message.is_object() || !message.contains("topFrame") || message["topFrame"] != true) return {};
    offer.origin = Field(message, "frameOrigin");
    if (!offer.Matches(url, secure)) return {};
    const auto type = Field(message, "type");
    if (passwords) {
        if (!(enabled & Logins)) return {};
        if (type == "field") offer.kind = DetailOffer::Password;
        else if (type == "submit" && SavePasswordsInForce(profile, false) && !profile.passwordNever.contains(offer.origin)) {
            offer.login = {offer.origin, Field(message, "username", 4096), Field(message, "password", 65536)};
            if (offer.login.password.empty()) return {};
            offer.kind = DetailOffer::SavePassword;
            offer.summary = offer.login.user;
        }
        return offer;
    }
    if (!(enabled & Forms)) return {};
    const auto host = HostOf(offer.origin);
    if (type == "submit") {
        auto history = message.find("history");
        if (profile.formHistory && history != message.end() && history->is_array()) {
            std::vector<std::pair<std::string, std::string>> fields;
            for (const auto& row : *history) {
                if (row.is_array() && row.size() == 2 && row[0].is_string() && row[1].is_string())
                    fields.emplace_back(row[0].get<std::string>(), row[1].get<std::string>());
                if (fields.size() >= 50) break;
            }
            if (!fields.empty()) forms.Remember(host, fields, std::time(nullptr));
        }
        const auto address = message.find("address");
        if (!AutoFillInForce(profile, false) || address == message.end() || !address->is_object()) return {};
        offer.address = AddressFromJSON(*address);
        if (!AddressWorthSaving(offer.address)) return {};
        for (const auto& saved : profile.autoFillAddresses)
            if (AddressCovers(saved, offer.address)) return {};
        offer.kind = DetailOffer::SaveAddress;
        offer.summary = AddressName(offer.address) + "\n" + AddressSummary(offer.address);
        return offer;
    }
    if (type != "field") return {};
    const auto kind = Field(message, "kind");
    if (kind != "history" && kind != "address") return {};
    std::vector<std::string> keys;
    if (auto list = message.find("keys"); list != message.end() && list->is_array())
        for (auto& key : *list)
            if (keys.size() < 40 && key.is_string()) keys.push_back(key.get<std::string>());
    if (kind == "address" && AutoFillInForce(profile, false)) {
        offer.kind = DetailOffer::Address;
        offer.entries = AddressEntries(profile.autoFillAddresses, keys, Field(message, "field"));
        for (auto& item : offer.entries) item.values = ValuesForKeys(item.values, kind, keys);
    }
    const auto name = Field(message, "history");
    if (offer.entries.empty() && profile.formHistory && !name.empty()) {
        offer.entries = HistoryEntries(forms.Values(name, host));
        offer.kind = DetailOffer::HistoryValue;
    }
    if (offer.entries.empty()) return {};
    return offer;
}

bool PopulateSignIns(DetailOffer& offer, LocalSignIns& store)
{
    if (!offer.SignIn()) return false;
    std::vector<Login> saved;
    if (!store.LoginsFor(offer.origin, saved)) return false;
    bool unchanged = false;
    for (auto& item : saved) {
        if (offer.Saving()) {
            if (offer.login.user == item.user) {
                offer.update = true;
                unchanged = item.password == offer.login.password;
            }
        } else {
            // No passwords in the list. Look up the chosen one again,
            // after user verification.
            offer.entries.push_back({item.user, {}, item.user, {}});
        }
        Erase(item.password);
    }
    return offer.Saving() ? !unchanged : !offer.entries.empty();
}

bool SaveAddress(const DetailOffer& offer, Profile& profile)
{
    if (offer.kind != DetailOffer::SaveAddress || !AutoFillInForce(profile, false)
        || profile.autoFillAddresses.size() >= 1000) return false;
    for (const auto& saved : profile.autoFillAddresses)
        if (autofill::AddressCovers(saved, offer.address)) return true;
    auto address = offer.address;
    address.id = autofill::NewID();
    address.added = std::time(nullptr);
    profile.autoFillAddresses.push_back(std::move(address));
    return true;
}

std::string FillDetail(const DetailOffer& offer, size_t choice, LocalSignIns& store)
{
    if (offer.Saving() || choice >= offer.entries.size()) return {};
    const auto& entry = offer.entries[choice];
    if (offer.kind != DetailOffer::Password) return entry.values;
    std::vector<Login> logins;
    if (!store.LoginsFor(offer.origin, logins)) return {};
    std::string result;
    for (auto& item : logins) {
        if (item.user == entry.label)
            result = Json{{"username", item.user}, {"password", item.password}}.dump(-1, ' ', true);
        Erase(item.password);
    }
    return result;
}
}
