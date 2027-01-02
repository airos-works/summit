#if SUMMIT_MODERN_WEBKIT
#include "PageWatcher.h"
#include "AppNetwork.h"
#include "Containers.h"
#include "SharedProfile.h"
#include "core/EnergySaver.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"
#include "core/UserAgent.h"
#include <Application.h>
#include <Notification.h>
#include <Roster.h>
#include <Window.h>
#include <WebKit/WebKitContext.h>
#include <WebKit/WebKitEmbedding.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <ctime>
#include <mutex>

namespace summit {
namespace {
constexpr uint32 kLook = 'pwlk', kSettled = 'pwst', kLate = 'pwlt';
constexpr uint64 kAnswer = 0x70777463'00000001ULL;
// Scripts that fill the page after its load; a page that never ends loading.
constexpr bigtime_t kSettleTime = 3000000, kLongestLoad = 60000000;
// No dialogs: nobody is there to answer. They exist once the page's own
// scripts run.
constexpr const char* kSilent = "for (const [name, answer] of [['alert'], ['confirm', false], ['prompt', null], ['print']])"
    " try { window[name] = () => answer; } catch { }";

std::mutex gLock;
BMessenger gView;
}

PageWatcher::PageWatcher(std::shared_ptr<SharedProfile> profile, std::function<std::shared_ptr<BWebKitContext>(uint32)> context,
    std::function<bool()> mayLoad, std::function<void()> siteChanged)
    : BHandler("page watcher")
    , fProfile(std::move(profile))
    , fContext(std::move(context))
    , fMayLoad(std::move(mayLoad))
    , fSiteChanged(std::move(siteChanged))
    , fWatches(fProfile->SinceLastVisit())
{
}

PageWatcher::~PageWatcher()
{
    Close();
    if (fWatch) fWatches.Interrupted(*fWatch);
}

bool PageWatcher::Owns(const BMessenger& view)
{
    std::lock_guard lock(gLock);
    return gView.IsValid() && gView == view;
}

std::string PageWatcher::Name(const pagewatch::Watch& watch)
{
    // The tracked page's file name.
    return sincelastvisit::WatchFile("", watch.key).stem().string();
}

std::string PageWatcher::Site() const { return fWatch ? RegistrableDomain(sincelastvisit::KeyHost(fWatch->key)) : std::string(); }

void PageWatcher::Wake(uint32 what, bigtime_t delay)
{
    BMessage message(what);
    message.AddInt32("turn", fTurn);
    (what == kLook ? fDue : what == kLate ? fDeadline : fTimer) = std::make_unique<BMessageRunner>(BMessenger(this), &message, delay, 1);
}

void PageWatcher::Schedule()
{
    if (fWatch) return;
    const int64 next = fWatches.NextDue();
    if (!next) { fDue.reset(); return; }
    // At most an hour: the clock can be set, and what holds a check up ends.
    Wake(kLook, bigtime_t(std::clamp<int64>(next - std::time(nullptr), 20, 3600)) * 1000000);
}

void PageWatcher::Look()
{
    fDue.reset();
    if (fWatch) return;
    const auto preferences = fProfile->Read([](const Profile& profile) { return profile.sinceLastVisit; });
    // Without a network nothing is a failure.
    if (fMayLoad() && !NetworkIdentity().empty())
        fWatch = fWatches.Take(std::time(nullptr), { preferences, false, energy::SavingNow(), [&](uint32 container) { return bool(fContext(container)); } });
    if (!fWatch) {
        // Something is in the way, or nothing is due.
        const int64 next = fWatches.NextDue();
        if (next) Wake(kLook, bigtime_t(std::clamp<int64>(next - std::time(nullptr), 300, 3600)) * 1000000);
        return;
    }
    const auto context = fContext(fWatch->container);
    if (!context) { Broken(); return; }
    fWindow = new BWindow(BRect(0, 0, 1279, 899), "Watched page", B_TITLED_WINDOW, B_ASYNCHRONOUS_CONTROLS | B_AVOID_FOCUS);
    fView = new BWebKitView(fWindow->Bounds(), "watched-page", BMessenger(this), B_FOLLOW_ALL, context);
    if (fView->InitCheck() != B_OK) {
        delete fView;
        fView = nullptr;
        Broken();
        return;
    }
    fWindow->AddChild(fView);
    fView->Hide();
    fViewMessenger = BMessenger(fView);
    {
        std::lock_guard lock(gLock);
        gView = fViewMessenger;
    }
    Containers::Shared().NoteView(fViewMessenger, fWatch->container);
    // The watch is of the page as its container shows it: no rule moves it.
    Containers::Shared().MarkRouted(fViewMessenger);
    fView->SetAudioMuted(true);
#ifdef B_WEBKIT_HAS_CAPTURE_CONTROL
    fView->SetCaptureMuted(BWebKitView::CAPTURE_CAMERA | BWebKitView::CAPTURE_MICROPHONE | BWebKitView::CAPTURE_SCREEN, true);
#endif
    fView->AddUserScript(kSilent, true, true);
    BMessage settings;
    settings.AddBool("httpsFirst", fProfile->Read([](const Profile& profile) { return profile.httpsFirst; }));
    fView->SetPageSettings(settings);
    fView->SetCustomUserAgent(fProfile->Read([](const Profile& profile) { return FindUserAgentPreset(profile.userAgent).agent; }));
    fGeneration = 0;
    fStatus = 0;
    fLoading = fSettling = false;
    ++fTurn;
    fWindow->Run();
    fView->LoadURL(fWatch->Address().c_str());
    Wake(kLate, kLongestLoad);
    fSiteChanged();
}

void PageWatcher::State(const BMessage& message)
{
    bool flag = false;
    for (const char* name : { "capturingCamera", "capturingMicrophone", "capturingScreen" })
        if (message.FindBool(name, &flag) == B_OK && flag)
            fView->StopCapture(BWebKitView::CAPTURE_CAMERA | BWebKitView::CAPTURE_MICROPHONE | BWebKitView::CAPTURE_SCREEN);
    if (uint64 generation = 0; message.FindUInt64("loadGeneration", &generation) == B_OK && generation != fGeneration) {
        fGeneration = generation;
        fSettling = false;
        fTimer.reset();
    }
    message.FindInt32("httpStatus", &fStatus);
    if (message.FindBool("loadError", &flag) == B_OK && flag && message.GetBool("loadErrorProvisional", false)) {
        // Not the page's fault when the network went.
        if (NetworkIdentity().empty()) Broken();
        else Done({});
        return;
    }
    if (message.FindBool("loading", &fLoading) != B_OK || !fGeneration) return;
    if (fLoading) {
        fSettling = false;
        fTimer.reset();
    } else if (!fSettling) {
        fSettling = true;
        Wake(kSettled, kSettleTime);
    }
}

void PageWatcher::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kLook:
        Look();
        return;
    case kSettled:
    case kLate:
        if (!fView || message->GetInt32("turn", 0) != fTurn) return;
        // Also of a page that goes on loading, when there is one.
        if (message->what == kLate && (fSettling || !fGeneration)) { Done({}); return; }
        fSettling = true;
        fView->EvaluateJavaScriptIsolated(pagewatch::WatchScript(fWatch->condition).c_str(), BMessenger(this), kAnswer, fGeneration);
        if (message->what == kLate) Wake(kLate, 10000000);
        return;
    }
    BMessenger view;
    if (message->what == B_WEBKIT_NEW_PAGE_REQUESTED) {
        BWebKitView::DeclineNewPage(message->GetUInt64("identifier", 0));
        return;
    }
    if (message->FindMessenger("view", &view) != B_OK || !fView || view != fViewMessenger) {
        if (!fView || message->what != B_WEBKIT_JAVASCRIPT_RESULT) BHandler::MessageReceived(message);
        return;
    }
    switch (message->what) {
    case B_WEBKIT_STATE_CHANGED: State(*message); break;
    case B_WEBKIT_NAVIGATION_BLOCKED:
        if (!message->GetBool("frame", false)) Done({});
        break;
    case B_WEBKIT_PROCESS_EXITED: Done({}); break;
    case B_WEBKIT_JAVASCRIPT_RESULT:
        // Another page since: that one is read when it is there.
        if (message->GetUInt64("identifier", 0) == kAnswer && message->GetUInt64("generation", 0) == fGeneration)
            Done({ !message->HasString("error"), fStatus, message->GetString("result", "") });
        break;
    }
}

void PageWatcher::Done(const pagewatch::Answer& answer)
{
    const auto watch = *std::exchange(fWatch, std::nullopt);
    Close();
    if (const auto news = fWatches.Finish(watch, answer, std::time(nullptr))) Tell(*news);
    Schedule();
    fSiteChanged();
}

void PageWatcher::Broken()
{
    Close();
    if (const auto watch = std::exchange(fWatch, std::nullopt)) {
        fWatches.Interrupted(*watch);
        Wake(kLook, 300000000);
        fSiteChanged();
    }
}

void PageWatcher::Close()
{
    fTimer.reset();
    fDeadline.reset();
    ++fTurn;
    fView = nullptr;
    if (fWindow && fWindow->Lock()) std::exchange(fWindow, nullptr)->Quit();
    if (!fViewMessenger.IsValid() && !fWatch) return;
    Containers::Shared().ForgetRouted(fViewMessenger);
    Containers::Shared().NoteView(fViewMessenger, 0);
    fViewMessenger = BMessenger();
}

void PageWatcher::Tell(const pagewatch::News& news)
{
    const auto notice = fProfile->Read([&](const Profile& profile) { return pagewatch::Notice(profile, news); });
    const auto name = Name(news.watch);
    BNotification notification(B_INFORMATION_NOTIFICATION);
    notification.SetGroup("Summit");
    notification.SetTitle(notice.title.c_str());
    notification.SetContent(notice.body.c_str());
    notification.SetMessageID(("summit:watched:" + name).c_str());
    app_info info;
    if (be_app->GetAppInfo(&info) == B_OK) {
        notification.SetOnClickFile(&info.ref);
        for (const auto& argument : { std::string(kClickArgument), name, std::string("--profile"), fProfile->Path().parent_path().string() })
            notification.AddOnClickArg(argument.c_str());
    }
    notification.Send();
}
}
#endif
