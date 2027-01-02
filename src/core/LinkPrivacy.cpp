#include "LinkPrivacy.h"
#include "Address.h"
#include "PrivacyStats.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <regex>

namespace summit::linkprivacy {

namespace {

struct Parts {
    std::string scheme, host;
    std::string path; // path and query, without the fragment
    std::string_view pathOnly() const { return std::string_view(path).substr(0, std::min(path.find('?'), path.size())); }
};

std::string Lower(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::optional<Parts> Split(std::string_view url)
{
    const size_t colon = url.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    Parts parts;
    parts.scheme = Lower(url.substr(0, colon));
    if (parts.scheme != "http" && parts.scheme != "https") return std::nullopt;
    std::string_view rest = url.substr(colon + 3);
    if (const size_t hash = rest.find('#'); hash != std::string_view::npos) rest = rest.substr(0, hash);
    const size_t slash = rest.find_first_of("/?");
    std::string_view authority = rest.substr(0, slash);
    parts.path = slash == std::string_view::npos ? "/" : std::string(rest.substr(slash));
    if (!parts.path.empty() && parts.path.front() == '?') parts.path.insert(0, "/");
    if (const size_t at = authority.rfind('@'); at != std::string_view::npos) authority = authority.substr(at + 1);
    if (!authority.empty() && authority.front() == '[') {
        const size_t close = authority.find(']');
        parts.host = Lower(authority.substr(0, close == std::string_view::npos ? authority.size() : close + 1));
    } else
        parts.host = Lower(authority.substr(0, authority.find(':')));
    if (parts.host.empty()) return std::nullopt;
    return parts;
}

bool Glob(std::string_view pattern, std::string_view text)
{
    // Iterative '*' matching with backtracking to the last star.
    size_t p = 0, t = 0, star = std::string_view::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (p < pattern.size() && pattern[p] == text[t]) {
            ++p;
            ++t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++mark;
        } else
            return false;
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

std::vector<MatchPattern> Patterns(const nlohmann::json& list)
{
    std::vector<MatchPattern> patterns;
    if (!list.is_array()) return patterns;
    for (const auto& item : list)
        if (item.is_string())
            if (auto pattern = ParseMatchPattern(item.get<std::string>())) patterns.push_back(std::move(*pattern));
    return patterns;
}

bool MatchesParts(const MatchPattern& pattern, const Parts& parts)
{
    if (pattern.scheme != "*" && pattern.scheme != parts.scheme) return false;
    if (!pattern.host.empty()) {
        const std::string& host = pattern.host;
        if (parts.host != host && !(pattern.subdomains && parts.host.size() > host.size()
                && parts.host.compare(parts.host.size() - host.size(), host.size(), host) == 0
                && parts.host[parts.host.size() - host.size() - 1] == '.'))
            return false;
    }
    return Glob(pattern.path, parts.path);
}

// The address is split once for all the patterns of the lists (a few hundred
// of them run on every navigation that leaves a site, on its way to the
// first paint).
bool AnyMatch(const std::vector<MatchPattern>& patterns, const Parts& parts)
{
    return std::any_of(patterns.begin(), patterns.end(), [&](const auto& pattern) { return MatchesParts(pattern, parts); });
}

bool AppliesTo(const ParameterRule& rule, const Parts& parts)
{
    return AnyMatch(rule.include, parts) && !AnyMatch(rule.exclude, parts);
}

bool AddParameterRules(std::vector<ParameterRule>& rules, std::string_view json, std::string* error)
{
    const auto value = nlohmann::json::parse(json, nullptr, false);
    if (!value.is_array()) {
        if (error) *error = "not a JSON array";
        return false;
    }
    std::vector<ParameterRule> parsed;
    for (const auto& item : value) {
        if (!item.is_object()) continue;
        ParameterRule rule;
        rule.include = Patterns(item.value("include", nlohmann::json::array()));
        rule.exclude = Patterns(item.value("exclude", nlohmann::json::array()));
        if (const auto params = item.find("params"); params != item.end() && params->is_array())
            for (const auto& name : *params)
                if (name.is_string() && !name.get<std::string>().empty()) rule.params.push_back(name.get<std::string>());
        if (!rule.include.empty() && !rule.params.empty()) parsed.push_back(std::move(rule));
    }
    if (parsed.empty()) {
        if (error) *error = "no rules";
        return false;
    }
    rules.insert(rules.end(), parsed.begin(), parsed.end());
    return true;
}

bool IsHTTPURL(std::string_view url)
{
    return Split(url).has_value();
}

} // namespace

std::optional<MatchPattern> ParseMatchPattern(std::string_view text)
{
    if (text == "<all_urls>") return MatchPattern { "*", "", false, "/*" };
    const size_t colon = text.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    MatchPattern pattern;
    pattern.scheme = Lower(text.substr(0, colon));
    if (pattern.scheme != "*" && pattern.scheme != "http" && pattern.scheme != "https") return std::nullopt;
    const std::string_view rest = text.substr(colon + 3);
    const size_t slash = rest.find('/');
    if (slash == std::string_view::npos) return std::nullopt;
    std::string host = Lower(rest.substr(0, slash));
    if (host == "*")
        host.clear();
    else if (host.rfind("*.", 0) == 0) {
        pattern.subdomains = true;
        host.erase(0, 2);
    }
    if (host.find('*') != std::string::npos) return std::nullopt;
    pattern.host = std::move(host);
    pattern.path = std::string(rest.substr(slash));
    return pattern;
}

bool MatchPattern::Matches(std::string_view url) const
{
    const auto parts = Split(url);
    return parts && MatchesParts(*this, *parts);
}

bool ParameterRule::AppliesTo(std::string_view url) const
{
    const auto parts = Split(url);
    return parts && linkprivacy::AppliesTo(*this, *parts);
}

std::string HostOf(std::string_view url)
{
    const auto parts = Split(url);
    return parts ? parts->host : std::string();
}

std::string PercentDecode(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1]))
            && std::isxdigit(static_cast<unsigned char>(text[i + 2]))) {
            out += static_cast<char>(std::stoi(std::string(text.substr(i + 1, 2)), nullptr, 16));
            i += 2;
        } else if (text[i] == '+')
            out += ' ';
        else
            out += text[i];
    }
    return out;
}

std::optional<std::string> Base64Decode(std::string_view text)
{
    // Count the useful symbols before allocating. Session state can be
    // several MiB across tabs, and each tab keeps its decoded buffer.
    static constexpr uint8_t skip = 64, invalid = 65;
    static constexpr auto values = [] {
        std::array<uint8_t, 256> table;
        table.fill(invalid);
        constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (size_t i = 0; i < alphabet.size(); ++i) table[static_cast<unsigned char>(alphabet[i])] = uint8_t(i);
        table['-'] = 62;
        table['_'] = 63;
        table['='] = table['\r'] = table['\n'] = skip;
        return table;
    }();
    size_t symbols = 0;
    for (unsigned char c : text) {
        if (values[c] == invalid) return std::nullopt;
        if (values[c] != skip) ++symbols;
    }
    std::string out;
    out.reserve(symbols / 4 * 3 + symbols % 4 * 3 / 4);
    uint32_t buffer = 0;
    int bits = 0;
    for (unsigned char c : text) {
        const auto value = values[c];
        if (value == skip) continue;
        buffer = (buffer << 6) | value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((buffer >> bits) & 0xff);
        }
    }
    return out;
}

std::optional<std::string> QueryValue(std::string_view url, std::string_view name)
{
    const auto parts = Split(url);
    if (!parts) return std::nullopt;
    const size_t question = parts->path.find('?');
    if (question == std::string::npos) return std::nullopt;
    std::string_view query = std::string_view(parts->path).substr(question + 1);
    while (!query.empty()) {
        const size_t amp = query.find('&');
        const std::string_view pair = query.substr(0, amp);
        const size_t equals = pair.find('=');
        const std::string_view key = pair.substr(0, equals);
        if (key == name || PercentDecode(key) == name)
            return equals == std::string_view::npos ? std::string() : PercentDecode(pair.substr(equals + 1));
        if (amp == std::string_view::npos) break;
        query = query.substr(amp + 1);
    }
    return std::nullopt;
}

size_t RemoveParameters(std::string& url, const std::vector<std::string>& names)
{
    const size_t hash = url.find('#');
    const std::string fragment = hash == std::string::npos ? std::string() : url.substr(hash);
    std::string base = url.substr(0, hash);
    const size_t question = base.find('?');
    if (question == std::string::npos) return 0;
    const std::string query = base.substr(question + 1);
    base.erase(question);
    auto listed = [&](std::string_view key) {
        const std::string decoded = PercentDecode(key);
        for (const auto& name : names) {
            if (!name.empty() && name.back() == '*') {
                const std::string_view prefix(name.data(), name.size() - 1);
                if (key.starts_with(prefix) || decoded.starts_with(prefix)) return true;
            } else if (key == name || decoded == name)
                return true;
        }
        return false;
    };
    std::string kept;
    size_t removed = 0, start = 0;
    while (start <= query.size()) {
        const size_t amp = query.find('&', start);
        const std::string_view pair = std::string_view(query).substr(start, amp == std::string::npos ? std::string::npos : amp - start);
        if (!pair.empty()) {
            if (listed(pair.substr(0, pair.find('='))))
                ++removed;
            else {
                if (!kept.empty()) kept += '&';
                kept += pair;
            }
        }
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    if (!removed) return 0;
    url = base + (kept.empty() ? std::string() : "?" + kept) + fragment;
    return removed;
}

bool SameSite(std::string_view a, std::string_view b)
{
    const std::string first = RegistrableDomain(a), second = RegistrableDomain(b);
    return !first.empty() && first == second;
}

bool Rules::AddQueryFilter(std::string_view json, std::string* error)
{
    return AddParameterRules(fQuery, json, error);
}

bool Rules::AddCleanURLs(std::string_view json, std::string* error)
{
    return AddParameterRules(fClean, json, error);
}

bool Rules::AddDebounce(std::string_view json, std::string* error)
{
    const auto value = nlohmann::json::parse(json, nullptr, false);
    if (!value.is_array()) {
        if (error) *error = "not a JSON array";
        return false;
    }
    std::vector<DebounceRule> parsed;
    for (const auto& item : value) {
        if (!item.is_object()) continue;
        DebounceRule rule;
        rule.include = Patterns(item.value("include", nlohmann::json::array()));
        rule.exclude = Patterns(item.value("exclude", nlohmann::json::array()));
        const std::string action = item.value("action", std::string("redirect"));
        if (action == "redirect") rule.action = DebounceRule::Action::Redirect;
        else if (action == "base64,redirect") rule.action = DebounceRule::Action::Base64Redirect;
        else if (action == "regex-path") rule.action = DebounceRule::Action::RegexPath;
        else if (action == "regex-path-template") rule.action = DebounceRule::Action::RegexPathTemplate;
        else continue;
        rule.param = item.value("param", std::string());
        rule.prependScheme = item.value("prepend_scheme", std::string());
        rule.urlTemplate = item.value("redirect_url_template", std::string());
        rule.amp = item.value("pref", std::string()) == "brave.de_amp.enabled";
        if (rule.include.empty() || rule.param.empty()) continue;
        if (!rule.prependScheme.empty() && rule.prependScheme != "http" && rule.prependScheme != "https") continue;
        if (rule.action == DebounceRule::Action::RegexPath || rule.action == DebounceRule::Action::RegexPathTemplate) {
            try {
                std::regex check(rule.param);
                (void)check;
            } catch (const std::regex_error&) {
                continue;
            }
            if (rule.action == DebounceRule::Action::RegexPathTemplate && rule.urlTemplate.empty()) continue;
        }
        parsed.push_back(std::move(rule));
    }
    if (parsed.empty()) {
        if (error) *error = "no rules";
        return false;
    }
    fDebounce.insert(fDebounce.end(), parsed.begin(), parsed.end());
    return true;
}

std::optional<std::string> Rules::CleanNavigation(std::string_view url, std::string_view sourceURL) const
{
    if (!IsHTTPURL(url) || url.find('?') == std::string_view::npos) return std::nullopt;
    // Brave's rule: only between sites. A site's own links keep their
    // parameters (it already knows where the user is).
    if (!sourceURL.empty() && SameSite(sourceURL, url)) return std::nullopt;
    const auto parts = Split(url);
    if (!parts) return std::nullopt;
    std::vector<std::string> names;
    for (const auto& rule : fQuery)
        if (AppliesTo(rule, *parts)) names.insert(names.end(), rule.params.begin(), rule.params.end());
    if (names.empty()) return std::nullopt;
    std::string cleaned(url);
    if (!RemoveParameters(cleaned, names)) return std::nullopt;
    return cleaned;
}

std::string ForSharing(const Rules* rules, std::string_view url)
{
    // Before the lists are there no parameter is known to be a tracker's.
    static const Rules none {};
    return (rules ? *rules : none).CleanForSharing(url);
}

std::string Rules::CleanForSharing(std::string_view url) const
{
    if (!IsHTTPURL(url)) return std::string(url);
    // Nobody else needs a name and password.
    auto cleaned = WithoutUserInfo(url);
    // Campaign parameters a shared link never needs (Copy Clean Link keeps
    // everything else a page may need: ids, search terms, positions).
    std::vector<std::string> names { "utm_*", "fbclid", "gclid", "dclid", "gbraid", "wbraid", "msclkid", "mc_cid", "mc_eid",
        "igshid", "igsh", "_hsenc", "_hsmi", "mkt_tok", "yclid", "twclid", "ttclid", "li_fat_id" };
    const auto parts = Split(url);
    if (!parts) return cleaned;
    for (const auto& rules : { &fQuery, &fClean })
        for (const auto& rule : *rules)
            if (AppliesTo(rule, *parts)) names.insert(names.end(), rule.params.begin(), rule.params.end());
    RemoveParameters(cleaned, names);
    return cleaned;
}

std::string CopiedAddress(const Rules* rules, std::string_view url, bool removeTrackingParameters, bool privateOrTor)
{
    return removeTrackingParameters || privateOrTor ? ForSharing(rules, url) : WithoutUserInfo(url);
}

std::optional<std::string> Rules::DebounceOnce(std::string_view url, bool amp) const
{
    const auto parts = Split(url);
    if (!parts) return std::nullopt;
    for (const auto& rule : fDebounce) {
        if ((rule.amp && !amp) || !AnyMatch(rule.include, *parts) || AnyMatch(rule.exclude, *parts)) continue;
        std::string destination;
        switch (rule.action) {
        case DebounceRule::Action::Redirect: {
            auto value = QueryValue(url, rule.param);
            if (!value) continue;
            destination = *value;
            break;
        }
        case DebounceRule::Action::Base64Redirect: {
            auto value = QueryValue(url, rule.param);
            if (!value) continue;
            auto decoded = Base64Decode(*value);
            if (!decoded) continue;
            destination = *decoded;
            break;
        }
        case DebounceRule::Action::RegexPath:
        case DebounceRule::Action::RegexPathTemplate: {
            std::smatch match;
            const std::string path(parts->pathOnly());
            std::regex regex;
            try {
                regex = std::regex(rule.param);
            } catch (const std::regex_error&) {
                continue;
            }
            if (!std::regex_match(path, match, regex) || match.size() < 2) continue;
            if (rule.action == DebounceRule::Action::RegexPath) {
                for (size_t i = 1; i < match.size(); ++i) destination += match[i].str();
            } else {
                destination = rule.urlTemplate;
                for (size_t i = match.size() - 1; i >= 1; --i) {
                    const std::string token = "$" + std::to_string(i);
                    for (size_t at = destination.find(token); at != std::string::npos; at = destination.find(token, at))
                        destination.replace(at, token.size(), match[i].str()), at += match[i].length();
                }
            }
            // Captures are usually escaped addresses ("https%3A%2F%2F…").
            if (destination.find("://") == std::string::npos && destination.find("%3A") != std::string::npos)
                destination = PercentDecode(destination);
            break;
        }
        }
        if (!rule.prependScheme.empty() && destination.find("://") == std::string::npos)
            destination = rule.prependScheme + "://" + destination;
        const auto target = Split(destination);
        // Only to an http(s) page on another site than the redirector.
        if (!target || SameSite(parts->host, target->host)) continue;
        return destination;
    }
    return std::nullopt;
}

std::optional<std::string> Rules::Debounce(std::string_view url, bool amp, std::string* redirector) const
{
    std::string current(url);
    bool changed = false;
    for (int hop = 0; hop < 5; ++hop) {
        auto next = DebounceOnce(current, amp);
        if (!next || *next == current) break;
        if (!changed && redirector) *redirector = HostOf(current);
        current = std::move(*next);
        changed = true;
    }
    if (!changed) return std::nullopt;
    return current;
}

} // namespace summit::linkprivacy
