// document.requestStorageAccess() (#758): a frame of another site, such as a
// sign-in or comments box, asks for the cookies it has on its own site.
#include "Browser.h"
#include "DialogLook.h"

#include <commctrl.h>
#include <ctime>
#include <optional>

using namespace summit;
using namespace summit::win;

namespace {
bool stillOpen(Application& app, const Tab* tab)
{
    for (const auto& window : app.windows)
        for (const auto& candidate : window->tabs)
            if (candidate.get() == tab) return !window->closing;
    return false;
}

// Allow or not, and whether to remember it for the two sites. No answer when
// the question was only closed.
std::pair<std::optional<bool>, bool> ask(HWND parent, const std::wstring& site, const std::wstring& embedded, bool rememberable)
{
    const auto instruction = L"Allow " + embedded + L" to use cookies and website data while you browse " + site + L"?";
    auto content = L"This lets " + embedded + L" recognize you here, for example to keep you signed in, and see your activity on " + site + L".";
    if (!rememberable) content += L"\n\nYour answer is forgotten when you close this tab.";
    TASKDIALOG_BUTTON buttons[] = { { IDYES, L"&Allow" }, { IDNO, L"&Don’t allow" } };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = parent;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | (rememberable ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = instruction.c_str();
    config.pszContent = content.c_str();
    config.pszVerificationText = rememberable ? L"Remember for these sites" : nullptr;
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = IDNO;
    int button = 0;
    BOOL remember = FALSE;
    if (FAILED(showTaskDialog(&config, &button, nullptr, &remember)) || (button != IDYES && button != IDNO)) return { std::nullopt, false };
    return { button == IDYES, rememberable && remember };
}

bool decide(Tab& tab, const std::string& site, const std::string& embedded)
{
    auto& window = tab.window;
    auto& app = window.app;
    const auto pair = site + ' ' + embedded;
    if (window.closing || !StorageAccessPair(pair)) return false;
    // Saved answers, as air/OS keeps them; answers given for a time lapse
    // (#344). A private window uses a saved "no" only, and saves nothing.
    auto& profile = app.profile;
    if (!profile.DropExpiredSitePermissions(static_cast<int64_t>(std::time(nullptr))).empty()) app.schedule();
    if (auto list = profile.sitePermissions.find("storage-access"); list != profile.sitePermissions.end())
        if (auto saved = list->second.find(pair); saved != list->second.end() && (!saved->second || !tab.unrecorded())) return saved->second;
    if (auto answer = tab.cookieAnswers.find(pair); answer != tab.cookieAnswers.end()) return answer->second;
    if (window.tab() != &tab || !window.hwnd) return false;
    const auto [allowed, remember] = ask(window.hwnd, wide(DisplayText(site, 80)), wide(DisplayText(embedded, 80)), !tab.unrecorded() && app.writable);
    if (!allowed) return false;
    if (remember && profile.SetSitePermission("storage-access", pair, *allowed)) app.schedule();
    if (!stillOpen(app, &tab)) return false;
    if (!remember) tab.cookieAnswers[pair] = *allowed;
    return *allowed;
}
}

void Tab::configureStorageAccess(WKPageUIClientV13& ui)
{
    ui.requestStorageAccessConfirm = [](WKPageRef, WKFrameRef, WKStringRef requesting, WKStringRef current,
        WKPageRequestStorageAccessConfirmResultListenerRef listener, const void* info) {
        WKRetain(listener);
        const auto release = adopt(listener);
        // The names may not outlive the dialog's message loop.
        const auto embedded = utf8(string(requesting)), site = utf8(string(current));
        WKPageRequestStorageAccessConfirmResultListenerCall(listener, decide(*static_cast<Tab*>(const_cast<void*>(info)), site, embedded));
    };
}
