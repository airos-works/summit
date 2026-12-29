// Summit for Linux: missing video codecs (VideoCodecs.h). On Fedora the
// OpenH264 library is a stand-in that plays nothing (noopenh264,
// VideoDrivers.h), and many sites have their videos only in H.264 (Reddit,
// X, most news sites). Such a video says so itself, a normal window does once
// per start, and Preferences > General > Browsing has the state; each can
// install the codecs from the distribution's own repositories. The system
// asks for the password (polkit); Summit never sees it.
#include "VideoCodecs.h"

#include "Browser.h"
#include "PictureInPicture.h"
#include "VideoDrivers.h"
#include "WorldScripts.h"
#include "core/LogText.h"

#include <gio/gio.h>
#include <unistd.h>

#include <cstdio>
#include <memory>
#include <utility>

namespace summit::desktop {

namespace codecs = summit::videocodecs;

namespace {

constexpr const char* kPkexec = "/usr/bin/pkexec";
constexpr const char* kGeneration = "summit-video-help-generation";

codecs::System ThisSystem()
{
    g_autofree char* text = nullptr;
    if (!g_file_get_contents("/etc/os-release", &text, nullptr, nullptr))
        g_file_get_contents("/usr/lib/os-release", &text, nullptr, nullptr);
    return codecs::SystemOf(text ? text : "", !access("/run/ostree-booted", F_OK), InAppImage());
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

int PrintVideoCodecs()
{
    std::printf("%s\n", codecs::ToLine(FindVideoDecoders()).c_str());
    return 0;
}

VideoCodecs::VideoCodecs(Browser& browser)
    : fBrowser(browser)
    , fSystem(ThisSystem())
{
}

void VideoCodecs::start()
{
    // The first-run setup comes first (finishFirstRun calls this again).
    if (AutomationRequested() || fBrowser.firstRunPending())
        return;
    if (fStarted) {
        if (fCodecs)
            showNotice();
        return;
    }
    fStarted = true;
    // A moment later, once the first pages load.
    g_timeout_add_seconds_once(2, [](gpointer) {
        auto& self = Browser::shared().videoCodecs();
        self.check([] { Browser::shared().videoCodecs().showNotice(); });
    }, nullptr);
}

void VideoCodecs::check(std::function<void()> done)
{
    if (fBrowser.quitting() || fPhase != codecs::Phase::Idle)
        return;
    g_autoptr(GError) error = nullptr;
    auto* process = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error, "/proc/self/exe", "--video-codecs", nullptr);
    if (!process) {
        g_warning("Summit: looking for video codecs: %s", log::Plain(error->message));
        return;
    }
    g_subprocess_communicate_utf8_async(process, nullptr, nullptr, [](GObject* source, GAsyncResult* result, gpointer data) {
        std::unique_ptr<std::function<void()>> done(static_cast<std::function<void()>*>(data));
        g_autofree char* text = nullptr;
        g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), result, &text, nullptr, nullptr);
        g_object_unref(source);
        auto& self = Browser::shared().videoCodecs();
        const auto found = codecs::FromLine(text ? text : "");
        if (Browser::shared().quitting() || self.fPhase != codecs::Phase::Idle)
            return;
        if (!found)
            g_warning("Summit: the process that looks for video codecs gave no answer");
        else if (self.fCodecs != found) {
            self.fCodecs = found;
            g_message("Summit: %s", log::Plain(codecs::ToLine(*found)));
            self.changed();
        }
        if (*done)
            (*done)();
    }, new std::function<void()>(std::move(done)));
}

void VideoCodecs::changed()
{
    ++fGeneration;
    fBrowser.pageTools().videoCodecsChanged();
    // A watcher may go, or come, while they are called.
    const auto watchers = fWatchers;
    for (const auto& [id, call] : watchers)
        if (fWatchers.contains(id))
            call();
}

void VideoCodecs::setPhase(codecs::Phase phase)
{
    fPhase = phase;
    changed();
}

int VideoCodecs::watch(std::function<void()> call)
{
    fWatchers.emplace(fNextWatcher, std::move(call));
    return fNextWatcher++;
}

void VideoCodecs::unwatch(int id)
{
    fWatchers.erase(id);
}

std::string VideoCodecs::status() const
{
    return fCodecs ? codecs::StatusText(fSystem, *fCodecs, fPhase) : "Looking…";
}

bool VideoCodecs::canInstall() const
{
    if (!fCodecs || fPhase != codecs::Phase::Idle || access(kPkexec, X_OK))
        return false;
    const auto installer = codecs::InstallerFor(fSystem, *fCodecs);
    return installer && !access(installer->command.front().c_str(), X_OK);
}

// ---------------------------------------------------------------- pages

void VideoCodecs::apply(WebKitWebView* view)
{
    auto* manager = webkit_web_view_get_user_content_manager(view);
    if (!manager)
        return;
    const bool on = fCodecs && codecs::Missing(*fCodecs) && fBrowser.profile().videoHelp;
    std::string script;
    WorldScript entry { codecs::kWorldName, codecs::kHandlerName, "", codecs::kStopScript, true, &pageMessage };
    // Another state: the script with the old one goes first.
    if (GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(manager), kGeneration)) != fGeneration) {
        SetWorldScript(view, entry, false);
        g_object_set_data(G_OBJECT(manager), kGeneration, GUINT_TO_POINTER(fGeneration));
    }
    if (on) {
        const bool possible = fPhase != codecs::Phase::Idle || canInstall();
        script = codecs::PageScript(possible ? fSystem : codecs::System::Other, *fCodecs, fPhase);
        entry.script = script.c_str();
    }
    SetWorldScript(view, entry, on);
}

void VideoCodecs::pageMessage(WebKitUserContentManager*, const std::string& text)
{
    auto& self = Browser::shared().videoCodecs();
    const auto action = codecs::ParseMessage(text);
    if (action == codecs::Action::Install)
        self.install();
    else if (action == codecs::Action::Help)
        self.openHelp();
}

void VideoCodecs::openHelp()
{
    // In the window in use, whichever kind it is.
    if (auto* window = fBrowser.focusedWindow())
        fBrowser.openTab(*window, codecs::HelpPage(fSystem), true);
}

// ---------------------------------------------------------------- the bar

void VideoCodecs::showNotice()
{
    // Safe Mode has its own message in the same bar.
    if (fAsked || !fCodecs || fCodecs->h264 || fPhase != codecs::Phase::Idle || fBrowser.quitting() || fBrowser.safeMode()
        || fBrowser.profile().h264NoticeOff)
        return;
    auto* delegate = fBrowser.noticeWindow();
    if (!delegate)
        return; // the next normal window
    fAsked = true;
    std::vector<WindowDelegate::NoticeAction> actions;
    if (canInstall())
        actions.push_back({ "Install Codecs…", [] { Browser::shared().videoCodecs().install(); } });
    actions.push_back({ "How to Fix This", [] { Browser::shared().videoCodecs().openHelp(); } });
    actions.push_back({ "Don't Show Again", [] {
        Browser::shared().profile().h264NoticeOff = true;
        Browser::shared().saveSoon();
    } });
    delegate->actionNotice("Videos on many sites need H.264, which this computer cannot play yet.", std::move(actions));
}

void VideoCodecs::install()
{
    if (!canInstall())
        return;
    const auto installer = codecs::InstallerFor(fSystem, *fCodecs);
    // The system's password dialog names the command.
    std::vector<const char*> arguments { kPkexec };
    for (const auto& argument : installer->command)
        arguments.push_back(argument.c_str());
    arguments.push_back(nullptr);
    g_autoptr(GError) error = nullptr;
    auto* process = g_subprocess_newv(arguments.data(), G_SUBPROCESS_FLAGS_STDOUT_SILENCE, &error);
    if (!process) {
        g_warning("Summit: installing video codecs: %s", log::Plain(error->message));
        installed(-1);
        return;
    }
    setPhase(codecs::Phase::Installing);
    if (auto* delegate = fBrowser.noticeWindow())
        delegate->actionNotice("Installing video codecs…", {});
    g_subprocess_wait_async(process, nullptr, [](GObject* source, GAsyncResult* result, gpointer) {
        auto* process = G_SUBPROCESS(source);
        g_subprocess_wait_finish(process, result, nullptr);
        const int status = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : -1;
        g_object_unref(process);
        Browser::shared().videoCodecs().installed(status);
    }, nullptr);
}

void VideoCodecs::installed(int status)
{
    if (fBrowser.quitting())
        return;
    const auto before = *fCodecs;
    const auto terminal = codecs::InstallerFor(fSystem, before)->terminal;
    setPhase(codecs::Phase::Idle);
    if (auto* delegate = fBrowser.noticeWindow())
        delegate->dismissNotice("Installing video codecs…");
    // pkexec's 126: the password dialog was closed. Everything is as before.
    if (status == 126) {
        fAsked = false;
        showNotice();
        return;
    }
    // Whether the decoders are there now, whatever the exit status says.
    check([this, before, status, terminal] {
        const auto wanted = codecs::InstallerFor(fSystem, before)->adds;
        const auto now = *fCodecs;
        const bool there = (!wanted.h264 || now.h264) && (!wanted.hevc || now.hevc) && (!wanted.mpeg4 || now.mpeg4);
        g_message("Summit: installing video codecs: %s (%d)", there ? "done" : "failed", status);
        auto* delegate = fBrowser.noticeWindow();
        if (there) {
            // Web processes that run took their decoders from the environment
            // this process set when it started (ConfigureVideoForDisplay).
            fCodecs = before;
            setPhase(codecs::Phase::Restart);
            if (delegate)
                delegate->actionNotice("Video codecs are installed. Quit Summit and open it again to play the videos.", {});
        } else if (delegate)
            delegate->actionNotice("Video codecs were not installed. To install them in a terminal: " + terminal,
                { { "How to Fix This", [] { Browser::shared().videoCodecs().openHelp(); } } });
    });
}

} // namespace summit::desktop
