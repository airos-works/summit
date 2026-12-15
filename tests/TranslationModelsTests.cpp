#include "core/TranslationModels.h"
#include <nlohmann/json.hpp>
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
    std::cout << checks << " translation model checks passed\n";
}
