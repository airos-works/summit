#include "SpellingLanguages.h"

#include "core/TranslationModels.h"

#include <dlfcn.h>

#include <algorithm>
#include <set>

namespace summit::desktop {

std::vector<std::string> SpellingDictionaries()
{
    // The engine has the library loaded; Summit itself does not link to it.
    struct Broker;
    using Describe = void (*)(const char*, const char*, const char*, const char*, void*);
    void* library = dlopen("libenchant-2.so.2", RTLD_LAZY | RTLD_LOCAL);
    if (!library)
        return { };
    const auto init = reinterpret_cast<Broker* (*)()>(dlsym(library, "enchant_broker_init"));
    const auto list = reinterpret_cast<void (*)(Broker*, Describe, void*)>(dlsym(library, "enchant_broker_list_dicts"));
    const auto free = reinterpret_cast<void (*)(Broker*)>(dlsym(library, "enchant_broker_free"));
    std::set<std::string> found;
    if (init && list && free) {
        if (auto* broker = init()) {
            list(broker, [](const char* language, const char*, const char*, const char*, void* data) {
                if (language && *language)
                    static_cast<std::set<std::string>*>(data)->insert(language);
            }, &found);
            free(broker);
        }
    }
    dlclose(library);
    return { found.begin(), found.end() };
}

std::vector<std::pair<std::string, std::string>> SpellingChoices(const std::string& chosen)
{
    std::vector<std::pair<std::string, std::string>> choices { { "", "The system's languages" } };
    const auto dictionaries = SpellingDictionaries();
    for (const auto& name : dictionaries) {
        const auto code = name.substr(0, name.find_first_of("_-"));
        const auto language = summit::TranslationLanguageName(code);
        choices.emplace_back(name, language.empty() || language == code ? name : language + " (" + name + ")");
    }
    std::sort(choices.begin() + 1, choices.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    if (!chosen.empty() && std::find(dictionaries.begin(), dictionaries.end(), chosen) == dictionaries.end())
        choices.emplace_back(chosen, chosen + " (not installed)");
    return choices;
}

} // namespace summit::desktop
