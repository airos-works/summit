// The questions before closing a window or a group of several tabs, and
// quitting while files download (#729), core's CloseQuestions.h, for GNOME
// and KDE. docs/linux.md.
#include "common/Browser.h"
#include "common/Downloads.h"

#include "core/CloseQuestions.h"

#include <algorithm>

namespace summit::desktop {

namespace {

// A D-Bus answer, only if it comes at once: nothing waits for a service that
// does not run.
bool Asks(GBusType type, const char* name, const char* path, const char* interface, const char* method, GVariant* arguments)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(type, nullptr, nullptr);
    if (!bus) {
        if (arguments)
            g_variant_unref(g_variant_ref_sink(arguments));
        return false;
    }
    g_autoptr(GVariant) answer = g_dbus_connection_call_sync(bus, name, path, interface, method, arguments, nullptr,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, 200, nullptr, nullptr);
    if (!answer || g_variant_n_children(answer) != 1)
        return false;
    g_autoptr(GVariant) value = g_variant_get_child_value(answer, 0);
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
        GVariant* inner = g_variant_get_variant(value);
        g_variant_unref(value);
        value = inner;
    }
    return g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN) && g_variant_get_boolean(value);
}

// The computer shuts down, or the person logs out: Plasma asks every window
// to close then, GNOME ends the program (SIGTERM, which never asks).
bool SessionEnding()
{
    return Asks(G_BUS_TYPE_SESSION, "org.kde.ksmserver", "/KSMServer", "org.kde.KSMServerInterface", "isShuttingDown", nullptr)
        || Asks(G_BUS_TYPE_SYSTEM, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.DBus.Properties", "Get",
            g_variant_new("(ss)", "org.freedesktop.login1.Manager", "PreparingForShutdown"));
}

size_t RunningDownloads(Downloads& downloads)
{
    return size_t(std::count_if(downloads.items().begin(), downloads.items().end(), [](const auto& item) {
        return item->download && item->record.state == DownloadStatus::State::Active;
    }));
}

} // namespace

bool Browser::ask(Window& window, summit::Closing closing, const summit::ClosingState& state, std::function<void()> then)
{
    if (fAutomation || fQuitting || !window.fDelegate)
        return false;
    if (window.fAskingToClose)
        return true;
    const auto question = summit::AskBeforeClosing(closing, state, fProfile);
    if (!question || SessionEnding())
        return false;
    window.fAskingToClose = true;
    window.fDelegate->confirmWithOption(question->title, question->text, question->confirm, "Don't ask again",
        [this, id = window.id(), closing, then = std::move(then)](bool goOn, bool never) {
            for (const auto& window : fWindows)
                if (window->id() == id)
                    window->fAskingToClose = false;
            if (!goOn)
                return;
            if (never) {
                summit::StopAsking(closing, fProfile);
                saveSoon();
            }
            then();
        });
    return true;
}

bool Browser::askBeforeClosing(Window& window, std::function<void()> then)
{
    if (window.fCloseAnswered)
        return false;
    summit::ClosingState state;
    state.tabs = window.tabs().size();
    state.windows = fWindows.size();
    state.privateWindow = window.isPrivate();
    state.lastWindow = !window.isPrivate() && std::none_of(fWindows.begin(), fWindows.end(), [&](const auto& other) {
        return other.get() != &window && !other->isPrivate() && other->webApp().empty();
    });
    // The last window's closing quits, and stops the downloads.
    if (fWindows.size() == 1 && !keepRunningForNotifications())
        state.downloads = RunningDownloads(*fDownloads);
    auto answered = [this, id = window.id(), then = std::move(then)] {
        for (const auto& window : fWindows) {
            if (window->id() == id) {
                window->fCloseAnswered = true;
                then();
                return;
            }
        }
    };
    if (state.downloads && fProfile.closeWarnings.downloads)
        return ask(window, summit::Closing::Quit, state, std::move(answered));
    return ask(window, summit::Closing::Window, state, std::move(answered));
}

bool Browser::askBeforeQuitting(std::function<void()> then)
{
    Window* window = fFocused;
    if (!window && !fWindows.empty())
        window = fWindows.back().get();
    if (!window)
        return false;
    summit::ClosingState state;
    state.windows = fWindows.size();
    state.downloads = RunningDownloads(*fDownloads);
    return ask(*window, summit::Closing::Quit, state, std::move(then));
}

void Browser::closeGroupAsking(Window& window, int64_t group)
{
    summit::ClosingState state;
    state.tabs = size_t(std::count_if(window.tabs().begin(), window.tabs().end(), [&](const auto& tab) { return window.inGroup(*tab, group); }));
    if (const auto* found = window.group(group))
        state.group = found->title;
    // Its window goes with the last tabs, and their undo with it.
    state.undoesTabs = state.tabs < window.tabs().size();
    state.privateWindow = window.isPrivate();
    auto close = [this, id = window.id(), group] {
        for (const auto& window : fWindows) {
            if (window->id() == id) {
                window->closeGroup(group);
                return;
            }
        }
    };
    if (!ask(window, summit::Closing::Group, state, close))
        close();
}

} // namespace summit::desktop
