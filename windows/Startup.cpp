#include "Browser.h"
#include "Extensions.h"
#include "Downloads.h"
#include "Menu.h"
#include "core/CloseQuestions.h"
#include <sstream>

// Starting Summit (#728), and the questions before closing (#729):
// docs/windows.md. The profile has the choices; opening at login is an entry
// of Windows' list of the person's start-up apps.
namespace summit::win {
namespace {
constexpr wchar_t runKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
// Where Settings and Task Manager note that the person turned one off.
constexpr wchar_t approvedKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr wchar_t runName[] = L"Summit";
}

// The launcher beside the versions Setup keeps, which stays over updates.
fs::path launcher()
{
    wchar_t path[32768];
    const fs::path here(std::wstring(path, GetModuleFileNameW(nullptr, path, std::size(path))));
    const auto folder = here.parent_path();
    std::error_code error;
    if (folder.filename().wstring().starts_with(L"app-") && fs::exists(folder.parent_path() / L"Summit.exe", error)) return folder.parent_path() / L"Summit.exe";
    return here;
}

bool opensAtLogin()
{
    if (RegGetValueW(HKEY_CURRENT_USER, runKey, runName, RRF_RT_REG_SZ, nullptr, nullptr, nullptr)) return false;
    BYTE state[64] {};
    DWORD size = sizeof(state);
    return RegGetValueW(HKEY_CURRENT_USER, approvedKey, runName, RRF_RT_REG_BINARY, nullptr, state, &size) || !(state[0] & 1);
}

bool setOpenAtLogin(bool on)
{
    const auto command = L"\"" + launcher().wstring() + L"\"";
    // Turned off in Windows' own list earlier: this is the newer choice.
    RegDeleteKeyValueW(HKEY_CURRENT_USER, approvedKey, runName);
    const auto error = on ? RegSetKeyValueW(HKEY_CURRENT_USER, runKey, runName, REG_SZ, command.c_str(), DWORD((command.size() + 1) * sizeof(wchar_t)))
        : RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey, runName);
    return !error || (!on && error == ERROR_FILE_NOT_FOUND);
}

std::string Application::startPagesText() const
{
    std::string text;
    for (const auto& page : profile.startPages) text += (text.empty() ? "" : " ") + page;
    return text;
}

bool Application::setStartPages(const std::string& text)
{
    // Addresses between spaces; a word that is none is refused rather than
    // searched for at every start.
    std::vector<std::string> pages;
    std::istringstream words(text);
    for (std::string word; words >> word;) {
        while (word.ends_with(',') || word.ends_with(';')) word.pop_back();
        if (word.empty()) continue;
        const auto address = ResolveAddress(word);
        if (!address.error.empty() || address.search || address.url.empty() || pages.size() >= Profile::kMaxStartPages) return false;
        if (std::ranges::find(pages, address.url) == pages.end()) pages.push_back(address.url);
    }
    profile.startPages = std::move(pages);
    schedule();
    return true;
}

// What a window opens with, before it does: the pages to open at every start,
// in the last one, and with "load no tab" a blank tab that is shown.
void Application::startWith(WindowSession& session, bool pages)
{
    auto place = [&](const std::string& url) {
        const auto found = std::ranges::find(session.tabs, url, &PageRecord::url);
        if (found != session.tabs.end()) return size_t(found - session.tabs.begin());
        session.tabs.push_back({ url });
        return session.tabs.size() - 1;
    };
    const bool fresh = session.tabs.empty(), blank = profile.restoreSession && profile.startUnloaded;
    std::optional<size_t> first;
    for (const auto& page : pages ? profile.startPages : std::vector<std::string>()) {
        // A pin's page opens in the pin, once there is a window.
        if (const auto pin = std::ranges::find(session.tabs, page, &PageRecord::url) == session.tabs.end() ? pinOfPage(page) : std::string(); !pin.empty()) {
            if (startPins.empty()) selectStartPin = !first && (fresh || blank);
            startPins.push_back(pin);
            continue;
        }
        const auto at = place(page);
        if (!first) first = at;
    }
    if (first && (fresh || blank)) session.selected = *first;
    else if (blank && !fresh) {
        // The blank tab of the last start, if it is still there.
        for (size_t i = session.pinned; i < session.tabs.size(); ++i)
            if (session.tabs[i].url.empty() || session.tabs[i].url == "summit:home") {
                session.selected = i;
                return;
            }
        session.selected = place("summit:home");
    }
}

// ---- Questions ----

// Whether to go on: at once without a question, else as the person answers.
bool Window::ask(Closing closing, const ClosingState& state)
{
    if (app.ending) return true;
    const auto question = AskBeforeClosing(closing, state, app.profile);
    if (!question) return true;
    if (asking) return false;
    asking = true;
    bool never = false;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    // The menus here name things in sentence case.
    auto text = wide(question->title + "\n\n" + question->text), confirm = wide(question->confirm);
    for (const auto& [from, to] : { std::pair { L"Reopen Closed Tab", L"Reopen closed tab" }, { L"Reopen Closed Window in the history", L"Reopen closed tab" },
             { L"Undo Tab Change", L"Undo tab change" },
             { L"Close Group", L"Close group" }, { L"Close Window", L"Close window" } })
        for (auto* part : { &text, &confirm })
            if (const auto at = part->rfind(from); at != std::wstring::npos) part->replace(at, wcslen(from), to);
    const bool on = askQuestion(hwnd, L"Summit", text, confirm, L"Don’t ask again", &never);
    asking = false;
    if (on && never) {
        StopAsking(closing, app.profile);
        app.schedule();
    }
    return on;
}

// ---- Safe Mode ----

std::optional<TranslationNotice> Application::safeNotice() const
{
    const bool session = keepSession && profile.restoreSession && std::ranges::any_of(profile.windows, [](const auto& saved) { return !saved.tabs.empty(); });
    const bool off = extensions && extensions->offForSafeMode();
    if (!safeMode || safeNoticeClosed || (!session && !off)) return {};
    TranslationNotice notice { "Summit started in Safe Mode: " + std::string(!off ? "the last session was not restored."
        : session ? "extensions are off and the last session was not restored." : "extensions are off."), {} };
    if (session) notice.buttons.push_back({ "Restore Last Session", "safe-session" });
    if (off) notice.buttons.push_back({ "Turn Extensions Back On", "safe-extensions" });
    notice.buttons.push_back({ "OK", "safe-ok" });
    return notice;
}

bool Application::safeCommand(const std::string& chosen)
{
    if (!chosen.starts_with("safe-")) return false;
    if (chosen == "safe-session" && std::exchange(keepSession, false)) openLastSession(nullptr);
    else if (chosen == "safe-extensions" && extensions) extensions->turnOnAfterSafeMode();
    else safeNoticeClosed = true;
    for (const auto& window : windows) {
        window->layout();
        window->invalidate();
    }
    return true;
}

bool Window::askToClose()
{
    ClosingState state;
    state.tabs = tabs.size();
    state.windows = app.windows.size();
    state.privateWindow = privateMode;
    state.lastWindow = !privateMode && std::ranges::none_of(app.windows, [this](auto& other) { return other.get() != this && !other->privateMode && !other->closing; });
    // The last window's closing quits: downloads that cannot go on later are lost.
    if (std::ranges::none_of(app.windows, [this](auto& other) { return other.get() != this && !other->closing; })) state.downloads = app.downloads->lostByQuitting();
    return ask(state.downloads && app.profile.closeWarnings.downloads ? Closing::Quit : Closing::Window, state);
}

void Window::closeGroup(int64_t id)
{
    const auto* group = strip.FindGroup(id);
    if (!group) return;
    ClosingState state;
    state.tabs = strip.Members(id).size();
    state.group = group->title;
    state.undoesTabs = true;
    const auto name = group->title.empty() ? std::wstring(L"the group") : L"“" + wide(group->title) + L"”";
    if (ask(Closing::Group, state) && strip.FindGroup(id)) closeTogether(strip.Members(id), L"Closed " + name + L".", false, "Close group");
}
}
