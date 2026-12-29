#include "ExtensionDesk.h"
#include "ExtensionAccess.h"
#include "core/ExtensionArchiveInstall.h"
#include <algorithm>
#include <dwrite.h>
#include <wrl/client.h>
#include <wtsapi32.h>

namespace summit::win {
using json = nlohmann::json;
using Microsoft::WRL::ComPtr;
namespace {
ExtensionDesk* desk = nullptr;

std::wstring option(const json& options, const char* name)
{
    const auto it = options.find(name);
    return it != options.end() && it->is_string() ? wide(it->get<std::string>()) : std::wstring();
}

bool sessionLocked()
{
    PWSTR data = nullptr;
    DWORD size = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfoEx, &data, &size)) return false;
    const auto* info = reinterpret_cast<const WTSINFOEXW*>(data);
    const bool locked = size >= sizeof(WTSINFOEXW) && info->Level == 1 && info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_LOCK;
    WTSFreeMemory(data);
    return locked;
}
}

ExtensionDesk::ExtensionDesk(Call call) : fCall(std::move(call)) { desk = this; }

ExtensionDesk::~ExtensionDesk()
{
    watchIdle(false);
    desk = nullptr;
    for (const auto& [key, id] : fShown) hideDeskNotification(id);
}

void ExtensionDesk::notify(const json& fields)
{
    const auto extension = ExtensionField(fields, "extension_identifier"), name = ExtensionField(fields, "notification");
    if (extension.empty() || name.empty()) return;
    const std::pair key { extension, name };
    // A second one of the name takes the place of the first.
    if (const auto old = fShown.extract(key); !old.empty()) hideDeskNotification(old.mapped());
    if (ExtensionField(fields, "operation") == "clear") return;
    const auto options = json::parse(ExtensionField(fields, "options"), nullptr, false);
    if (!options.is_object()) return;
    DeskNotification notification;
    notification.title = option(options, "title");
    notification.text = option(options, "message");
    if (const auto more = option(options, "contextMessage"); !more.empty()) notification.text += (notification.text.empty() ? L"" : L"\n") + more;
    notification.source = extensionLine(ExtensionField(fields, "extension_name"));
    if (const auto silent = options.find("silent"); silent != options.end() && silent->is_boolean()) notification.silent = silent->get<bool>();
    if (const auto buttons = options.find("buttons"); buttons != options.end() && buttons->is_array())
        for (size_t i = 0; i < std::min<size_t>(buttons->size(), 2); ++i)
            notification.buttons.push_back((*buttons)[i].is_object() ? option((*buttons)[i], "title") : std::wstring());
    notification.clicked = [key](int button) {
        if (!desk || !desk->fShown.contains(key)) return;
        json request { { "op", "notificationClicked" }, { "extension", key.first }, { "notification", key.second } };
        if (button >= 0) request["button"] = button;
        desk->fCall(std::move(request), {});
    };
    notification.closed = [key](bool byPerson) {
        if (!desk || !desk->fShown.erase(key)) return;
        desk->fCall({ { "op", "notificationClosed" }, { "extension", key.first }, { "notification", key.second }, { "byUser", byPerson } }, {});
    };
    if (const auto id = showDeskNotification(std::move(notification))) fShown[key] = id;
}

void ExtensionDesk::forget(const std::string& extension)
{
    for (auto it = fShown.begin(); it != fShown.end();)
        if (it->first.first == extension) {
            const auto id = it->second;
            it = fShown.erase(it);
            hideDeskNotification(id);
        } else ++it;
}

void ExtensionDesk::watchIdle(bool on)
{
    // As often as the engine looks.
    if (on && !fTimer) {
        fTimer = SetTimer(nullptr, 0, 5000, tick);
        tick(nullptr, 0, 0, 0);
    } else if (!on && fTimer) KillTimer(nullptr, std::exchange(fTimer, 0));
}

void ExtensionDesk::tick(HWND, UINT, UINT_PTR, DWORD)
{
    if (!desk) return;
    if (const bool locked = sessionLocked(); locked != desk->fLocked) {
        desk->fLocked = locked;
        desk->fCall({ { "op", "userActivity" }, { "locked", locked } }, {});
    }
    LASTINPUTINFO input { sizeof(input) };
    if (desk->fLocked || !GetLastInputInfo(&input) || input.dwTime == desk->fLastInput) return;
    desk->fLastInput = input.dwTime;
    desk->fCall({ { "op", "userActivity" } }, {});
}

// Families as the engine knows them, by DirectWrite: the identifier is the
// English name, which pages can always use, the shown name the one in the
// user's language. Each once, in the order of the shown names.
std::string ExtensionDesk::fonts()
{
    ComPtr<IDWriteFactory> factory;
    ComPtr<IDWriteFontCollection> fonts;
    auto list = json::array();
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(factory.GetAddressOf())))
        || FAILED(factory->GetSystemFontCollection(&fonts))) return list.dump(-1, ' ', false, json::error_handler_t::replace);
    wchar_t language[LOCALE_NAME_MAX_LENGTH] {};
    GetUserDefaultLocaleName(language, LOCALE_NAME_MAX_LENGTH);
    auto name = [](IDWriteLocalizedStrings* names, const wchar_t* locale) {
        UINT32 index = 0, length = 0;
        BOOL found = FALSE;
        if (FAILED(names->FindLocaleName(locale, &index, &found)) || !found) index = 0;
        if (FAILED(names->GetStringLength(index, &length))) return std::wstring();
        std::wstring text(length + 1, L'\0');
        if (FAILED(names->GetString(index, text.data(), length + 1))) return std::wstring();
        text.resize(length);
        return text;
    };
    std::map<std::wstring, std::wstring> shown; // by identifier
    for (UINT32 i = 0, count = fonts->GetFontFamilyCount(); i < count; ++i) {
        ComPtr<IDWriteFontFamily> family;
        ComPtr<IDWriteLocalizedStrings> names;
        if (FAILED(fonts->GetFontFamily(i, &family)) || FAILED(family->GetFamilyNames(&names)) || !names->GetCount()) continue;
        const auto id = name(names.Get(), L"en-us");
        UINT32 index = 0;
        BOOL own = FALSE;
        const bool translated = SUCCEEDED(names->FindLocaleName(language, &index, &own)) && own;
        if (!id.empty()) shown.emplace(id, translated ? name(names.Get(), language) : id);
    }
    std::vector<std::pair<std::wstring, std::wstring>> sorted(shown.begin(), shown.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE, a.second.c_str(), -1, b.second.c_str(), -1, nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    for (const auto& [id, label] : sorted) list.push_back({ { "fontId", utf8(id) }, { "displayName", utf8(label) } });
    return list.dump(-1, ' ', false, json::error_handler_t::replace);
}
}
