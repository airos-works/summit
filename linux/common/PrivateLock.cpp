// Summit for Linux: Lock Private Windows (#430), as air/OS's (main.cpp
// LockPrivateWindows, ui/PrivateWindowLock.cpp): private and Tor windows
// hidden and their media paused until unlocked, locked by the menu, after
// minutes without input and when the screen saver starts, and closed after
// the longer time without input. As on air/OS, a finger the fingerprint
// reader knows (fprintd, Fingerprint.h) unlocks them where there is one;
// without one Unlock shows them again (Linux has no primary password).
#include "Browser.h"
#include "Fingerprint.h"
#include "WorldScripts.h"
#include "core/LogText.h"

#include <gio/gio.h>

namespace summit::desktop {

namespace {

constexpr const char* kPauseMedia = "document.querySelectorAll('video, audio').forEach(media => media.pause()), 'paused'";

bool IsPrivateWindow(const Window& window)
{
    return window.isPrivate() || window.isTor();
}

} // namespace

void Browser::noteInput()
{
    fLastInput = g_get_monotonic_time();
    spacesUsed();
}

void Browser::lockPrivateWindows()
{
    bool any = false;
    for (auto& window : fWindows) {
        if (!IsPrivateWindow(*window))
            continue;
        any = true;
        // Nothing plays on while nobody can see the window.
        for (auto& tab : window->tabs())
            if (tab->view())
                webkit_web_view_evaluate_javascript(tab->view(), kPauseMedia, -1, HeldWorld("summit-lock"), nullptr, nullptr, nullptr, nullptr);
        if (auto* delegate = window->delegate())
            delegate->setLocked(true);
    }
    if (!any || fPrivateLocked)
        return;
    fPrivateLocked = true;
    if (log::Names())
        g_message("Summit: private windows locked");
    if (privateLockShown)
        privateLockShown(true);
}

bool Browser::privateUnlockNeedsFinger() const
{
    return Passkeys::fingerprintConfirms();
}

void Browser::verifyPrivateUnlock(std::function<void(const std::string&)> status)
{
    Fingerprint::shared().verify([this, status](Fingerprint::Event event, int triesLeft) {
        if (!fPrivateLocked)
            return;
        switch (event) {
        case Fingerprint::Event::Match:
            if (log::Names())
                g_message("Summit: private windows unlocked with a finger");
            unlockPrivateWindows(false);
            return;
        case Fingerprint::Event::NoMatch:
            status(std::string("Not recognized. Try again.")
                + (triesLeft <= 2 ? " " + std::to_string(triesLeft) + (triesLeft == 1 ? " try left." : " tries left.") : ""));
            return;
        case Fingerprint::Event::Retry:
            status("Lift your finger, then touch the reader again.");
            return;
        case Fingerprint::Event::GaveUp:
            status("The fingerprint reader did not recognize a finger. Try Again asks it again.");
            return;
        case Fingerprint::Event::Failed:
            status("The fingerprint reader cannot be used now. Try Again asks it again.");
            return;
        }
    }, 60);
}

void Browser::unlockPrivateWindows(bool close)
{
    // Closing ends the windows (their last tab asks the interface to close
    // them, which takes them from fWindows): by id, not while iterating.
    std::vector<uint64_t> ids;
    for (auto& window : fWindows)
        if (IsPrivateWindow(*window))
            ids.push_back(window->id());
    const bool wasLocked = fPrivateLocked;
    fPrivateLocked = false;
    if (wasLocked && privateUnlockNeedsFinger())
        Fingerprint::shared().stop();
    for (uint64_t id : ids) {
        auto found = std::find_if(fWindows.begin(), fWindows.end(), [id](const auto& window) { return window->id() == id; });
        if (found == fWindows.end())
            continue;
        Window& window = **found;
        if (close)
            window.closeAll();
        else if (auto* delegate = window.delegate())
            delegate->setLocked(false);
    }
    if (wasLocked && privateLockShown)
        privateLockShown(false);
}

void Browser::watchPrivateLock()
{
    fLastInput = g_get_monotonic_time();
    // Every 15 seconds: the times without input (only while there are
    // private windows to lock or close).
    fPrivateLockPulse = g_timeout_add_seconds(15, [](gpointer data) -> gboolean {
        static_cast<Browser*>(data)->privateLockPulse();
        return G_SOURCE_CONTINUE;
    }, this);
    // The screen saver: GNOME's and the freedesktop name (KDE's) tell when
    // it starts.
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus)
        return;
    for (const char* interface : { "org.gnome.ScreenSaver", "org.freedesktop.ScreenSaver" }) {
        fScreenSaverSubscriptions.push_back(g_dbus_connection_signal_subscribe(bus, nullptr, interface, "ActiveChanged", nullptr, nullptr,
            G_DBUS_SIGNAL_FLAGS_NONE,
            [](GDBusConnection*, const char*, const char*, const char*, const char*, GVariant* parameters, gpointer data) {
                auto* browser = static_cast<Browser*>(data);
                gboolean active = FALSE;
                if (g_variant_is_of_type(parameters, G_VARIANT_TYPE("(b)")))
                    g_variant_get(parameters, "(b)", &active);
                if (active && browser->fProfile.lockPrivateWindowsOnScreenSaver)
                    browser->lockPrivateWindows();
                if (active && browser->fProfile.spaceLocks.withScreen)
                    browser->lockAllSpaces();
            },
            this, nullptr));
    }
}

void Browser::privateLockPulse()
{
    const int lockMinutes = fProfile.lockPrivateWindowsMinutes, closeMinutes = fProfile.closePrivateWindowsMinutes;
    if (lockMinutes <= 0 && closeMinutes <= 0)
        return;
    if (std::none_of(fWindows.begin(), fWindows.end(), [](const auto& window) { return IsPrivateWindow(*window); }))
        return;
    const int64_t idle = g_get_monotonic_time() - fLastInput;
    constexpr int64_t kMinute = 60 * G_USEC_PER_SEC;
    if (closeMinutes > 0 && idle >= closeMinutes * kMinute) {
        if (log::Names())
            g_message("Summit: closing private windows after %d minutes without input", closeMinutes);
        unlockPrivateWindows(true);
    } else if (lockMinutes > 0 && !fPrivateLocked && idle >= lockMinutes * kMinute)
        lockPrivateWindows();
}

} // namespace summit::desktop
