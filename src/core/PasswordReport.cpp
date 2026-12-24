#include "PasswordReport.h"
#include "PasswordHealth.h"
#include "Address.h"
#include "SyncVault.h"

#include <algorithm>
#include <map>
#include <openssl/sha.h>

namespace summit {
namespace {
std::string Label(const sync::Login& login)
{
    auto site = login.origin;
    if (site.starts_with("https://")) site.erase(0, 8);
    return DisplayText(site + (login.user.empty() ? "" : " (" + login.user + ")"), 200);
}

std::string SHA1Hex(std::string_view text)
{
    unsigned char digest[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(text.data()), text.size(), digest);
    std::string result;
    for (auto byte : digest) {
        result += "0123456789ABCDEF"[byte >> 4];
        result += "0123456789ABCDEF"[byte & 15];
    }
    return result;
}

void AddField(std::string& csv, const std::string& value)
{
    if (value.find_first_of(",\"\r\n") == value.npos) {
        csv += value;
        return;
    }
    csv += '"';
    for (char c : value) {
        if (c == '"') csv += '"';
        csv += c;
    }
    csv += '"';
}
}

std::string PasswordReport(const std::vector<sync::Login>& logins, const AskRange& ask, const std::function<bool()>& cancelled)
{
    // By hash, so that no password is copied.
    std::map<std::string, std::vector<std::string>> uses;
    std::vector<std::string> weak, reused, breached;
    for (const auto& login : logins) {
        if (login.password.empty()) continue;
        uses[SHA1Hex(login.password)].push_back(Label(login));
        if (WeakPassword(login.password)) weak.push_back(Label(login));
    }
    std::string error;
    for (const auto& [hash, labels] : uses) {
        if (labels.size() > 1) reused.insert(reused.end(), labels.begin(), labels.end());
        if (!ask || !error.empty()) continue;
        if (cancelled && cancelled()) return {};
        const auto answer = ask(hash.substr(0, 5), error);
        if (!answer) {
            if (error.empty()) error = "there was no answer";
            continue;
        }
        if (const auto count = BreachCount(*answer, hash))
            for (const auto& label : labels) breached.push_back(label + ", seen " + std::to_string(count) + (count == 1 ? " time" : " times"));
    }
    std::string text;
    const auto section = [&](const char* title, const std::vector<std::string>& found) {
        if (found.empty()) return;
        text += (text.empty() ? "" : "\n") + std::string(title) + "\n";
        for (size_t i = 0; i < found.size() && i < 12; ++i) text += "  \u2022 " + found[i] + "\n";
        if (found.size() > 12) text += "  and " + std::to_string(found.size() - 12) + " more\n";
    };
    section("Found in data breaches (change these first):", breached);
    section("Used on more than one site:", reused);
    section("Weak (easy to guess):", weak);
    if (text.empty()) {
        text = logins.empty() ? "No passwords are saved." : "No weak or reused passwords were found";
        if (!logins.empty()) text += ask && error.empty() ? ", and none is known from a data breach." : ".";
        text += "\n";
    }
    if (!error.empty()) text += "\nThe breach check did not finish: " + error + ".\n";
    text.pop_back();
    return text;
}

std::string PasswordsCSV(std::vector<sync::Login> logins)
{
    std::sort(logins.begin(), logins.end(), [](const auto& a, const auto& b) { return std::tie(a.origin, a.user) < std::tie(b.origin, b.user); });
    size_t size = 32;
    for (const auto& login : logins) size += 2 * (login.origin.size() + login.user.size() + login.password.size()) + 16;
    std::string csv;
    // Never moved while it grows: no copy stays behind.
    csv.reserve(size);
    csv += "url,username,password\r\n";
    for (auto& login : logins) {
        AddField(csv, login.origin);
        csv += ',';
        AddField(csv, login.user);
        csv += ',';
        AddField(csv, login.password);
        csv += "\r\n";
        sync::Erase(login.password);
    }
    return csv;
}
}
