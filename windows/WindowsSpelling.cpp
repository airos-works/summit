#include "Browser.h"
#include "WindowsSpelling.h"
#include <spellcheck.h>
#include <wrl/client.h>

// engine/windows/spelling.patch. Both sides use the UI apartment.
extern "C" __declspec(dllimport) void WKSummitSetSpellChecker(ISpellChecker*);

namespace summit::win {
using Microsoft::WRL::ComPtr;

static ComPtr<ISpellCheckerFactory> factory()
{
    ComPtr<ISpellCheckerFactory> result;
    CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&result));
    return result;
}

static std::vector<SpellingLanguage> languages(ISpellCheckerFactory* factory)
{
    ComPtr<IEnumString> available;
    std::vector<SpellingLanguage> result;
    if (!factory || FAILED(factory->get_SupportedLanguages(&available)) || !available) return result;
    LPOLESTR tag = nullptr;
    while (available->Next(1, &tag, nullptr) == S_OK) {
        wchar_t name[256] {};
        GetLocaleInfoEx(tag, LOCALE_SLOCALIZEDDISPLAYNAME, name, int(std::size(name)));
        auto id = utf8(tag);
        // Profile and Sync use the dictionary name, Windows uses BCP 47.
        std::ranges::replace(id, '-', '_');
        result.push_back({ id, *name ? name : tag });
        CoTaskMemFree(tag);
    }
    return result;
}

std::vector<SpellingLanguage> spellingLanguages()
{
    return languages(factory().Get());
}

void setSpelling(bool enabled, const std::string& language)
{
    // Applying unrelated preferences must preserve Ignore for this session.
    static std::optional<std::string> loaded;
    if (!enabled) {
        WKSummitSetSpellChecker(nullptr);
        loaded.reset();
        return;
    }
    if (loaded == language) return;
    auto service = factory();
    ComPtr<ISpellChecker> checker;
    auto tryLanguage = [&](std::wstring tag) {
        std::ranges::replace(tag, L'_', L'-');
        if (service && !tag.empty() && !checker)
            service->CreateSpellChecker(tag.c_str(), &checker);
    };
    tryLanguage(wide(language));
    if (!checker) {
        wchar_t locale[LOCALE_NAME_MAX_LENGTH] {};
        GetUserDefaultLocaleName(locale, int(std::size(locale)));
        tryLanguage(locale);
        if (!checker) {
            for (const auto& item : languages(service.Get())) {
                tryLanguage(wide(item.id));
                if (checker) break;
            }
        }
    }
    WKSummitSetSpellChecker(checker.Get());
    if (checker) loaded = language;
    else loaded.reset();
}
}
