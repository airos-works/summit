// Summit for Linux: H.264 on a system whose OpenH264 is a stand-in that plays
// nothing (Fedora's noopenh264, VideoDrivers.h). Many sites have their videos
// only in H.264 (Reddit, X, most news sites): a normal window says so, with a
// button that installs Cisco's library from Fedora's own repository for it.
// The system asks for the password (polkit); Summit never sees it.
#include "Browser.h"
#include "VideoDrivers.h"

#include <gio/gio.h>
#include <unistd.h>

#include <memory>
#include <thread>
#include <utility>

namespace summit::desktop {

namespace {

constexpr const char* kDnf = "/usr/bin/dnf";
constexpr const char* kPkexec = "/usr/bin/pkexec";

// dnf can install a package here: not on an image-based Fedora (Silverblue,
// Kinoite), whose /usr is read-only.
bool CanInstall()
{
    return !access(kDnf, X_OK) && !access(kPkexec, X_OK) && access("/run/ostree-booted", F_OK);
}

} // namespace

// Where to say something about this computer: the window in use, unless it is
// a private one.
WindowDelegate* Browser::noticeWindow()
{
    if (fFocused && !fFocused->isPrivate() && fFocused->delegate())
        return fFocused->delegate();
    for (auto& window : fWindows) {
        if (!window->isPrivate() && window->delegate())
            return window->delegate();
    }
    return nullptr;
}

void Browser::offerH264()
{
    // Safe Mode has its own message in the same bar, and the first-run setup
    // comes first (finishFirstRun calls this again).
    if (fH264Asked || fFirstRunPending || fSafeMode || fProfile.h264NoticeOff || AutomationRequested())
        return;
    fH264Asked = true;
    // A moment later, once the first pages load: GStreamer's list of decoders
    // is read on a thread.
    g_timeout_add_seconds_once(3, [](gpointer) {
        std::thread([] {
            if (!OpenH264IsStandIn() || HasH264Decoder())
                return;
            g_idle_add_once([](gpointer) { Browser::shared().showH264Notice(); }, nullptr);
        }).detach();
    }, nullptr);
}

void Browser::showH264Notice()
{
    if (fQuitting)
        return;
    auto* delegate = noticeWindow();
    if (!delegate) {
        fH264Asked = false; // the next normal window
        return;
    }
    std::vector<WindowDelegate::NoticeAction> actions;
    std::string text = "Videos on many sites need H.264, which this computer cannot play yet.";
    if (CanInstall())
        actions.push_back({ "Install OpenH264", [] { Browser::shared().installOpenH264(); } });
    else
        text += " Install your distribution's openh264 package to play them.";
    actions.push_back({ "Don't Show Again", [] {
        Browser::shared().profile().h264NoticeOff = true;
        Browser::shared().saveSoon();
    } });
    delegate->actionNotice(text, std::move(actions));
}

void Browser::installOpenH264()
{
    g_autoptr(GError) error = nullptr;
    // The system's password dialog names the command.
    GSubprocess* process = g_subprocess_new(static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_SILENCE),
        &error, kPkexec, kDnf, "-y", "install", "openh264", nullptr);
    static constexpr const char* kFailed = "OpenH264 was not installed. To install it in a terminal: sudo dnf install openh264";
    if (!process) {
        g_warning("Summit: installing openh264: %s", error->message);
        if (auto* delegate = noticeWindow())
            delegate->actionNotice(kFailed, {});
        return;
    }
    if (auto* delegate = noticeWindow())
        delegate->actionNotice("Installing OpenH264…", {});
    g_subprocess_wait_async(process, nullptr, [](GObject* source, GAsyncResult* result, gpointer) {
        auto* process = G_SUBPROCESS(source);
        g_subprocess_wait_finish(process, result, nullptr);
        const int status = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : -1;
        g_object_unref(process);
        auto& browser = Browser::shared();
        auto* delegate = browser.noticeWindow();
        // pkexec's 126: the password dialog was closed. The offer stays.
        if (status == 126) {
            browser.showH264Notice();
            return;
        }
        const bool installed = !status && !OpenH264IsStandIn();
        g_message("Summit: installing openh264: %s (%d)", installed ? "done" : "failed", status);
        if (!delegate)
            return;
        // Web processes that run took their decoders from the environment
        // this process set when it started (ConfigureVideoForDisplay).
        delegate->actionNotice(installed ? "OpenH264 is installed. Quit Summit and start it again to play H.264 videos." : kFailed, {});
    }, nullptr);
}

} // namespace summit::desktop
