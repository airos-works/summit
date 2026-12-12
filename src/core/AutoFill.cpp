#include "core/AutoFill.h"

#include <algorithm>
#include <cctype>
#include <random>

namespace summit::autofill {

using nlohmann::json;

namespace {

std::string Normalized(const std::string& text)
{
    std::string result;
    bool space = false;
    for (unsigned char character : text) {
        if (std::isspace(character)) {
            space = !result.empty();
            continue;
        }
        if (space)
            result += ' ';
        space = false;
        result += static_cast<char>(std::tolower(character));
    }
    return result;
}

std::string Folded(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string Text(const json& object, const char* key)
{
    auto found = object.find(key);
    return found != object.end() && found->is_string() ? found->get<std::string>().substr(0, 1024) : std::string();
}

} // namespace

std::string NewID()
{
    static constexpr char digits[] = "0123456789abcdef";
    std::random_device random;
    std::string id;
    for (int i = 0; i < 16; ++i)
        id += digits[random() % 16];
    return id;
}

std::string AddressName(const AutoFillAddress& address)
{
    std::string name = address.givenName;
    if (!address.familyName.empty())
        name += (name.empty() ? "" : " ") + address.familyName;
    if (!address.organization.empty())
        name += (name.empty() ? "" : ", ") + address.organization;
    return name;
}

std::string AddressSummary(const AutoFillAddress& address)
{
    std::string summary;
    auto add = [&](std::string part) {
        for (size_t at; (at = part.find('\n')) != std::string::npos;)
            part.replace(at, 1, ", ");
        if (!part.empty())
            summary += (summary.empty() ? "" : ", ") + part;
    };
    add(address.street);
    add(address.city);
    add(address.region);
    add(address.postalCode);
    add(address.country);
    if (summary.empty())
        add(address.email);
    if (summary.empty())
        add(address.tel);
    return summary;
}

bool AddressCovers(const AutoFillAddress& saved, const AutoFillAddress& submitted)
{
    for (const auto& [name, field] : AutoFillAddressFields()) {
        const std::string value = Normalized(submitted.*field);
        if (value.empty())
            continue;
        // Street lines may be joined with commas on one form, with new lines
        // on another.
        std::string mine = Normalized(saved.*field), theirs = value;
        if (field == &AutoFillAddress::street) {
            std::erase_if(mine, [](char c) { return c == ',' || c == ' '; });
            std::erase_if(theirs, [](char c) { return c == ',' || c == ' '; });
        }
        if (field == &AutoFillAddress::tel) {
            std::erase_if(mine, [](char c) { return !std::isdigit(static_cast<unsigned char>(c)); });
            std::erase_if(theirs, [](char c) { return !std::isdigit(static_cast<unsigned char>(c)); });
        }
        if (mine != theirs)
            return false;
    }
    return true;
}

bool AddressWorthSaving(const AutoFillAddress& address)
{
    const bool name = !address.givenName.empty() || !address.familyName.empty();
    return (!address.street.empty() && (!address.city.empty() || !address.postalCode.empty()))
        || (name && (!address.email.empty() || !address.tel.empty()));
}

AutoFillAddress AddressFromJSON(const json& object)
{
    AutoFillAddress address;
    if (!object.is_object())
        return address;
    for (const auto& [name, field] : AutoFillAddressFields())
        address.*field = Text(object, name);
    return address;
}

json AddressValues(const AutoFillAddress& address)
{
    json values = json::object();
    for (const auto& [name, field] : AutoFillAddressFields())
        values[name] = address.*field;
    return values;
}

std::string AddressValueFor(const AutoFillAddress& address, const std::string& key)
{
    if (key == "name") {
        std::string name = address.givenName;
        if (!address.familyName.empty())
            name += (name.empty() ? "" : " ") + address.familyName;
        return name;
    }
    if (key == "street" || key == "line1" || key == "line2" || key == "line3") {
        const auto end = address.street.find('\n');
        return key == "line1" || key == "street" ? address.street.substr(0, end)
            : end == std::string::npos            ? std::string()
                                                  : address.street.substr(end + 1);
    }
    for (const auto& [name, field] : AutoFillAddressFields())
        if (key == name)
            return address.*field;
    return {};
}

std::string ValuesForKeys(const std::string& values, const std::string& kind, const std::vector<std::string>& keys)
{
    if (kind != "address" && kind != "card")
        return values;
    const json all = json::parse(values, nullptr, false);
    if (!all.is_object())
        return {};
    auto asked = [&](std::initializer_list<const char*> names) {
        return std::any_of(keys.begin(), keys.end(), [&](const std::string& key) {
            return std::any_of(names.begin(), names.end(), [&](const char* name) { return key == name; });
        });
    };
    json kept = json::object();
    for (auto& [name, value] : all.items()) {
        const bool wanted = name == "givenName" || name == "familyName" ? asked({ "name", name.c_str() })
            : name == "street"                                       ? asked({ "street", "line1", "line2", "line3" })
            : name == "ccName"                                       ? asked({ "ccName", "ccGivenName", "ccFamilyName" })
            : name == "ccMonth" || name == "ccYear"                  ? asked({ "ccExp", name.c_str() })
                                                                     : asked({ name.c_str() });
        if (wanted)
            kept[name] = value;
    }
    return kept.dump();
}

std::vector<Entry> AddressEntries(const std::vector<AutoFillAddress>& addresses, const std::vector<std::string>& keys, const std::string& focused)
{
    std::vector<Entry> entries;
    for (auto address = addresses.rbegin(); address != addresses.rend(); ++address) {
        if (!std::any_of(keys.begin(), keys.end(), [&](const std::string& key) { return !AddressValueFor(*address, key).empty(); }))
            continue;
        std::string label = AddressValueFor(*address, focused), detail;
        const std::string name = AddressName(*address), summary = AddressSummary(*address);
        if (label.empty())
            label = name.empty() ? summary : name;
        // Under a name, the address; under anything else, whose it is.
        const bool nameField = focused == "name" || focused == "givenName" || focused == "familyName" || focused == "organization";
        detail = nameField || label == name || name.empty() ? summary : name;
        if (detail == label)
            detail.clear();
        entries.push_back({ label, detail, AddressValueFor(*address, focused), AddressValues(*address).dump() });
    }
    return entries;
}

std::vector<Entry> HistoryEntries(const std::vector<std::string>& values)
{
    std::vector<Entry> entries;
    for (const auto& value : values)
        entries.push_back({ value, {}, value, json { { "historyValue", value } }.dump() });
    return entries;
}

std::vector<size_t> Filtered(const std::vector<Entry>& entries, const std::string& text, bool history)
{
    std::vector<size_t> kept;
    const std::string typed = Folded(text);
    for (size_t i = 0; i < entries.size(); ++i) {
        // What is typed keeps the entries it begins; a remembered value the
        // field already holds is not offered again.
        if (!typed.empty() && !Folded(entries[i].match).starts_with(typed))
            continue;
        if (history && entries[i].match == text)
            continue;
        kept.push_back(i);
    }
    return kept;
}

std::string HostOf(const std::string& origin)
{
    auto start = origin.find("://");
    if (start == std::string::npos)
        return {};
    std::string host = origin.substr(start + 3);
    if (host.starts_with("["))
        host = host.substr(0, host.find(']') + 1);
    else
        host = host.substr(0, host.find_first_of(":/?#"));
    return Folded(host);
}

} // namespace summit::autofill
