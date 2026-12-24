#include "Browser.h"
#include "MainThread.h"
#include "Menu.h"
#include "core/ExternalLinks.h"
#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKSecurityOriginRef.h>
#include <WebKit/WKURLRequest.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <thread>

// Links for other programs (#815). The rules and words are in
// core/ExternalLinks.h.
namespace summit::win {
namespace {
// Longer ones are cut or refused by Windows' own functions.
constexpr size_t limit = 2048;
// One question at a time, in all windows: a page cannot stack them.
bool asking = false;
HWND dialog = nullptr;
int64_t askingTab = 0;

std::wstring association(const std::string& scheme, ASSOCSTR kind)
{
    wchar_t text[1024] {};
    DWORD size = 1024;
    if (FAILED(AssocQueryStringW(ASSOCF_IS_PROTOCOL | ASSOCF_NOTRUNCATE, kind, wide(scheme).c_str(), nullptr, text, &size))) return {};
    return text;
}

// The program for the scheme by name, empty without one. Never Summit: the
// link would come back.
std::string programFor(const std::string& scheme)
{
    wchar_t own[MAX_PATH] {};
    GetModuleFileNameW(nullptr, own, MAX_PATH);
    const auto file = association(scheme, ASSOCSTR_EXECUTABLE);
    if (!file.empty() && !_wcsicmp(PathFindFileNameW(file.c_str()), PathFindFileNameW(own))) return {};
    auto name = association(scheme, ASSOCSTR_FRIENDLYAPPNAME);
    if (name.empty() && !file.empty()) name = PathFindFileNameW(file.c_str());
    return DisplayText(utf8(name), 80);
}

void start(const std::string& url, int64_t windowID)
{
    // The program comes to the front, as after a click in the shell.
    AllowSetForegroundWindow(ASFW_ANY);
    std::thread([address = wide(externallinks::ForProgram(url)), windowID] {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        SHELLEXECUTEINFOW info { sizeof info };
        info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.lpVerb = L"open";
        info.lpFile = address.c_str();
        info.nShow = SW_SHOWNORMAL;
        const bool started = ShellExecuteExW(&info);
        if (com) CoUninitialize();
        if (!started) onMain([windowID] {
            if (!Application::shared) return;
            for (const auto& window : Application::shared->windows)
                if (window->id == windowID && !window->closing) window->showToast(wide(externallinks::DidNotStart()));
        });
    }).detach();
}
}

void Tab::handOn(const std::string& url, externallinks::Request request)
{
    auto& app = window.app;
    const auto decision = externallinks::Decide(request, app.profile);
    if (decision == externallinks::Answer::Refuse || window.closing || !externallinks::MayHandOn(url, limit)) return;
    if (asking || !IsWindowEnabled(window.hwnd)) return;
    const auto program = programFor(request.scheme);
    if (program.empty()) {
        if (!request.gesture) askedProgram = GetTickCount64();
        window.showToast(wide(externallinks::NoProgram(request.scheme)));
        return;
    }
    if (decision == externallinks::Answer::Open) return start(url, window.id);
    asking = true;
    askingTab = id;
    bool always = false;
    const auto option = wide(externallinks::Option(request));
    const auto tabID = id, windowID = window.id;
    const bool open = askQuestion(window.hwnd, wide(externallinks::Title(program)), wide(externallinks::Text(request.origin, program, url)), L"Open",
        option.empty() ? nullptr : option.c_str(), &always, &dialog, true);
    asking = false;
    askingTab = 0;
    // The question ran the message loop: the tab may be gone.
    auto* tab = Application::shared ? Application::shared->findTab(tabID) : nullptr;
    if (!tab) return;
    tab->askedProgram = GetTickCount64();
    tab->startOver(); // when it had nothing else to show
    if (!open) return;
    if (always && app.profile.AllowExternalApplication(request.scheme, request.origin, true)) app.schedule();
    start(url, windowID);
}

void Tab::dropQuestion()
{
    if (askingTab == id && dialog) PostMessageW(dialog, WM_COMMAND, IDCANCEL, 0);
}

bool Tab::asksProgram() const { return asking && askingTab == id; }

bool Tab::handsOn(WKNavigationActionRef action)
{
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    if (!externallinks::Is(url)) return false;
    externallinks::Request request;
    request.scheme = URLScheme(url);
    const auto page = ProtocolOrigin(arrivedURL());
    request.origin = page;
    if (const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action))) {
        const auto own = ProtocolOrigin(utf8(string(adopt(WKSecurityOriginCopyToString(adopt(WKFrameInfoCopySecurityOrigin(frame.get())).get())).get())));
        // A page's own empty frame has no site of its own.
        if (!own.empty()) request.origin = own;
        request.otherFrame = !WKFrameInfoGetIsMainFrame(frame.get()) && request.origin != page;
    }
    request.gesture = WKNavigationActionHasUnconsumedUserGesture(action);
    request.privateWindow = window.privateMode;
    request.shown = window.onScreen(*this) && !window.minimized;
    request.asked = askedProgram;
    window.lastClick = {};
    // Not from inside the engine's call. A preview has no place for a question.
    onMain([id = id, url, request] {
        if (auto* tab = Application::shared ? Application::shared->findTab(id) : nullptr) tab->handOn(url, request);
    });
    return true;
}
}
