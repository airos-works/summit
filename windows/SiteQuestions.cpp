// The questions of sites that want to do something a page may not do by
// itself: notifications (#942). The answers are those of the
// other platforms (Profile::sitePermissions).
#include "SiteQuestions.h"
#include "DialogLook.h"
#include "MainThread.h"

#include <commctrl.h>
#include <ctime>
#include <vector>

namespace summit::win {
namespace {
struct Request {
    int64_t tab;
    SiteQuestion question;
};
// Main thread only.
std::vector<Request> requests;
bool asking = false;
// The questions that are up now, one per window at most.
struct Shown {
    int64_t tab;
    const std::string& origin;
    int accept;
    HWND dialog = nullptr;
};
std::vector<Shown*> shown;

HRESULT CALLBACK dialogEvent(HWND window, UINT event, WPARAM elapsed, LPARAM, LONG_PTR data)
{
    auto& one = *reinterpret_cast<Shown*>(data);
    if (event == TDN_CREATED) one.dialog = window;
    if (event == TDN_DESTROYED) one.dialog = nullptr;
    // A click that a page timed to land here is not an answer.
    if (event == TDN_CREATED || event == TDN_TIMER) SendMessageW(window, TDM_ENABLE_BUTTON, one.accept, event == TDN_TIMER && elapsed >= 700);
    return S_OK;
}

// Allow or not, and whether to remember it. No answer when the question was
// only closed.
std::pair<std::optional<bool>, bool> ask(HWND parent, int64_t tab, const SiteQuestion& question, bool privateMode, bool visit, bool rememberable)
{
    auto content = question.content;
    if (privateMode) content += L"\n\nIn a private window, the answer is forgotten when the window closes.";
    else if (visit) content += L"\n\nOff the record, the answer is forgotten when the tab leaves the site or closes.";
    const bool box = rememberable && !question.always;
    TASKDIALOG_BUTTON buttons[] = { { IDYES, L"&Allow" }, { IDNO, L"&Don’t allow" } };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = parent;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_POSITION_RELATIVE_TO_WINDOW | (box && question.remember ? TDF_VERIFICATION_FLAG_CHECKED : 0);
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_INFORMATION_ICON;
    config.pszMainInstruction = question.instruction.c_str();
    config.pszContent = content.c_str();
    config.pszVerificationText = box ? L"Remember for this site" : nullptr;
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = IDNO;
    int button = 0;
    BOOL remember = FALSE;
    const auto answered = askOnPage(config, tab, question.origin, IDYES, &button, nullptr, &remember);
    if (FAILED(answered) || (button != IDYES && button != IDNO)) return { std::nullopt, false };
    return { button == IDYES, rememberable && (question.always || remember) };
}

std::string key(const std::string& permission, const std::string& origin) { return permission + ' ' + origin; }

// Answers what it can and asks for the first request whose page is shown.
void next()
{
    auto* app = Application::shared;
    for (size_t i = 0; i < requests.size();) {
        auto* tab = app ? app->findTab(requests[i].tab) : nullptr;
        const auto result = tab ? siteAnswer(*tab, requests[i].question.permission, requests[i].question.origin) : std::optional(false);
        if (result) {
            const auto request = std::move(requests[i]);
            requests.erase(requests.begin() + i);
            request.question.reply(*result);
            continue;
        }
        auto& window = tab->window;
        if (asking || !window.hwnd || window.minimized || !IsWindowEnabled(window.hwnd) || !window.onScreen(*tab)) {
            ++i;
            continue;
        }
        const auto request = std::move(requests[i]);
        requests.erase(requests.begin() + i);
        const auto& question = request.question;
        const auto windowID = window.id;
        const bool privateMode = window.privateMode, visit = bool(tab->offTheRecord);
        asking = true;
        const auto [allowed, remember] = ask(window.hwnd, request.tab, question, privateMode, visit, !privateMode && !visit && app->writable);
        asking = false;
        // The question ran the message loop: the tab may be gone, the list another.
        app = Application::shared;
        tab = app ? app->findTab(request.tab) : nullptr;
        const auto known = key(question.permission, question.origin);
        if (allowed && remember && app && app->profile.SetSitePermission(question.permission, question.origin, *allowed)) app->schedule();
        if (allowed && !remember && app && privateMode) {
            for (const auto& each : app->windows)
                if (each->id == windowID) each->siteAnswers[known] = *allowed;
        } else if (allowed && !remember && tab)
            tab->siteAnswers[known] = *allowed;
        else if (!allowed && tab)
            tab->siteDismissed.insert(known);
        question.reply(allowed.value_or(false) && tab);
        i = 0;
    }
}
}

HRESULT askOnPage(TASKDIALOGCONFIG& config, int64_t tab, const std::string& origin, int accept, int* button, int* radio, BOOL* checked)
{
    Shown one { tab, origin, accept };
    shown.push_back(&one);
    config.dwFlags |= TDF_CALLBACK_TIMER;
    config.pfCallback = dialogEvent;
    config.lpCallbackData = LONG_PTR(&one);
    const auto result = showTaskDialog(&config, button, radio, checked);
    std::erase(shown, &one);
    return result;
}

std::optional<bool> siteAnswer(Tab& tab, const std::string& permission, const std::string& origin)
{
    auto& window = tab.window;
    auto& profile = window.app.profile;
    if (window.tor || window.closing || origin.empty()) return false;
    // Answers given for a time lapse (#344). A private window and an
    // off-the-record visit use a saved "no" but ask again instead of using a saved "yes".
    if (!profile.DropExpiredSitePermissions(static_cast<int64_t>(std::time(nullptr))).empty()) window.app.schedule();
    if (auto list = profile.sitePermissions.find(permission); list != profile.sitePermissions.end())
        if (auto saved = list->second.find(origin); saved != list->second.end() && (!saved->second || !tab.apart())) return saved->second;
    const auto known = key(permission, origin);
    const auto& own = window.privateMode ? window.siteAnswers : tab.siteAnswers;
    if (auto given = own.find(known); given != own.end()) return given->second;
    if (tab.siteDismissed.contains(known)) return false;
    return std::nullopt;
}

void refuseForPage(Tab& tab, const std::string& permission, const std::string& origin)
{
    tab.siteDismissed.insert(key(permission, origin));
}

bool refusedForPage(const Tab& tab, const std::string& permission, const std::string& origin)
{
    return tab.siteDismissed.contains(key(permission, origin));
}

std::wstring siteInQuestion(const std::string& origin)
{
    const auto host = AddressHost(origin);
    return wide(host.empty() ? origin : DisplayText(host, 80));
}

void askSite(int64_t tab, SiteQuestion question)
{
    requests.push_back({ tab, std::move(question) });
    onMain(next);
}

void showSiteQuestions()
{
    if (!requests.empty()) onMain(next);
}

// A question of the page before goes with it, and one that was only closed
// may come again.
void dropSiteQuestions(Tab& tab, const std::string& origin)
{
    tab.siteDismissed.clear();
    for (const auto* one : shown)
        if (one->dialog && one->tab == tab.id && one->origin != origin) PostMessageW(one->dialog, TDM_CLICK_BUTTON, IDCANCEL, 0);
    for (size_t i = 0; i < requests.size();) {
        if (requests[i].tab != tab.id || requests[i].question.origin == origin) {
            ++i;
            continue;
        }
        const auto request = std::move(requests[i]);
        requests.erase(requests.begin() + i);
        request.question.reply(false);
    }
}
}
