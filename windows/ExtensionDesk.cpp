#include "ExtensionDesk.h"
#include "ExtensionAccess.h"
#include "core/ExtensionArchiveInstall.h"
#include <set>
#include <wtsapi32.h>

namespace summit::win {
using json = nlohmann::json;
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

std::string ExtensionDesk::fonts()
{
    std::set<std::wstring> names;
    LOGFONTW any {};
    any.lfCharSet = DEFAULT_CHARSET;
    const auto screen = GetDC(nullptr);
    EnumFontFamiliesExW(screen, &any, [](const LOGFONTW* font, const TEXTMETRICW*, DWORD, LPARAM to) {
        // "@": the same font for vertical text.
        if (*font->lfFaceName && *font->lfFaceName != L'@') reinterpret_cast<std::set<std::wstring>*>(to)->insert(font->lfFaceName);
        return 1;
    }, reinterpret_cast<LPARAM>(&names), 0);
    ReleaseDC(nullptr, screen);
    auto list = json::array();
    for (const auto& name : names) list.push_back({ { "fontId", utf8(name) }, { "displayName", utf8(name) } });
    return list.dump();
}
}
