#include "core/Profile.h"
#include "core/ScriptTask.h"
#include "core/TranslationModels.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>

int main(int argc, char** argv)
{
    using namespace summit;
    unsigned checks = 0;
    auto check = [&](bool value, const char* label) { ++checks; if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); } };
    check(argc == 2, "model registry argument");
    const std::filesystem::path registryPath(argv[1]);
    std::vector<TranslationModel> cached {{"en", "fr", "", {{"model", "", registryPath.filename().string(), std::filesystem::file_size(registryPath)}}, ""}};
    check(TranslationRouteCached(cached, registryPath.parent_path()), "complete cached model");
    ++cached[0].files[0].size;
    check(!TranslationRouteCached(cached, registryPath.parent_path()), "truncated model needs consent to download");
    check(!TranslationRouteCached({}, registryPath.parent_path()), "no route");

    std::ifstream file(argv[1]);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    const auto models = ReadTranslationModels(text);
    // Mozilla's Firefox Translations models (#334): every language both ways
    // through English.
    check(models.size() >= 100, "the pinned directed models");
    std::set<std::string> languages;
    for (const auto& model : models) { languages.insert(model.from); languages.insert(model.to); }
    for (const auto& language : languages) {
        if (language == "en") continue;
        check(TranslationRoute(models, language, "en").size() == 1 && TranslationRoute(models, "en", language).size() == 1,
            "every language both ways");
        check(TranslationLanguageName(language) != language, "every language has a name");
    }
    for (const char* code : {"ja", "zh-Hans", "zh-Hant", "ko", "ar", "de", "fr", "uk"})
        check(languages.contains(code), "CJK, Arabic and the old languages");
    const auto german = TranslationRoute(models, "de-DE", "en_AU");
    check(german.size() == 1 && german.front().from == "de" && german.front().to == "en", "direct and regional route");
    check(german.front().Size() > 20000000 && german.front().Size() < 80000000, "a direction is tens of MB");
    const auto japanese = TranslationRoute(models, "en", "ja_JP");
    check(japanese.size() == 1 && japanese.front().files.size() == 4, "split vocabularies (English to Japanese)");
    check(TranslationRoute(models, "zh_TW", "en").front().from == "zh-Hant", "Taiwan's Chinese is Traditional");
    check(TranslationRoute(models, "no", "en").front().from == "nb", "Norwegian as Bokmål");
    const auto french = TranslationRoute(models, "de", "fr_CA");
    check(french.size() == 2 && french[0].from == "de" && french[0].to == "en"
        && french[1].from == "en" && french[1].to == "fr", "pivot uses requested target");
    const auto specification = nlohmann::json::parse(TranslationSpecification(french));
    check(specification.size() == 2 && specification[0]["from"] == "de" && specification[1]["to"] == "fr"
        && specification[1]["config"]["gemm-precision"] == french[1].precision, "worker gets both directions in order");
    check(specification[0]["files"][0]["sha256"] == french[0].files[0].sha256
        && specification[0]["files"][0]["part"] == french[0].files[0].part
        && specification[0]["files"][0]["size"] == french[0].files[0].size
        && specification.dump().find("https:") == std::string::npos, "worker references only local files");
    check(TranslationRoute(models, "de", "xx").empty(), "unsupported target never replaced by English");
    check(TranslationRoute(models, "xx", "de").empty(), "unsupported source");
    check(TranslationRoute(models, "de", "de_AT").empty(), "no same-language route");
    check(TranslationRoute(models, "", "en").empty(), "missing source");
    check(TranslationRoute(models, "de", "").empty(), "missing target");
    for (const auto& model : models) {
        check(TranslationRoute(models, model.from, model.to).size() == 1, "every advertised model has a direct route");
        check(model.precision == "int8shiftAlphaAll" || model.precision == "int8shiftAll", "model precision");
    }
    const auto registry = nlohmann::json::parse(text);
    size_t de = 0;
    while (!(registry["models"][de]["from"] == "de" && registry["models"][de]["to"] == "en")) ++de;
    auto corrupted = [&](auto change) { auto copy = registry; change(copy["models"][de]); return ReadTranslationModels(copy.dump()).empty(); };
    for (auto value : {nlohmann::json(-1), nlohmann::json(0), nlohmann::json(1.5), nlohmann::json(1000000000), nlohmann::json("23")})
        check(corrupted([&](auto& model) { model["files"]["model"]["size"] = value; }), "reject invalid model size");
    for (const auto* url : {"http://firefox-settings-attachments.cdn.mozilla.net/main-workspace/translations-models/a.bin",
             "https://evil.example/model", "https://firefox-settings-attachments.cdn.mozilla.net/main-workspace/translations-models/../x",
             "https://firefox-settings-attachments.cdn.mozilla.net/main-workspace/translations-models/a.bin?secret",
             "https://firefox-settings-attachments.cdn.mozilla.net/main-workspace/translations-models/a/b.bin",
             "https://firefox-settings-attachments.cdn.mozilla.net/main-workspace/other/a.bin"})
        check(corrupted([&](auto& model) { model["files"]["model"]["url"] = url; }), "reject unpinned download origin or malformed URL");
    for (const auto* hash : {"", "abcd", "FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF", "gggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggggg"})
        check(corrupted([&](auto& model) { model["files"]["model"]["sha256"] = hash; }), "require complete lowercase SHA-256");
    check(corrupted([](auto& model) { model["files"].erase("vocab"); }), "incomplete model");
    check(corrupted([](auto& model) { model["files"]["extra"] = model["files"]["vocab"]; }), "unknown file");
    check(corrupted([](auto& model) { model["precision"] = "float32"; }), "unknown precision");
    check(corrupted([](auto& model) { model["from"] = "DE"; }), "malformed language");
    check(corrupted([](auto& model) { model["to"] = "de"; }), "same language");
    {
        auto copy = registry; copy["models"].push_back(registry["models"][de]);
        check(ReadTranslationModels(copy.dump()).empty(), "a direction twice");
    }
    check(ReadTranslationModels("not JSON").empty(), "invalid registry");
    check(ReadTranslationModels("{}").empty(), "empty registry");
    check(ReadTranslationModels(R"({"models": []})").empty(), "no models");
    check(ReadTranslationModels(std::string(1024 * 1024 + 1, ' ')).empty(), "bounded registry");

    // Language packs (#334, #952).
    const auto cache = std::filesystem::temp_directory_path() / "summit-language-packs-test";
    std::filesystem::create_directories(cache);
    const auto names = TranslationLanguages(models);
    check(std::find(names.begin(), names.end(), "en") != names.end(), "English among the languages");
    auto write = [&](const TranslationModel& model) {
        for (const auto& file : model.files) {
            std::ofstream(cache / file.sha256).close();
            std::filesystem::resize_file(cache / file.sha256, file.size);
        }
    };
    auto clear = [&] {
        for (const auto& model : models)
            for (const auto& file : model.files) std::filesystem::remove(cache / file.sha256);
    };
    auto pack = [&](const std::string& code) {
        for (const auto& each : LanguagePacks(models, cache))
            if (each.code == code) return each;
        return LanguagePack {};
    };
    clear();
    check(LanguagePacks(models, cache).size() + 1 == names.size() && pack("en").code.empty(), "a pack for every language but English");
    check(pack("de").models.size() == 2 && pack("de").size > 1000000 && !pack("de").downloaded, "both directions, not downloaded");
    write(TranslationRoute(models, "de", "en").front());
    check(!pack("de").downloaded, "one direction is not the pack");
    write(TranslationRoute(models, "en", "de").front());
    write(TranslationRoute(models, "fr", "en").front());
    write(TranslationRoute(models, "en", "fr").front());
    check(pack("de").downloaded && LanguagePackText(pack("de")).ends_with(" MB, downloaded"), "downloaded");
    check(LanguagePacksText({}) == "0 languages; 0 MB downloaded", "a text for none");
    const auto freed = RemoveLanguagePack(models, "de", cache);
    check(freed > 0 && freed <= pack("de").size && !pack("de").downloaded, "removed");
    check(pack("fr").downloaded, "another language keeps its files");
    check(RemoveLanguagePack(models, "de", cache) == 0, "nothing left to remove");
    clear();
    std::filesystem::remove(cache);

    // The rules, as Preferences list them.
    TranslationPreferences preferences;
    using Rule = TranslationRule;
    check(AddTranslationRule(preferences, {Rule::Kind::Always, "de"}) && !AddTranslationRule(preferences, {Rule::Kind::Always, "de"}), "a rule once");
    check(AddTranslationRule(preferences, {Rule::Kind::Never, "de"}) && preferences.always.empty() && preferences.never.contains("de"),
        "a language is always or never translated");
    check(AddTranslationRule(preferences, {Rule::Kind::NeverSite, "example.com"}) && !AddTranslationRule(preferences, {Rule::Kind::NeverSite, ""}), "a site");
    check(TranslationRules(preferences) == std::vector<Rule> {{Rule::Kind::Never, "de"}, {Rule::Kind::NeverSite, "example.com"}}, "the rules listed");
    check(TranslationRuleText({Rule::Kind::Always, "de"}) == "Always translate German"
        && TranslationRuleText({Rule::Kind::NeverSite, "example.com"}) == "Never translate pages of example.com", "a rule's text");
    check(RemoveTranslationRule(preferences, {Rule::Kind::Never, "de"}) && !RemoveTranslationRule(preferences, {Rule::Kind::Never, "de"}), "a rule removed");

    // The page's script: its statements and its expression run once the
    // message has come, not in the call that brings them.
    const auto script = ScriptInOwnTask("prepare(); // a comment", "answer()");
    const auto task = script.find("onmessage = () => {"), end = script.find("postMessage(");
    check(script.starts_with("return await ") && task < script.find("prepare();") && script.find("prepare();") < script.find("\ndone(answer()")
        && script.find("failed(error)") < end && end != std::string::npos, "a script in a task of its own");
    std::cout << checks << " translation model checks passed\n";
}
