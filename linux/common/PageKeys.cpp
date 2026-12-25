#include "PageKeys.h"

#include "Browser.h"

#include "core/Shortcuts.h"

#include <algorithm>
#include <array>
#include <deque>
#include <dlfcn.h>
#include <memory>

namespace summit::desktop {

namespace {

constexpr std::array<std::string_view, 7> kCommands { "find", "reload", "zoom-in", "zoom-out", "actual-size", "save-page", "print" };

// A page that is busy for longer doesn't keep Summit's command from the person.
constexpr unsigned kAnswerMs = 1000;

// The engine's side (UIProcess/API/glib/WebKitWebView.cpp): one call for each
// key pressed in the view, in the order they came.
using KeyHandler = void (*)(WebKitWebView*, guint keyval, gboolean control, gboolean handled, gpointer);
using SetKeyHandler = void (*)(WebKitWebView*, KeyHandler, gpointer);

SetKeyHandler EngineFunction()
{
    static const auto function = reinterpret_cast<SetKeyHandler>(dlsym(RTLD_DEFAULT, "webkit_summit_web_view_set_key_handler"));
    return function;
}

shortcuts::PressAgain& Again()
{
    static shortcuts::PressAgain again;
    return again;
}

int64_t NowMs()
{
    return g_get_monotonic_time() / 1000;
}

// The presses a page has not answered yet.
struct Waiting {
    struct Press {
        uint64_t number;
        PageKey key;
        // Summit's command ran meanwhile; the answer is still to come.
        bool late = false;
    };
    std::deque<Press> presses;
    uint64_t numbers = 0;

    // Not from the engine's call: the command may close the page.
    static void Run(PageKey key)
    {
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            static_cast<PageKey*>(data)->run();
            return G_SOURCE_REMOVE;
        }, new PageKey(std::move(key)), [](gpointer data) { delete static_cast<PageKey*>(data); });
    }

    void answered(unsigned keyval, bool handled)
    {
        const auto found = std::find_if(presses.begin(), presses.end(), [&](const auto& press) { return press.key.keyval == keyval; });
        // Not a key that was offered, such as Ctrl+B.
        if (found == presses.end())
            return;
        auto press = std::move(*found);
        presses.erase(presses.begin(), found + 1);
        if (press.late)
            return;
        if (!handled) {
            Run(std::move(press.key));
            return;
        }
        if (shortcuts::PolicyFor(Browser::shared().profile().shortcuts, press.key.command) != shortcuts::Policy::Ask)
            return;
        Again().PageUsed(press.key.command, press.key.command, NowMs());
        press.key.notice(shortcuts::PressAgainText(press.key.keysLabel, press.key.label));
    }

    void timedOut(uint64_t number)
    {
        for (auto& press : presses) {
            if (press.number != number || press.late)
                continue;
            press.late = true;
            Run(press.key);
        }
    }

    // Its process is gone, and the answers with it.
    void ended()
    {
        for (auto& press : std::exchange(presses, {}))
            if (!press.late)
                Run(std::move(press.key));
    }
};

Waiting& WaitingOf(WebKitWebView* view)
{
    constexpr auto kName = "summit-page-keys";
    if (auto* waiting = static_cast<std::shared_ptr<Waiting>*>(g_object_get_data(G_OBJECT(view), kName)))
        return **waiting;
    auto* waiting = new std::shared_ptr<Waiting>(std::make_shared<Waiting>());
    g_object_set_data_full(G_OBJECT(view), kName, waiting, [](gpointer data) { delete static_cast<std::shared_ptr<Waiting>*>(data); });
    EngineFunction()(view, [](WebKitWebView* view, guint keyval, gboolean control, gboolean handled, gpointer) {
        if (control)
            WaitingOf(view).answered(keyval, handled);
    }, nullptr);
    g_signal_connect(view, "web-process-terminated", G_CALLBACK(+[](WebKitWebView* view, WebKitWebProcessTerminationReason, gpointer) {
        WaitingOf(view).ended();
    }), nullptr);
    return **waiting;
}

} // namespace

std::span<const std::string_view> PageKeyCommands()
{
    return kCommands;
}

bool OfferKey(WebKitWebView* view, PageKey key)
{
    if (!view || !EngineFunction() || std::find(kCommands.begin(), kCommands.end(), key.command) == kCommands.end())
        return false;
    if (shortcuts::PolicyFor(Browser::shared().profile().shortcuts, key.command) == shortcuts::Policy::Browser)
        return false;
    if (Again().Take(key.command, NowMs()) == key.command)
        return false;
    auto& waiting = WaitingOf(view);
    const auto number = ++waiting.numbers;
    waiting.presses.push_back({ number, std::move(key) });
    struct Timeout {
        std::weak_ptr<Waiting> waiting;
        uint64_t number;
    };
    auto* shared = static_cast<std::shared_ptr<Waiting>*>(g_object_get_data(G_OBJECT(view), "summit-page-keys"));
    g_timeout_add_full(G_PRIORITY_DEFAULT, kAnswerMs, [](gpointer data) -> gboolean {
        auto* timeout = static_cast<Timeout*>(data);
        if (auto waiting = timeout->waiting.lock())
            waiting->timedOut(timeout->number);
        return G_SOURCE_REMOVE;
    }, new Timeout { *shared, number }, [](gpointer data) { delete static_cast<Timeout*>(data); });
    return true;
}

} // namespace summit::desktop
