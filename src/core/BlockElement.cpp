#include "core/BlockElement.h"
#include "core/ContentBlockerService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace summit::blockelement {
using nlohmann::json;
namespace {
std::string_view Trimmed(std::string_view text)
{
    const auto from = text.find_first_not_of(" \t");
    return from == text.npos ? std::string_view() : text.substr(from, text.find_last_not_of(" \t") - from + 1);
}

bool Plain(std::string_view text)
{
    return std::ranges::none_of(text, [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}

// Also right for text that is not UTF-8, which would throw otherwise.
std::string Quoted(const std::string& text) { return json(text).dump(-1, ' ', true, json::error_handler_t::replace); }
}

std::string StartScript(const std::string& source, double x, double y)
{
    // Numbers of JavaScript whatever the locale.
    const auto number = [](double value) { return std::isfinite(value) ? json(std::round(value * 10) / 10).dump() : std::string("NaN"); };
    return source + "\n;JSON.stringify(summitPicker.start(" + number(x) + ", " + number(y) + "))";
}

std::string StateScript() { return "JSON.stringify(globalThis.summitPicker ? summitPicker.state() : {state: 'cancelled'})"; }
std::string PreviewScript(const std::string& selector) { return "JSON.stringify(summitPicker.preview(" + Quoted(selector) + "))"; }

std::string FinishScript(const std::string& keep)
{
    return "if (globalThis.summitPicker) { summitPicker.finish();" + (keep.empty() ? std::string() : " summitPicker.preview(" + Quoted(keep) + ");") + " } ''";
}

bool Started(std::string_view answer)
{
    const auto result = json::parse(answer, nullptr, false);
    return result.is_boolean() && result.get<bool>();
}

State ParseState(std::string_view answer)
{
    State result;
    const auto told = json::parse(answer, nullptr, false);
    if (!told.is_object() || !told.contains("state") || !told["state"].is_string()) return result;
    const auto& state = told["state"].get_ref<const std::string&>();
    if (state == "picking") result.state = State::Picking;
    if (state != "picked") return result;
    result.state = State::Picked;
    if (const auto found = told.find("candidates"); found != told.end() && found->is_array())
        for (const auto& entry : *found) {
            if (!entry.is_object() || !entry.contains("selector") || !entry["selector"].is_string()) continue;
            auto selector = entry["selector"].get<std::string>();
            // One line each: another would be a rule of its own.
            if (selector.empty() || selector.size() > 2000 || !Plain(selector) || result.candidates.size() == 20) continue;
            const auto count = entry.find("count");
            result.candidates.emplace_back(std::move(selector), count != entry.end() && count->is_number_integer() ? std::clamp<int64_t>(count->get<int64_t>(), 0, 1000000) : 0);
        }
    return result;
}

int ParsePreview(std::string_view answer)
{
    const auto count = json::parse(answer, nullptr, false);
    return count.is_number_integer() ? int(std::clamp<int64_t>(count.get<int64_t>(), -1, 1000000)) : -1;
}

std::string RuleHost(std::string_view url)
{
    const auto scheme = url.find("://");
    if (scheme == url.npos) return {};
    auto host = url.substr(scheme + 3);
    host = host.substr(0, host.find_first_of("/?#"));
    if (const auto at = host.rfind('@'); at != host.npos) host.remove_prefix(at + 1);
    if (host.starts_with('[')) host = host.substr(1, host.find(']') - 1);
    else host = host.substr(0, host.find(':'));
    std::string result(host);
    std::ranges::transform(result, result.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; });
    return result;
}

std::string Rule(const std::string& host, const std::string& selector) { return host + "##" + selector; }

std::string Selector(std::string_view rule)
{
    const auto at = rule.find("##");
    return at == rule.npos ? std::string() : std::string(Trimmed(rule.substr(at + 2)));
}

bool AppliesTo(std::string_view rule, std::string_view host)
{
    const auto at = rule.find("##");
    if (at == rule.npos) return false;
    auto domains = Trimmed(rule.substr(0, at));
    if (domains.empty()) return true;
    bool named = false, applies = false;
    while (!domains.empty()) {
        const auto comma = std::min(domains.find(','), domains.size());
        auto domain = Trimmed(domains.substr(0, comma));
        domains.remove_prefix(std::min(comma + 1, domains.size()));
        const bool except = domain.starts_with('~');
        if (except) domain.remove_prefix(1);
        else named = true;
        const bool here = !domain.empty() && (host == domain || (host.size() > domain.size() && host.ends_with(domain) && host[host.size() - domain.size() - 1] == '.'));
        if (here && except) return false;
        applies |= here;
    }
    return applies || !named;
}

std::string Problem(const std::string& rule)
{
    if (Trimmed(rule).empty()) return "Enter a rule.";
    if (!Plain(Trimmed(rule))) return "A rule is one line.";
    const auto problems = ContentBlockerService::Problems(rule);
    return problems.empty() ? std::string() : "Summit cannot apply this rule: " + problems.front().second;
}

std::string CountText(int elements) { return std::to_string(elements) + (elements == 1 ? " element" : " elements"); }

std::string PreviewText(int elements)
{
    return elements < 0 ? "That is not a selector the page understands."
        : elements == 0 ? "The rule matches nothing on this page." : "Hides " + CountText(elements) + " on this page.";
}
}
