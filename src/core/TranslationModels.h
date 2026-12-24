#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace summit {
struct TranslationModelFile {
    std::string part, url, sha256;
    uint64_t size = 0;
};
struct TranslationModel {
    std::string from, to, precision;
    std::vector<TranslationModelFile> files;
    // The collection's version of this direction ("2.1").
    std::string version;
    uint64_t Size() const { uint64_t bytes = 0; for (const auto& file : files) bytes += file.size; return bytes; }
};
// Reads Summit's embedded, pinned registry (resources/translation/models.json,
// written by tools/update-translation-models.py from Mozilla's Firefox
// Translations collection). Invalid input returns no models;
// downloads are never allowed to supply or override this registry.
std::vector<TranslationModel> ReadTranslationModels(const std::string& registry);
// Direct model, or exactly two models via English. Empty means unavailable
// (or the languages are the same). The requested target is never substituted.
std::vector<TranslationModel> TranslationRoute(const std::vector<TranslationModel>&,
    const std::string& from, const std::string& to);
// Cheap offer check only. The translator must still verify each digest before use.
bool TranslationRouteCached(const std::vector<TranslationModel>& route, const std::filesystem::path& cache);
// The configuration for the private translator. Downloads and their
// remote addresses stay on the browser side.
std::string TranslationSpecification(const std::vector<TranslationModel>&);
std::string TranslationLanguageName(const std::string& code);

// Every language of the models, English included, by name.
std::vector<std::string> TranslationLanguages(const std::vector<TranslationModel>&);
// A language's pack (#334): its models to and from English, their size,
// and whether all their files are downloaded.
struct LanguagePack {
    std::string code;
    std::vector<TranslationModel> models;
    uint64_t size = 0;
    bool downloaded = false;
};
std::vector<LanguagePack> LanguagePacks(const std::vector<TranslationModel>&, const std::filesystem::path& cache);
// Removes a pack's files (those no other pack uses); the bytes freed.
uint64_t RemoveLanguagePack(const std::vector<TranslationModel>&, const std::string& code, const std::filesystem::path& cache);
// "34 MB"; "34 MB, downloaded"; of all of them: "42 languages; 68 MB downloaded".
std::string LanguagePackText(const LanguagePack&);
std::string LanguagePacksText(const std::vector<LanguagePack>&);

// The rules of what is translated without asking or never offered, as
// Preferences list them (TranslationPreferences::always, never, neverSites).
struct TranslationPreferences;
struct TranslationRule {
    enum class Kind { Always, Never, NeverSite } kind;
    std::string value; // a language's code, or a site
    bool operator==(const TranslationRule&) const = default;
};
std::vector<TranslationRule> TranslationRules(const TranslationPreferences&);
// "Always translate German", "Never translate pages of example.com".
std::string TranslationRuleText(const TranslationRule&);
// False when nothing changed. A language is either always or never translated.
bool AddTranslationRule(TranslationPreferences&, const TranslationRule&);
bool RemoveTranslationRule(TranslationPreferences&, const TranslationRule&);
}
