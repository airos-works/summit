#include "PageKeys.h"

#include "Browser.h"
#include "MainThread.h"
#include "core/Commands.h"
#include "core/Shortcuts.h"

#include <algorithm>
#include <array>
#include <deque>

namespace summit::win {

namespace {

constexpr std::array<std::string_view, pageKeyCount> commandIds { "find", "reload", "zoom-in", "zoom-out", "actual-size", "save-page", "print" };

// A page that is busy for longer doesn't keep Summit's command from the person.
constexpr UINT answerTime = 1000;
constexpr UINT_PTR answerTimer = 0x534b4559;

struct Press {
    int64_t window = 0, tab = 0;
    WKPageRef page = nullptr;
    WPARAM key = 0;
    unsigned command = 0;
    ULONGLONG due = 0;
    // Nothing is to run any more; only the answer is still to come.
    bool done = false;
};
// The presses no page has answered yet, in their order.
std::deque<Press> presses;

shortcuts::PressAgain again;
WKPageRef againPage = nullptr;
unsigned againCommand = 0;

// The command whose choice in Settings counts.
std::string_view choiceFor(unsigned command)
{
    switch (command) {
    case Find: case FindNext: case FindPrev: return "find";
    case Reload: return "reload";
    case ZoomIn: return "zoom-in";
    case ZoomOut: return "zoom-out";
    case ZoomReset: return "actual-size";
    case SavePage: case SavePDF: return "save-page";
    case PrintPage: return "print";
    }
    return {};
}

// The window, while the page is still the one that is shown.
Window* windowOf(const Press& press)
{
    if (!Application::shared) return nullptr;
    for (auto& window : Application::shared->windows)
        if (window->id == press.window) return !window->closing && window->tab() && window->tab()->id == press.tab ? window.get() : nullptr;
    return nullptr;
}

// Not from the engine's call: the command may close the page.
void run(const Press& press)
{
    onMain([press] {
        if (auto* window = windowOf(press)) window->command(press.command);
    });
}

// From the engine, for every Ctrl key combination in any page, in their order.
void answered(WKPageRef page, const MSG* message, bool handled)
{
    if (!message || (message->message != WM_KEYDOWN && message->message != WM_SYSKEYDOWN)) return;
    const auto found = std::ranges::find_if(presses, [&](const auto& press) { return press.page == page && press.key == message->wParam; });
    // Not a key that was offered, such as Ctrl+B.
    if (found == presses.end()) return;
    const auto press = *found;
    presses.erase(found);
    if (press.done) return;
    if (!handled) return run(press);
    const auto choice = choiceFor(press.command);
    if (!Application::shared || shortcuts::PolicyFor(Application::shared->profile.shortcuts, choice) != shortcuts::Policy::Ask) return;
    if (!windowOf(press)) return;
    againPage = page;
    againCommand = press.command;
    again.PageUsed(choice, choice, int64_t(GetTickCount64()));
    onMain([press, choice] {
        const auto* command = commands::Find(choice);
        if (auto* window = windowOf(press); window && command)
            window->showToast(wide(shortcuts::PressAgainText(utf8(shortcutFor(choice)), command->label)));
    });
}

void CALLBACK timedOut(HWND hwnd, UINT, UINT_PTR, DWORD)
{
    const auto now = GetTickCount64();
    ULONGLONG next = 0;
    for (auto& press : presses) {
        if (press.done) continue;
        if (press.due <= now) {
            press.done = true;
            run(press);
        } else if (!next || press.due < next) next = press.due;
    }
    if (next) SetTimer(hwnd, answerTimer, UINT(next - now), timedOut);
    else KillTimer(hwnd, answerTimer);
}

using SetAnswer = void (*)(void (*)(WKPageRef, const MSG*, bool));

SetAnswer engineFunction()
{
    static const auto function = [] {
        HMODULE engine = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&WKPageGetTypeID), &engine);
        return engine ? reinterpret_cast<SetAnswer>(GetProcAddress(engine, "WKSummitSetKeyAnswer")) : nullptr;
    }();
    return function;
}

} // namespace

std::span<const std::string_view> pageKeyCommands()
{
    return commandIds;
}

bool pageKeysAnswered()
{
    return engineFunction();
}

bool offerKey(Window& window, unsigned command, const MSG& message)
{
    const auto choice = choiceFor(command);
    auto* tab = window.tab();
    // Only a key for the page: not in the address field, in Find, or where
    // Summit shows something of its own in the page's place.
    if (choice.empty() || !tab || !tab->page || !tab->child || tab->failed || !engineFunction()) return false;
    if (message.hwnd != tab->child && !IsChild(tab->child, message.hwnd)) return false;
    if (shortcuts::PolicyFor(window.app.profile.shortcuts, choice) == shortcuts::Policy::Browser) return false;
    if (againPage == tab->page && againCommand == command && again.Take(choice, int64_t(GetTickCount64())) == choice) return false;
    again.Clear();
    static const bool asked = (engineFunction()(answered), true);
    (void)asked;
    Press press { window.id, tab->id, tab->page, message.wParam, command, GetTickCount64() + answerTime };
    // A key that is held down while the page still thinks means the command
    // once, but each step of the zoom.
    const bool repeated = message.lParam & (1 << 30);
    const bool zoom = command == ZoomIn || command == ZoomOut;
    press.done = repeated && !zoom && std::ranges::any_of(presses, [&](const auto& other) { return other.page == press.page && other.key == press.key; });
    // A new press must not postpone the first unanswered one.
    const bool waiting = std::ranges::any_of(presses, [&](const auto& other) { return !other.done && other.window == window.id; });
    if (!press.done && !waiting && !SetTimer(window.hwnd, answerTimer, answerTime, timedOut)) return false;
    presses.push_back(press);
    return true;
}

void pageKeysEnded(Tab& tab)
{
    if (againPage == tab.page) again.Clear();
    for (auto at = presses.begin(); at != presses.end();) {
        if (at->tab != tab.id) {
            ++at;
            continue;
        }
        if (!at->done) run(*at);
        at = presses.erase(at);
    }
}

void pageKeysForgotten(const Tab& tab)
{
    if (againPage == tab.page) again.Clear();
    std::erase_if(presses, [&](const auto& press) { return press.tab == tab.id; });
}

} // namespace summit::win
