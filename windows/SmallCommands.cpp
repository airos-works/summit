#include "Browser.h"
#include "Script.h"
#include "core/PageLinks.h"
#include <nlohmann/json.hpp>
#include <sapi.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

// Commands that need no window of their own (#948).
namespace summit::win {
namespace {
// ---- Copy Link with Highlight ----

void linkMade(Tab& tab, const std::string& url, const std::optional<std::string>& answer)
{
    if (tab.record.url != url) return;
    const auto json = nlohmann::json::parse(answer.value_or(""), nullptr, false);
    const auto field = [&](const char* name) {
        const auto found = json.is_object() ? json.find(name) : json.end();
        return json.is_object() && found != json.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    const auto directive = field("directive");
    const auto link = directive.empty() ? std::nullopt : WithTextDirective(tab.window.copied(url), directive);
    if (!link) {
        const auto why = field("error");
        return tab.window.showToast(why.empty() ? L"Summit could not make a link to this selection." : wide(DisplayText(why, 200)));
    }
    copyText(tab.window.hwnd, wide(*link));
    tab.window.showToast(L"Copied a link to “" + wide(DisplayText(field("text"), 60)) + L"”.");
}

// ---- Read Aloud ----

// What Windows' own voices read, on this computer.
struct Reading {
    ComPtr<ISpVoice> voice;
    int64_t tab = 0;
    unsigned visit = 0;
    UINT_PTR timer = 0;
};
Reading reading;

bool speaking()
{
    SPVOICESTATUS status {};
    return reading.voice && SUCCEEDED(reading.voice->GetStatus(&status, nullptr)) && status.dwRunningState != SPRS_DONE;
}

void stopReading()
{
    if (reading.timer) KillTimer(nullptr, std::exchange(reading.timer, 0));
    if (reading.voice) reading.voice->Speak(nullptr, SPF_PURGEBEFORESPEAK | SPF_ASYNC, nullptr);
    reading = {};
}

// The first voice for the language: the newer ones of Windows' settings, then
// the older ones; none for the user's own voice.
ComPtr<ISpObjectToken> voiceFor(const std::string& language)
{
    const LCID locale = LocaleNameToLCID(wide(language).c_str(), LOCALE_ALLOW_NEUTRAL_NAMES);
    if (language.empty() || !locale) return {};
    LCID theirs = LANGIDFROMLCID(locale);
    if (SUBLANGID(theirs) == SUBLANG_NEUTRAL) theirs = LANGIDFROMLCID(ConvertDefaultLocale(MAKELCID(theirs, SORT_DEFAULT)));
    ComPtr<ISpObjectToken> similar;
    for (const auto* category : { L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices", SPCAT_VOICES }) {
        ComPtr<ISpObjectTokenCategory> voices;
        ComPtr<IEnumSpObjectTokens> list;
        if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&voices)))
            || FAILED(voices->SetId(category, FALSE)) || FAILED(voices->EnumTokens(nullptr, nullptr, &list))) continue;
        for (ComPtr<ISpObjectToken> token; list->Next(1, token.ReleaseAndGetAddressOf(), nullptr) == S_OK;) {
            ComPtr<ISpDataKey> facts;
            LPWSTR value = nullptr;
            if (FAILED(token->OpenKey(L"Attributes", &facts)) || FAILED(facts->GetStringValue(L"Language", &value))) continue;
            // "409" or "409;9"
            const auto spoken = LANGID(wcstoul(value, nullptr, 16));
            CoTaskMemFree(value);
            if (spoken == theirs) return token;
            if (!similar && PRIMARYLANGID(spoken) == PRIMARYLANGID(theirs)) similar = token;
        }
    }
    return similar;
}

void read(Tab& tab, unsigned visit, const std::optional<std::string>& answer)
{
    if (tab.visit != visit) return;
    const auto json = nlohmann::json::parse(answer.value_or(""), nullptr, false);
    std::string text, language;
    if (json.is_array() && json.size() == 2 && json[0].is_string() && json[1].is_string()) {
        text = json[0].get<std::string>();
        language = json[1].get<std::string>();
    }
    if (text.empty()) return tab.window.showToast(L"There is no text to read on this page.");
    stopReading();
    ComPtr<ISpVoice> voice;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&voice)))) {
        if (language.size() < 40)
            if (const auto speaker = voiceFor(language)) voice->SetVoice(speaker.Get());
        if (SUCCEEDED(voice->Speak(wide(text).c_str(), SPF_ASYNC | SPF_IS_NOT_XML, nullptr))) {
            // Another page or no tab ends it.
            reading = { voice, tab.id, visit, SetTimer(nullptr, 0, 500, [](HWND, UINT, UINT_PTR, DWORD) {
                const auto* tab = Application::shared ? tabWithID(reading.tab) : nullptr;
                if (!tab || tab->visit != reading.visit || tab->window.closing || !speaking()) stopReading();
            }) };
            return tab.window.showToast(L"Reading aloud.", L"Stop", [] { stopReading(); });
        }
    }
    tab.window.showToast(L"Windows has no voice to read with.");
}
}

bool readsAloud() { return speaking(); }

void stopReadingPrivate()
{
    if (const auto* tab = reading.voice ? tabWithID(reading.tab) : nullptr; tab && tab->window.privateMode) stopReading();
}

void Window::copyHighlightLink()
{
    auto* current = tab();
    const auto url = current->record.url;
    if (!webPage() || url.starts_with("file:") || current->readerActive) return showToast(L"Copy Link with Highlight works on a web page’s own text.");
    static const auto script = builtIn(L"SELECTIONLINK");
    askWorld(*current, L"summit-text-fragment", script, [url](Tab& tab, std::optional<std::string> answer) { linkMade(tab, url, answer); });
}

// The selection, or the article.
void Window::readAloud()
{
    if (speaking()) return stopReading();
    auto* current = tab();
    if (!current->page || current->failed) return;
    askWorld(*current, L"summit-speech", R"JS((() => {
        let text = String(window.getSelection ? window.getSelection() : '').trim();
        if (!text) {
            const article = document.querySelector('article, main, [role=main]') || document.body;
            text = article ? article.innerText.trim() : '';
        }
        return JSON.stringify([text.slice(0, 100000), String(document.documentElement.lang || navigator.language)]);
    })())JS", [visit = current->visit](Tab& tab, std::optional<std::string> answer) { read(tab, visit, answer); });
}
}
