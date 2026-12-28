#include "TranslationModels.h"
#include "PageLanguage.h"
#include "Profile.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace summit {
namespace {
// A language as Mozilla's collection and PageLanguageKey name it: "de",
// "zh-Hans".
bool LanguageCode(const std::string& code)
{
    const auto dash = code.find('-');
    const auto language = code.substr(0, dash);
    if (language.size() < 2 || language.size() > 3
        || !std::all_of(language.begin(), language.end(), [](char c) { return c >= 'a' && c <= 'z'; })) return false;
    if (dash == std::string::npos) return true;
    const auto script = code.substr(dash + 1);
    return script.size() == 4 && script[0] >= 'A' && script[0] <= 'Z'
        && std::all_of(script.begin() + 1, script.end(), [](char c) { return c >= 'a' && c <= 'z'; });
}
}

std::vector<TranslationModel> ReadTranslationModels(const std::string& registry)
{
    using json = nlohmann::json;
    if (registry.size() > 1024 * 1024) return {};
    const auto data = json::parse(registry, nullptr, false);
    if (!data.is_object() || !data.contains("models") || !data.at("models").is_array()) return {};
    const auto& list = data.at("models");
    if (list.empty() || list.size() > 512) return {};
    std::vector<TranslationModel> result;
    std::set<std::pair<std::string, std::string>> seen;
    try {
        for (const auto& record : list) {
            if (!record.is_object()) return {};
            TranslationModel model {record.at("from").get<std::string>(), record.at("to").get<std::string>(),
                record.at("precision").get<std::string>(), {}, {}};
            if (!LanguageCode(model.from) || !LanguageCode(model.to) || model.from == model.to
                || !seen.emplace(model.from, model.to).second) return {};
            if (model.precision != "int8shiftAlphaAll" && model.precision != "int8shiftAll") return {};
            if (record.contains("version")) model.version = record.at("version").get<std::string>();
            const auto& files = record.at("files");
            if (!files.is_object()) return {};
            std::set<std::string> parts;
            for (const auto& [part, file] : files.items()) {
                if (part != "model" && part != "lex" && part != "vocab" && part != "srcvocab" && part != "trgvocab") return {};
                if (!file.is_object() || !file.at("size").is_number_unsigned()) return {};
                TranslationModelFile entry {part, file.at("url").get<std::string>(), file.at("sha256").get<std::string>(), file.at("size").get<uint64_t>()};
                // Only Mozilla's attachment host, only plain names.
                constexpr std::string_view prefix = "https://firefox-settings-attachments.cdn.mozilla.net/main-workspace/translations-models/";
                if (entry.url.compare(0, prefix.size(), prefix) || entry.url.size() > 300 || entry.url.find("..") != std::string::npos
                    || !std::all_of(entry.url.begin() + prefix.size(), entry.url.end(), [](char c) {
                        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
                            || c == '.' || c == '_' || c == '-';
                    }) || entry.sha256.size() != 64
                    || !std::all_of(entry.sha256.begin(), entry.sha256.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })
                    || !entry.size || entry.size > 128 * 1024 * 1024) return {};
                parts.insert(part);
                model.files.push_back(std::move(entry));
            }
            if (parts != std::set<std::string>{"model", "lex", "vocab"}
                && parts != std::set<std::string>{"model", "lex", "srcvocab", "trgvocab"}) return {};
            result.push_back(std::move(model));
        }
    } catch (...) { return {}; }
    return result;
}

std::vector<TranslationModel> TranslationRoute(const std::vector<TranslationModel>& models,
    const std::string& from, const std::string& to)
{
    const auto source = PageLanguageKey(from), target = PageLanguageKey(to);
    if (source.empty() || target.empty() || source == target) return {};
    auto find = [&](const std::string& a, const std::string& b) -> const TranslationModel* {
        for (const auto& model : models) if (model.from == a && model.to == b) return &model;
        return nullptr;
    };
    if (const auto* direct = find(source, target)) return {*direct};
    if (source == "en" || target == "en") return {};
    const auto* first = find(source, "en");
    const auto* second = find("en", target);
    return first && second ? std::vector<TranslationModel>{*first, *second} : std::vector<TranslationModel>{};
}

bool TranslationRouteCached(const std::vector<TranslationModel>& route, const std::filesystem::path& cache)
{
    if (route.empty()) return false;
    for (const auto& model : route) {
        if (model.files.empty()) return false;
        for (const auto& file : model.files) {
            std::error_code error;
            if (std::filesystem::file_size(cache / file.sha256, error) != file.size || error) return false;
        }
    }
    return true;
}

std::string TranslationSpecification(const std::vector<TranslationModel>& route)
{
    using nlohmann::json;
    json specification = json::array();
    for (const auto& model : route) {
        json files = json::array();
        for (const auto& file : model.files)
            files.push_back({{"part", file.part}, {"sha256", file.sha256}, {"size", file.size}});
        specification.push_back({{"from", model.from}, {"to", model.to}, {"files", files}, {"config", {{"gemm-precision", model.precision}}}});
    }
    return specification.dump();
}

std::string TranslationLanguageName(const std::string& code)
{
    static const std::map<std::string, std::string> names {
        {"af", "Afrikaans"}, {"ar", "Arabic"}, {"az", "Azerbaijani"}, {"be", "Belarusian"}, {"bg", "Bulgarian"},
        {"bn", "Bengali"}, {"bs", "Bosnian"}, {"ca", "Catalan"}, {"cs", "Czech"}, {"da", "Danish"}, {"de", "German"},
        {"el", "Greek"}, {"en", "English"}, {"es", "Spanish"}, {"et", "Estonian"}, {"eu", "Basque"}, {"fa", "Persian"},
        {"fi", "Finnish"}, {"fr", "French"}, {"gl", "Galician"}, {"gu", "Gujarati"}, {"he", "Hebrew"}, {"hi", "Hindi"},
        {"hr", "Croatian"}, {"hu", "Hungarian"}, {"id", "Indonesian"}, {"is", "Icelandic"}, {"it", "Italian"},
        {"ja", "Japanese"}, {"kn", "Kannada"}, {"ko", "Korean"}, {"lt", "Lithuanian"}, {"lv", "Latvian"},
        {"ml", "Malayalam"}, {"mr", "Marathi"}, {"ms", "Malay"}, {"mt", "Maltese"}, {"nb", "Norwegian Bokmål"},
        {"nl", "Dutch"}, {"nn", "Norwegian Nynorsk"}, {"pl", "Polish"}, {"pt", "Portuguese"}, {"ro", "Romanian"},
        {"ru", "Russian"}, {"sk", "Slovak"}, {"sl", "Slovenian"}, {"sq", "Albanian"}, {"sr", "Serbian"},
        {"sv", "Swedish"}, {"ta", "Tamil"}, {"te", "Telugu"}, {"th", "Thai"}, {"tl", "Tagalog"}, {"tr", "Turkish"},
        {"ug", "Uyghur"}, {"uk", "Ukrainian"}, {"ur", "Urdu"}, {"vi", "Vietnamese"},
        {"zh-Hans", "Chinese (Simplified)"}, {"zh-Hant", "Chinese (Traditional)"}
    };
    const auto key = PageLanguageKey(code);
    const auto it = names.find(key);
    return it == names.end() ? key : it->second;
}

std::vector<std::string> TranslationLanguages(const std::vector<TranslationModel>& models)
{
    std::set<std::string> codes;
    for (const auto& model : models) { codes.insert(model.from); codes.insert(model.to); }
    std::vector<std::string> result(codes.begin(), codes.end());
    std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return TranslationLanguageName(a) < TranslationLanguageName(b);
    });
    return result;
}

std::vector<LanguagePack> LanguagePacks(const std::vector<TranslationModel>& models, const std::filesystem::path& cache)
{
    std::vector<LanguagePack> packs;
    for (const auto& code : TranslationLanguages(models)) {
        if (code == "en") continue;
        LanguagePack pack {code, {}, 0, true};
        for (const auto& model : models) {
            if (!((model.from == code && model.to == "en") || (model.from == "en" && model.to == code))) continue;
            pack.models.push_back(model);
            pack.size += model.Size();
        }
        pack.downloaded = !pack.models.empty() && TranslationRouteCached(pack.models, cache);
        packs.push_back(std::move(pack));
    }
    return packs;
}

uint64_t RemoveLanguagePack(const std::vector<TranslationModel>& models, const std::string& code, const std::filesystem::path& cache)
{
    std::set<std::string> others;
    for (const auto& model : models)
        if (model.from != code && model.to != code)
            for (const auto& file : model.files) others.insert(file.sha256);
    uint64_t freed = 0;
    for (const auto& model : models) {
        if (model.from != code && model.to != code) continue;
        for (const auto& file : model.files) {
            if (others.contains(file.sha256)) continue;
            std::error_code error;
            const auto size = std::filesystem::file_size(cache / file.sha256, error);
            if (!error && std::filesystem::remove(cache / file.sha256, error)) freed += size;
        }
    }
    return freed;
}

namespace {
std::string Megabytes(uint64_t bytes)
{
    char text[32];
    std::snprintf(text, sizeof text, "%.0f MB", bytes / 1e6);
    return text;
}
}

std::string LanguagePackText(const LanguagePack& pack) { return Megabytes(pack.size) + (pack.downloaded ? ", downloaded" : ""); }

std::string LanguagePacksText(const std::vector<LanguagePack>& packs)
{
    uint64_t downloaded = 0;
    for (const auto& pack : packs)
        if (pack.downloaded) downloaded += pack.size;
    return std::to_string(packs.size()) + " languages; " + Megabytes(downloaded) + " downloaded";
}

std::vector<TranslationRule> TranslationRules(const TranslationPreferences& preferences)
{
    std::vector<TranslationRule> rules;
    for (const auto& code : preferences.always) rules.push_back({TranslationRule::Kind::Always, code});
    for (const auto& code : preferences.never) rules.push_back({TranslationRule::Kind::Never, code});
    for (const auto& site : preferences.neverSites) rules.push_back({TranslationRule::Kind::NeverSite, site});
    return rules;
}

std::string TranslationRuleText(const TranslationRule& rule)
{
    switch (rule.kind) {
    case TranslationRule::Kind::Always: return "Always translate " + TranslationLanguageName(rule.value);
    case TranslationRule::Kind::Never: return "Never translate " + TranslationLanguageName(rule.value);
    case TranslationRule::Kind::NeverSite: break;
    }
    return "Never translate pages of " + rule.value;
}

bool AddTranslationRule(TranslationPreferences& preferences, const TranslationRule& rule)
{
    if (rule.value.empty()) return false;
    switch (rule.kind) {
    case TranslationRule::Kind::Always: preferences.never.erase(rule.value); return preferences.always.insert(rule.value).second;
    case TranslationRule::Kind::Never: preferences.always.erase(rule.value); return preferences.never.insert(rule.value).second;
    case TranslationRule::Kind::NeverSite: break;
    }
    return preferences.neverSites.insert(rule.value).second;
}

bool RemoveTranslationRule(TranslationPreferences& preferences, const TranslationRule& rule)
{
    auto& set = rule.kind == TranslationRule::Kind::Always ? preferences.always
        : rule.kind == TranslationRule::Kind::Never ? preferences.never : preferences.neverSites;
    return set.erase(rule.value) > 0;
}
}
