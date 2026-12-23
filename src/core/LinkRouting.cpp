#include "LinkRouting.h"

#include <algorithm>
#include <cctype>

namespace summit::routing {

namespace {

using json = nlohmann::json;

std::string Lower(std::string_view text)
{
    std::string out(text);
    for (auto& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}

std::string_view Trim(std::string_view text)
{
    const auto space = [](char c) { return c == ' ' || (c >= '\t' && c <= '\r'); };
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

bool Digits(std::string_view text)
{
    return !text.empty() && text.find_first_not_of("0123456789") == std::string_view::npos;
}

bool PlainIPv4(std::string_view host)
{
    int parts = 0;
    while (true) {
        const size_t dot = host.find('.');
        const auto part = host.substr(0, dot);
        if (!Digits(part) || part.size() > 3 || (part.size() > 1 && part[0] == '0') || std::stoi(std::string(part)) > 255) return false;
        ++parts;
        if (dot == std::string_view::npos) break;
        host.remove_prefix(dot + 1);
    }
    return parts == 4;
}

// A host as the engine would show it: ASCII letters, digits, "-", "_", ".",
// or an IPv6 literal. One trailing dot goes.
std::optional<std::string> StrictHost(std::string_view text)
{
    auto host = Lower(text);
    if (host.size() > 2 && host.front() == '[' && host.back() == ']')
        return host.find_first_not_of("0123456789abcdef:.", 1) == host.size() - 1 && host.find(':') != std::string::npos
            ? std::optional(host) : std::nullopt;
    if (!host.empty() && host.back() == '.') host.pop_back();
    if (host.empty() || host.size() > 253) return std::nullopt;
    size_t start = 0;
    std::string_view last;
    while (true) {
        const size_t dot = host.find('.', start);
        const auto label = std::string_view(host).substr(start, dot == std::string::npos ? dot : dot - start);
        if (label.empty() || label.size() > 63) return std::nullopt;
        for (char c : label) if (!(std::isalnum(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 0x80) && c != '-' && c != '_') return std::nullopt;
        last = label;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    // Engines read a host whose last label is a number as IPv4 in any of its
    // odd forms (0x7f.1, 2130706433); only the plain one is taken.
    const bool number = Digits(last) || (last.starts_with("0x") && last.find_first_not_of("0123456789abcdef", 2) == std::string_view::npos);
    if (number && !PlainIPv4(host)) return std::nullopt;
    return host;
}

bool AddressHost(std::string_view host) { return host.starts_with('[') || PlainIPv4(host); }

std::string_view WithoutWWW(std::string_view host)
{
    return host.starts_with("www.") && host.find('.', 4) != std::string_view::npos ? host.substr(4) : host;
}

bool HostMatches(std::string_view host, std::string_view site)
{
    host = WithoutWWW(host);
    return host == site || (!AddressHost(host) && host.size() > site.size() + 1 && host.ends_with(site) && host[host.size() - site.size() - 1] == '.');
}

// "*" stands for any text; linear in the text for each piece.
bool Glob(std::string_view glob, std::string_view text)
{
    const size_t star = glob.find('*');
    if (star == std::string_view::npos) return glob == text;
    if (!text.starts_with(glob.substr(0, star))) return false;
    text.remove_prefix(star);
    glob.remove_prefix(star + 1);
    while (true) {
        const size_t next = glob.find('*');
        if (next == std::string_view::npos) return text.ends_with(glob);
        const auto piece = glob.substr(0, next);
        const size_t at = text.find(piece);
        if (at == std::string_view::npos) return false;
        text.remove_prefix(at + piece.size());
        glob.remove_prefix(next + 1);
    }
}

// A typed pattern's or site's host and path, without a scheme.
std::string_view WithoutScheme(std::string_view text)
{
    for (std::string_view scheme : { "https://", "http://", "*://" })
        if (text.size() >= scheme.size() && Lower(text.substr(0, scheme.size())) == scheme) return text.substr(scheme.size());
    return text;
}

std::optional<std::string> TypedHost(std::string_view typed)
{
    auto text = WithoutScheme(Trim(typed));
    if (text.starts_with("*.")) text.remove_prefix(2);
    text = text.substr(0, text.find_first_of("/?#"));
    if (text.find('.') == std::string_view::npos && Lower(text) != "localhost" && !text.starts_with('[')) return std::nullopt;
    const auto host = StrictHost(text);
    return host ? std::optional(std::string(WithoutWWW(*host))) : std::nullopt;
}

Match ParseMatch(std::string_view name)
{
    return name == "any" ? Match::Any : name == "pattern" ? Match::Pattern : name == "contains" ? Match::Contains : Match::Site;
}

Target ParseTarget(std::string_view name)
{
    for (auto target : { Target::Tab, Target::Window, Target::PrivateWindow, Target::SmallWindow })
        if (name == TargetName(target)) return target;
    return Target::Default;
}

std::string Text(const json& object, const char* key, size_t limit = 256)
{
    const auto item = object.find(key);
    if (item == object.end() || !item->is_string()) return {};
    auto text = item->get<std::string>();
    return text.size() <= limit ? text : std::string();
}

bool Flag(const json& object, const char* key, bool fallback)
{
    const auto item = object.find(key);
    return item != object.end() && item->is_boolean() ? item->get<bool>() : fallback;
}

json RuleJson(const Rule& rule)
{
    json item = { { "match", MatchName(rule.match) }, { "to", TargetName(rule.target) } };
    if (!rule.enabled) item["enabled"] = false;
    if (rule.pages) item["pages"] = true;
    for (const auto& [key, value] : { std::pair<const char*, const std::string&>("text", rule.text), { "source", rule.source },
             { "profile", rule.profile }, { "container", rule.container }, { "space", rule.space } })
        if (!value.empty()) item[key] = value;
    return item;
}

Rule RuleFromJson(const json& item)
{
    Rule rule;
    rule.enabled = Flag(item, "enabled", true);
    rule.pages = Flag(item, "pages", false);
    rule.match = ParseMatch(Text(item, "match"));
    rule.target = ParseTarget(Text(item, "to"));
    rule.text = Text(item, "text", kMaxText);
    rule.source = Text(item, "source");
    rule.profile = Text(item, "profile");
    rule.container = Text(item, "container");
    rule.space = Text(item, "space");
    return rule;
}

} // namespace

const char* MatchName(Match match)
{
    switch (match) {
    case Match::Any: return "any";
    case Match::Pattern: return "pattern";
    case Match::Contains: return "contains";
    case Match::Site: break;
    }
    return "site";
}

const char* TargetName(Target target)
{
    switch (target) {
    case Target::Tab: return "tab";
    case Target::Window: return "window";
    case Target::PrivateWindow: return "private";
    case Target::SmallWindow: return "small";
    case Target::Default: break;
    }
    return "default";
}

std::optional<StrictAddress> ReadAddress(std::string_view url)
{
    if (url.size() > 64 * 1024) return std::nullopt;
    for (unsigned char c : url) if (c <= 0x20 || c == 0x7F || c == '\\') return std::nullopt;
    const size_t colon = url.find("://");
    if (colon == std::string_view::npos) return std::nullopt;
    StrictAddress address;
    address.scheme = Lower(url.substr(0, colon));
    if (address.scheme != "http" && address.scheme != "https") return std::nullopt;
    auto rest = url.substr(colon + 3);
    if (const size_t hash = rest.find('#'); hash != std::string_view::npos) {
        address.fragment = std::string(rest.substr(hash + 1));
        rest = rest.substr(0, hash);
    }
    const size_t end = rest.find_first_of("/?");
    auto authority = rest.substr(0, end);
    if (end != std::string_view::npos) address.path = std::string(rest.substr(end));
    if (address.path.empty() || address.path.front() != '/') address.path.insert(address.path.begin(), '/');
    if (authority.find('@') != std::string_view::npos) return std::nullopt;
    const size_t bracket = authority.rfind(']');
    const size_t port = authority.find(':', bracket == std::string_view::npos ? 0 : bracket);
    if (port != std::string_view::npos) {
        const auto digits = authority.substr(port + 1);
        if (!Digits(digits) || digits.size() > 5) return std::nullopt;
        const int value = std::stoi(std::string(digits));
        if (value < 1 || value > 65535) return std::nullopt;
        address.port = value == (address.scheme == "https" ? 443 : 80) ? 0 : value;
        authority = authority.substr(0, port);
    }
    auto host = StrictHost(authority);
    if (!host) return std::nullopt;
    address.host = std::move(*host);
    return address;
}

Rule Cleaned(Rule rule)
{
    rule.source = Lower(Trim(rule.source));
    rule.text = std::string(Trim(rule.text));
    for (auto* name : { &rule.profile, &rule.container, &rule.space }) *name = std::string(Trim(*name));
    if (rule.match == Match::Any) rule.text.clear();
    if (rule.match == Match::Site)
        if (auto host = TypedHost(rule.text)) rule.text = std::move(*host);
    if (rule.match == Match::Pattern) {
        const auto text = std::string(WithoutScheme(rule.text));
        const size_t slash = text.find('/');
        rule.text = Lower(text.substr(0, slash)) + (slash == std::string::npos ? std::string("/*") : text.substr(slash));
        if (rule.text.starts_with("www.")) rule.text.erase(0, 4);
    }
    if (rule.match == Match::Contains) rule.text = Lower(WithoutScheme(rule.text));
    // A private window is in no container and no space. With a name another
    // device lacks, the link would open there in an ordinary tab.
    if (rule.target == Target::PrivateWindow) rule.container.clear(), rule.space.clear();
    return rule;
}

HostRewrite Cleaned(HostRewrite rewrite)
{
    for (auto* text : { &rewrite.from, &rewrite.to }) {
        auto host = WithoutScheme(Trim(*text));
        host = host.substr(0, host.find_first_of("/?#"));
        *text = StrictHost(host).value_or(std::string(host));
    }
    return rewrite;
}

std::string Problem(const Rule& typed)
{
    const auto rule = Cleaned(typed);
    if (rule.text.size() > kMaxText) return "The text is too long.";
    if (rule.match == Match::Any) return rule.source.empty() ? "A rule for every link needs an application. Use the setting for other links instead." : "";
    if (rule.match == Match::Site) return TypedHost(rule.text) ? "" : "Type a site, such as example.com.";
    if (rule.match == Match::Contains)
        return rule.text.find_first_not_of(" /?#.:;,&=*") == std::string::npos ? "Type some text that is part of the address." : "";
    const auto host = rule.text.substr(0, rule.text.find('/'));
    if (host == "*") return "";
    const auto name = host.starts_with("*.") ? std::string_view(host).substr(2) : std::string_view(host);
    return StrictHost(name) ? "" : "Type a pattern such as *.example.com/docs/*.";
}

std::string Problem(const HostRewrite& typed)
{
    const auto rewrite = Cleaned(typed);
    if (!StrictHost(rewrite.from) || !StrictHost(rewrite.to)) return "Type two site names, such as www.example.com and old.example.com.";
    if (rewrite.from == rewrite.to) return "Both names are the same.";
    return {};
}

bool Matches(const Rule& rule, const Link& link)
{
    if (!rule.enabled || (!link.external && !rule.pages)) return false;
    if (!rule.source.empty() && (!link.external || Lower(link.source) != rule.source)) return false;
    const auto address = ReadAddress(link.url);
    if (!address) return false;
    const auto host = WithoutWWW(address->host);
    switch (rule.match) {
    case Match::Any: return true;
    case Match::Site: return !rule.text.empty() && HostMatches(address->host, rule.text);
    case Match::Contains:
        return !rule.text.empty() && Lower(std::string(host) + (address->port ? ":" + std::to_string(address->port) : "") + address->path).find(rule.text) != std::string::npos;
    case Match::Pattern: break;
    }
    const size_t slash = rule.text.find('/');
    if (slash == std::string::npos) return false;
    const auto pattern = std::string_view(rule.text).substr(0, slash);
    const bool hostMatches = pattern == "*" || (pattern.starts_with("*.") ? HostMatches(address->host, pattern.substr(2)) : pattern == host || pattern == address->host);
    return hostMatches && Glob(std::string_view(rule.text).substr(slash), address->path);
}

Decision Route(const Rules& rules, const Link& link)
{
    const auto decide = [](const Rule& rule, int index) { return Decision { rule.target, rule.profile, rule.container, rule.space, index }; };
    for (size_t i = 0; i < rules.rules.size(); ++i)
        if (Matches(rules.rules[i], link)) return decide(rules.rules[i], int(i));
    if (link.external && rules.fallback.target != Target::Default && ReadAddress(link.url)) return decide(rules.fallback, -1);
    return {};
}

std::optional<std::string> Rewrite(const Rules& rules, std::string_view url)
{
    if (rules.rewrites.empty()) return std::nullopt;
    const auto address = ReadAddress(url);
    if (!address) return std::nullopt;
    const auto find = [&](std::string_view host) {
        return std::find_if(rules.rewrites.begin(), rules.rewrites.end(), [&](const HostRewrite& item) { return item.enabled && item.from == host; });
    };
    const auto rewrite = find(address->host);
    // A target that is itself rewritten would go round in circles.
    if (rewrite == rules.rewrites.end() || rewrite->to.empty() || find(rewrite->to) != rules.rewrites.end()) return std::nullopt;
    return address->scheme + "://" + rewrite->to + (address->port ? ":" + std::to_string(address->port) : "") + address->path
        + (address->fragment.empty() ? "" : "#" + address->fragment);
}

std::string Explain(const Rules& rules, const Link& link)
{
    if (!ReadAddress(link.url)) return "This address can't be read exactly, so no rule applies to it.";
    const auto decision = Route(rules, link);
    std::string where;
    switch (decision.target) {
    case Target::Default: where = "opens as usual"; break;
    case Target::Tab: where = "opens in a tab"; break;
    case Target::Window: where = "opens in a new window"; break;
    case Target::PrivateWindow: where = "opens in a private window"; break;
    case Target::SmallWindow: where = "opens in a small window"; break;
    }
    if (!decision.container.empty()) where += ", container " + decision.container;
    if (!decision.space.empty()) where += ", space " + decision.space;
    if (!decision.profile.empty()) where += ", profile " + decision.profile;
    std::string who = "No rule: ";
    if (decision.rule == -1) who = "Links no rule catches: ";
    if (decision.rule >= 0) {
        const auto& rule = rules.rules[size_t(decision.rule)];
        who = "Rule " + std::to_string(decision.rule + 1) + " (" + (rule.text.empty() ? rule.source : rule.text) + "): ";
    }
    if (auto rewritten = Rewrite(rules, link.url)) where += ", as " + *rewritten;
    return who + where + ".";
}

json ToJson(const Rules& rules)
{
    json out = json::object();
    for (const auto& rule : rules.rules) out["rules"].push_back(RuleJson(rule));
    if (rules.fallback.target != Target::Default) out["fallback"] = RuleJson(rules.fallback);
    for (const auto& item : rules.rewrites) {
        json entry = { { "from", item.from }, { "to", item.to } };
        if (!item.enabled) entry["enabled"] = false;
        out["rewrites"].push_back(std::move(entry));
    }
    return out;
}

Rules FromJson(const json& data)
{
    Rules rules;
    if (!data.is_object()) return rules;
    if (const auto list = data.find("rules"); list != data.end() && list->is_array())
        for (const auto& item : *list) {
            if (!item.is_object() || rules.rules.size() >= kMaxRules) continue;
            auto rule = Cleaned(RuleFromJson(item));
            if (Problem(rule).empty()) rules.rules.push_back(std::move(rule));
        }
    if (const auto item = data.find("fallback"); item != data.end() && item->is_object()) {
        auto rule = Cleaned(RuleFromJson(*item));
        rule.match = Match::Any;
        rule.text.clear();
        rule.source.clear();
        rule.enabled = true;
        rule.pages = false;
        rules.fallback = std::move(rule);
    }
    if (const auto list = data.find("rewrites"); list != data.end() && list->is_array())
        for (const auto& item : *list) {
            if (!item.is_object() || rules.rewrites.size() >= kMaxRewrites) continue;
            auto rewrite = Cleaned(HostRewrite { Flag(item, "enabled", true), Text(item, "from"), Text(item, "to") });
            if (Problem(rewrite).empty()) rules.rewrites.push_back(std::move(rewrite));
        }
    return rules;
}

} // namespace summit::routing
