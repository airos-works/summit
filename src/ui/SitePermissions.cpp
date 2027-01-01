#include "SitePermissions.h"
#include "AppNetwork.h"
#include "PageWatcher.h"
#include "BrowserWindow.h"
#include "core/Address.h"
#include "core/ExtensionShortcut.h"
#include "core/Profile.h"
#include "core/Protocol.h"
#include "FaviconCache.h"
#include "Location.h"
#include "Messages.h"
#include "Profiles.h"
#include "PromptGuard.h"
#include <WebKit/WebKitContext.h>
#include <Alert.h>
#include <AppFileInfo.h>
#include <Application.h>
#include <Bitmap.h>
#include <Button.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <File.h>
#include <IconUtils.h>
#include <Resources.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <TextView.h>
#include <ScrollView.h>
#include <StringView.h>
#include <Invoker.h>
#include <MessageRunner.h>
#include <Notification.h>
#include <Roster.h>
#include <Window.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dlfcn.h>

namespace summit {
namespace {
constexpr uint32 kPromptAnswered = 'sppa';
constexpr uint32 kLocationFound = 'splf';
constexpr uint32 kLocationRefresh = 'splr';
// notification_server's answer when a page's notification goes away (air/OS).
constexpr uint32 kNotificationGone = 'spng';
// notification_server's request code and signature (private Notifications.h).
constexpr uint32 kNotificationServerRequest = 'nssm';
constexpr const char* kNotificationServerSignature = "application/x-vnd.Haiku-notification_server";
// How long a position is reused, and how often watching pages get a new one.
constexpr bigtime_t kPositionLifetime = 60 * 1000000LL;
constexpr bigtime_t kRefreshInterval = 5 * 60 * 1000000LL;

// SUMMIT_PERMISSION_TRACE=1: requests, answers, notifications and clicks on stderr.
bool Tracing()
{
    static const bool enabled = [] {
        const char* value = std::getenv("SUMMIT_PERMISSION_TRACE");
        return value && !std::strcmp(value, "1");
    }();
    return enabled;
}

std::string HostOf(const std::string& origin)
{
    const size_t start = origin.find("://");
    return start == std::string::npos ? origin : origin.substr(start + 3);
}

const char* Question(const std::string& permission)
{
    return permission == "notifications" ? "wants to show you notifications."
        : permission == "geolocation" ? "wants to know your location."
        : permission == "camera" ? "wants to use your camera."
        : permission == "microphone" ? "wants to use your microphone."
        : permission == "camera-microphone" ? "wants to use your camera and microphone."
        : permission == "local-network" ? "wants to connect to devices on your local network."
        : permission == "loopback-network" ? "wants to connect to programs on this computer."
        : "wants a permission.";
}

// The camera or microphone icon for those questions (#128); nullptr keeps
// the alert's own icon. The alert takes the bitmap.
BBitmap* PromptIcon(const std::string& permission)
{
    const int32 identifier = permission == "microphone" ? 222
        : permission == "camera" || permission == "camera-microphone" ? 221 : 0;
    app_info info;
    if (!identifier || !be_app || be_app->GetAppInfo(&info) != B_OK) return nullptr;
    // A private reader: toolbar icons are loaded on window threads.
    BFile file(&info.ref, B_READ_ONLY);
    BResources resources(&file);
    size_t size = 0;
    const auto* data = static_cast<const uint8*>(resources.LoadResource('VICN', identifier, &size));
    if (!data || !size) return nullptr;
    auto icon = std::make_unique<BBitmap>(BRect(BPoint(0, 0), be_control_look->ComposeIconSize(32)), B_RGBA32);
    if (icon->InitCheck() != B_OK || BIconUtils::GetVectorIcon(data, size, icon.get()) != B_OK) return nullptr;
    return icon.release();
}

// air/OS draws a shared window whole, without the windows that cover it
// (the engine's HaikuDisplayCaptureSource uses BPrivate::read_window_bitmap()
// when libbe has it); elsewhere the screen under the window is shared.
static bool SharesCoveredWindows()
{
    static const bool shares = dlsym(RTLD_DEFAULT, "_ZN8BPrivate18read_window_bitmapEiP7BBitmaplPb") != nullptr;
    return shares;
}

// Permissions answered by choosing a device, for this browsing session only.
bool DeviceChooser(const std::string& permission)
{
    return permission == "serial" || permission == "usb" || permission == "hid" || permission == "bluetooth";
}

// getDisplayMedia(): which screen or window to share, asked every time, and
// whether the computer's sound goes with it when the page asked for sound.
// Answers the service with kPromptAnswered ("which" 2, "device_id" and
// "share_audio", or "which" 1).
class DevicePermissionPicker final : public BWindow {
public:
    DevicePermissionPicker(const BMessage& request, const std::string& question, BMessenger service)
        : BWindow(BRect(0, 0, 380, 260), std::strcmp(request.GetString("permission", ""), "bluetooth") == 0 ? "Connect Bluetooth device"
            : std::strcmp(request.GetString("permission", ""), "serial") == 0 ? "Connect serial port"
            : std::strcmp(request.GetString("permission", ""), "usb") == 0 ? "Connect USB device"
            : std::strcmp(request.GetString("permission", ""), "hid") == 0 ? "Connect HID device" : "Share your screen", B_FLOATING_WINDOW_LOOK, B_FLOATING_APP_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
        , fService(service)
        , fPermission(request.GetString("permission", ""))
        , fOrigin(request.GetString("origin", ""))
        , fIdentifier(request.GetUInt64("identifier", 0))
    {
        auto* text = new BStringView("question", question.c_str());
        auto* note = new BStringView("note", fPermission == "serial"
            ? "Choose again after closing or unplugging the port."
            : DeviceChooser(fPermission)
            ? "Access lasts for this browsing session."
            : SharesCoveredWindows()
                ? "The page sees everything in it while you share. A shared window's tab turns green."
                : "The page sees everything in it while you share. A window is shared with whatever covers it.");
        BFont small(be_plain_font);
        small.SetSize(small.Size() * 0.9f);
        note->SetFont(&small);
        fList = new BListView("choices", B_SINGLE_SELECTION_LIST);
        const char* id = nullptr;
        const char* label = nullptr;
        for (int32 index = 0; request.FindString("device_id", index, &id) == B_OK; ++index) {
            if (request.FindString("device_label", index, &label) != B_OK) label = id;
            fList->AddItem(new BStringItem(label));
            fIds.emplace_back(id);
        }
        fList->Select(0);
        fList->SetInvocationMessage(new BMessage(kShare));
        auto* scroll = new BScrollView("choices-scroll", fList, 0, false, true);
        // Item heights are not initialized until the list is attached. Use
        // the UI font here so the picker has room for readable rows at Show().
        font_height metrics;
        be_plain_font->GetHeight(&metrics);
        const float row = metrics.ascent + metrics.descent + metrics.leading + 8;
        scroll->SetExplicitMinSize(BSize(340, row * std::min<int32>(std::max<int32>(fList->CountItems(), 3), 10) + 4));
        auto* share = new BButton("share", DeviceChooser(fPermission) ? "Connect" : "Share", new BMessage(kShare));
        auto* cancel = new BButton("cancel", "Cancel", new BMessage(B_QUIT_REQUESTED));
        // The page asked for sound and the computer's can be recorded: what
        // plays (a video's sound) goes with the screen unless unchecked.
        if (fPermission == "screen" && request.GetBool("audio", false)) {
            fShareAudio = new BCheckBox("share-audio", "Share system audio", nullptr);
            fShareAudio->SetValue(B_CONTROL_ON);
        }
        BLayoutBuilder::Group<> layout(this, B_VERTICAL, B_USE_DEFAULT_SPACING);
        layout.SetInsets(B_USE_WINDOW_INSETS)
            .Add(text)
            .Add(scroll)
            .Add(note);
        if (fShareAudio) layout.Add(fShareAudio);
        layout.AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(cancel)
                .Add(share)
            .End();
        // No default button, and Share waits out the input delay (#433).
        fGuard.Add(share);
    }

    void Show() override
    {
        BWindow::Show();
        if (Lock()) {
            fGuard.Disarm(this, true);
            Unlock();
        }
    }

    void WindowActivated(bool active) override
    {
        BWindow::WindowActivated(active);
        fGuard.Disarm(this, active);
    }

    void MessageReceived(BMessage* message) override
    {
        if (fGuard.Handle(this, message)) return;
        if (message->what != kShare) {
            BWindow::MessageReceived(message);
            return;
        }
        if (!fGuard.Armed()) return;
        const int32 selected = fList->CurrentSelection();
        if (selected < 0 || selected >= int32(fIds.size())) return;
        Answer(2, fIds[selected]);
        Quit();
    }

    bool QuitRequested() override
    {
        // Closed or cancelled: not shared.
        Answer(1, {});
        return true;
    }

private:
    static constexpr uint32 kShare = 'sssh';

    void Answer(int32 which, const std::string& id)
    {
        if (fAnswered) return;
        fAnswered = true;
        BMessage answer(kPromptAnswered);
        answer.AddString("permission", fPermission.c_str());
        answer.AddString("origin", fOrigin.c_str());
        answer.AddUInt64("identifier", fIdentifier);
        answer.AddInt32("which", which);
        answer.AddString("device_id", id.c_str());
        answer.AddBool("share_audio", fShareAudio && fShareAudio->Value() == B_CONTROL_ON);
        fService.SendMessage(&answer);
    }

    BMessenger fService;
    std::string fPermission, fOrigin;
    uint64 fIdentifier;
    BListView* fList = nullptr;
    BCheckBox* fShareAudio = nullptr;
    std::vector<std::string> fIds;
    bool fAnswered = false;
    PromptGuard fGuard;
};

// How long an answer lasts by default (#344): the shortest for what lets a
// site see, hear or locate the user, as Brave and Firefox do; until removed
// for the rest.
int32 DefaultDuration(const std::string& permission)
{
    return permission == "camera" || permission == "microphone" || permission == "camera-microphone" || permission == "geolocation"
        ? SitePermissionService::kThisVisit : SitePermissionService::kAlways;
}

// The site a temporary answer belongs to: the top site for storage access
// ("top embedded"), the origin's site otherwise.
std::string VisitSite(const std::string& permission, const std::string& origin)
{
    if (permission == "storage-access") return origin.substr(0, origin.find(' '));
    return CrossSiteCookieSite(origin);
}

class PromptIconView final : public BView {
public:
    explicit PromptIconView(BBitmap* icon)
        : BView("icon", B_WILL_DRAW), fIcon(icon)
    {
        SetExplicitSize(BSize(fIcon->Bounds().Width(), fIcon->Bounds().Height()));
    }
    void AttachedToWindow() override { SetViewUIColor(B_PANEL_BACKGROUND_COLOR); }
    void Draw(BRect) override
    {
        SetDrawingMode(B_OP_ALPHA);
        DrawBitmap(fIcon.get(), BPoint(0, 0));
    }

private:
    std::unique_ptr<BBitmap> fIcon;
};

// A site's question (#344): Block, Not Now or Allow, and for how long the
// answer lasts. Answers the service with kPromptAnswered ("which" 0 block,
// 1 not now, 2 allow, and "duration"). Floats over the browser rather than
// blocking it; Escape and closing answer Not Now.
class PermissionPrompt final : public BWindow {
public:
    PermissionPrompt(const std::string& text, BBitmap* icon, int32 duration, const char* longest, BMessage answer, BMessenger service)
        : BWindow(BRect(0, 0, 420, 160), "Summit", B_MODAL_WINDOW_LOOK, B_FLOATING_APP_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
        , fAnswer(std::move(answer))
        , fService(service)
    {
        auto* question = new BTextView("question");
        question->MakeEditable(false);
        question->MakeSelectable(false);
        question->SetWordWrap(true);
        question->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        question->SetText(text.c_str());
        BFont font(be_plain_font);
        question->SetExplicitMinSize(BSize(font.StringWidth("m") * 30, B_SIZE_UNSET));
        question->SetExplicitPreferredSize(BSize(font.StringWidth("m") * 34, B_SIZE_UNSET));
        fDurations = new BPopUpMenu("duration");
        const char* labels[] = {"This visit", "For 24 hours", "For a week", longest};
        for (int32 index = 0; index < 4; ++index) {
            BMessage* choice = new BMessage(kDurationChosen);
            choice->AddInt32("duration", index);
            auto* item = new BMenuItem(labels[index], choice);
            fDurations->AddItem(item);
            if (index == duration) item->SetMarked(true);
        }
        auto* remember = new BMenuField("remember", "Remember:", fDurations);
        auto* block = new BButton("block", "Block", new BMessage(kBlock));
        auto* notNow = new BButton("not-now", "Not now", new BMessage(B_QUIT_REQUESTED));
        auto* allow = new BButton("allow", "Allow", new BMessage(kAllow));
        BLayoutBuilder::Group<> layout(this, B_VERTICAL, B_USE_DEFAULT_SPACING);
        layout.SetInsets(B_USE_WINDOW_INSETS);
        auto top = layout.AddGroup(B_HORIZONTAL, B_USE_DEFAULT_SPACING);
        if (icon) top.Add(new PromptIconView(icon));
        top.Add(question).End();
        layout.AddGroup(B_HORIZONTAL)
                .Add(remember)
                .AddGlue()
            .End()
            .AddGroup(B_HORIZONTAL)
                .AddGlue()
                .Add(block)
                .Add(notNow)
                .Add(allow)
            .End();
        // Guarded (#433): no default button, and Block and Allow take no
        // answer in the first 700 ms or just after the prompt or its browser
        // window is activated.
        fGuard.Add(block);
        fGuard.Add(allow);
    }

    void Show() override
    {
        BWindow::Show();
        if (Lock()) {
            fGuard.Disarm(this, true);
            Unlock();
        }
    }

    void WindowActivated(bool active) override
    {
        BWindow::WindowActivated(active);
        fGuard.Disarm(this, active);
    }

    void MessageReceived(BMessage* message) override
    {
        if (fGuard.Handle(this, message)) return;
        switch (message->what) {
        case kBlock: if (fGuard.Armed()) { Answer(0); Quit(); } break;
        case kAllow: if (fGuard.Armed()) { Answer(2); Quit(); } break;
        case kDurationChosen: break;
        default: BWindow::MessageReceived(message); break;
        }
    }

    bool QuitRequested() override
    {
        Answer(1);
        return true;
    }

private:
    static constexpr uint32 kBlock = 'sppb', kAllow = 'sppw', kDurationChosen = 'sppd';

    void Answer(int32 which)
    {
        if (fAnswered) return;
        fAnswered = true;
        fAnswer.AddInt32("which", which);
        BMenuItem* marked = fDurations->FindMarked();
        fAnswer.AddInt32("duration", marked ? fDurations->IndexOf(marked) : SitePermissionService::kThisVisit);
        fService.SendMessage(&fAnswer);
    }

    BMessage fAnswer;
    BMessenger fService;
    BPopUpMenu* fDurations = nullptr;
    bool fAnswered = false;
    PromptGuard fGuard;
};

}

SitePermissionService::SitePermissionService(std::shared_ptr<BWebKitContext> context, bool privateBrowsing,
    std::filesystem::path favicons, DecisionSaver save)
    : BHandler(privateBrowsing ? "private site permissions" : "site permissions")
    , fContext(context)
    , fPrivate(privateBrowsing)
    , fFavicons(std::make_unique<FaviconCache>(std::move(favicons), false))
    , fSave(std::move(save))
{
}

SitePermissionService::~SitePermissionService() = default;

void SitePermissionService::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case B_WEBKIT_PERMISSION_REQUESTED: Ask(*message); break;
    case B_WEBKIT_PERMISSION_CANCELLED: Cancelled(*message); break;
    case kPromptAnswered: Answered(*message); break;
    case B_WEBKIT_NOTIFICATION_SHOW: ShowNotification(*message); break;
    case B_WEBKIT_NOTIFICATION_CLOSE:
        // Haiku can not take a notification back; it times out by itself.
        fNotifications.erase(message->GetUInt64("identifier", 0));
        break;
    case kNotificationGone: {
        // Dismissed, timed out, or clicked (which closes it too): the page's
        // or service worker's notificationclose, and getNotifications() no
        // longer lists it. A click reaches Summit as a start with arguments,
        // which can come after this answer: one the user closed waits a
        // moment, so a click is not taken for a notification already gone.
        if (message->GetBool("by_user", false) && !message->GetBool("summit:waited", false)) {
            BMessage later(*message);
            later.AddBool("summit:waited", true);
            BMessageRunner::StartSending(BMessenger(this), &later, 1500000, 1);
            break;
        }
        const uint64 identifier = message->GetUInt64("identifier", 0);
        if (fNotifications.erase(identifier))
            if (auto context = fContext.lock()) context->NotificationClosed(identifier);
        break;
    }
    case B_WEBKIT_GEOLOCATION_START: StartLocation(message->GetBool("high_accuracy", false)); break;
    case B_WEBKIT_GEOLOCATION_STOP: StopLocation(); break;
    case kLocationFound: LocationResult(*message); break;
    case kLocationRefresh:
        if (fWatching && !fLookingUp) {
            fLookingUp = true;
            LookUpLocation(BMessenger(this), kLocationFound);
        }
        break;
    default: BHandler::MessageReceived(message); break;
    }
}

SitePermissionService::PromptKey SitePermissionService::KeyForPrompt(const std::string& permission, const std::string& origin, uint64 identifier)
{
    return {permission, origin, permission == "screen" ? identifier : 0};
}

// Who asks: a site by its whole origin, an extension by its name, as its
// origin is a row of letters.
std::string SitePermissionService::Asker(const std::string& origin) const
{
    const auto name = fExtensionNames && IsExtensionPageURL(origin + "/") ? fExtensionNames(origin) : std::string();
    return name.empty() ? origin : "The extension “" + ExtensionDisplayText(name) + "”";
}

// The question goes to the front of the asking page's window, and does not
// stop the user from doing something else first: it floats, it is not modal.
void SitePermissionService::Ask(const BMessage& request)
{
    const uint64 identifier = request.GetUInt64("identifier", 0);
    const std::string permission = request.GetString("permission", "");
    const std::string origin = request.GetString("origin", "");
    auto context = fContext.lock();
    if (!context || !identifier) return;
    // No location in a Tor window: the lookup itself goes over the clear
    // network, and the answer tells the site where the user is.
    BMessenger asker;
    request.FindMessenger("view", &asker);
    if (permission.empty() || origin.empty() || (fTor && permission == "geolocation") || PageWatcher::Owns(asker)) {
        context->RespondToPermissionRequest(identifier, false);
        return;
    }
    if (Tracing())
        std::fprintf(stderr, "Summit permissions: %s asks for %s (request %llu)\n", LogAddress(origin, fPrivate).c_str(), permission.c_str(),
            static_cast<unsigned long long>(identifier));
    if (permission == "notifications" && fBlockNotifications && fBlockNotifications()) {
        context->RespondToPermissionRequest(identifier, false);
        return;
    }
    // Device requests may contain different filter/device sets. Never merge their
    // answers into an existing prompt for the same origin.
    const auto key = KeyForPrompt(permission, origin, identifier);
    if (DeviceChooser(permission) && fPrompts.count(key)) {
        context->RespondToMediaPermissionRequest(identifier, false, "");
        return;
    }
    auto& waiting = fPrompts[key];
    waiting.push_back(identifier);
    fRequests[identifier] = request;
    if (waiting.size() > 1) {
        // One question for all; it shows over whichever page is in front.
        if (const auto shown = fPromptWindows.find(key); shown != fPromptWindows.end())
            if (BMessenger view; request.FindMessenger("view", &view) == B_OK) {
                BMessage also(kPromptAlso);
                also.AddMessenger("view", view);
                shown->second.window.SendMessage(&also);
            }
        return;
    }
    if (permission == "screen" || DeviceChooser(permission)) {
        std::string question = Asker(origin) + (permission == "bluetooth" ? " wants to connect to a Bluetooth device."
            : permission == "serial" ? " wants to connect to a serial port."
            : permission == "usb" ? " wants to connect to a USB device."
            : permission == "hid" ? " wants to connect to a HID device."
            : " wants to see your screen.");
        if (fTor && permission == "screen")
            question += " What it sees can show who you are, which Tor otherwise hides.";
        auto* picker = new DevicePermissionPicker(request, question, BMessenger(this));
        picker->Lock();
        picker->Layout(true);
        picker->ResizeToPreferred();
        picker->Unlock();
        if (BMessenger view; request.FindMessenger("view", &view) == B_OK) AnchorPrompt(picker, view);
        auto& shown = fPromptWindows[key];
        shown.window = BMessenger(picker);
        shown.audio = permission == "screen" && request.GetBool("audio", false);
        const char* device = nullptr;
        for (int32 index = 0; request.FindString("device_id", index, &device) == B_OK; ++index)
            shown.devices.emplace_back(device);
        picker->Show();
        return;
    }
    // The whole origin, scheme and port too (#433): http://bank.example is
    // not https://bank.example.
    std::string text = Asker(origin) + " " + Question(permission);
    if (permission == "storage-access") {
        // A frame of another site (a sign-in or comments box) wants the
        // cookies it has on its own site (#141); as Safari asks.
        const std::string site = request.GetString("site", ""), embedded = request.GetString("embedded", "");
        text = "Allow " + embedded + " to use cookies and website data while you browse " + site + "?\n\n"
            "This lets " + embedded + " recognize you here, for example to keep you signed in, and to see "
            "your activity on " + site + ".";
    }
    const bool localCacheRecovery = permission == "local-network" && InsecurePage(origin);
    if (localCacheRecovery)
        text += "\n\nSummit could not verify the local network address of a cached file this page needs. "
            "Choose Allow to fetch a fresh copy from this site over unencrypted HTTP.";
    else if (permission == "local-network" || permission == "loopback-network")
        text += permission == "local-network"
            ? "\n\nAllow it for a site that works with your router, printer, media server or other devices at home. "
              "Pages also use such connections to find out what is on your network."
            : "\n\nAllow it for a site that works with an application on this computer. "
              "Pages also use such connections to find out which programs you run.";
    if (permission == "geolocation" && HasSystemLocationService())
        text += "\n\nSummit asks the system's location service where you are: the place set in its settings, or one "
            "found from the Wi-Fi networks nearby and your network address."
            + std::string(AppNetworkHasProxy() ? " The service does not use the proxy set in Summit." : "");
    else if (permission == "geolocation")
        text += "\n\nSummit asks BeaconDB (beacondb.net) where you are, from the Wi-Fi networks nearby and your "
            "network address.";
    if (fTor && permission == "geolocation")
        text += "\n\nThis is a Tor window: sharing your location tells the site where you are, which Tor otherwise hides.";
    else if (fTor && (permission.find("camera") != std::string::npos || permission.find("microphone") != std::string::npos))
        text += "\n\nThis is a Tor window: your camera and microphone can show the site who and where you are, "
            "which Tor otherwise hides.";
    if (fPrivate) text += fTor ? "\n\nIn a Tor window, the answer is forgotten when the Tor windows close."
        : "\n\nIn a private window, the answer is forgotten when the window closes.";
    BMessage answer(kPromptAnswered);
    answer.AddString("permission", permission.c_str());
    answer.AddString("origin", origin.c_str());
    answer.AddUInt64("identifier", identifier);
    auto* prompt = new PermissionPrompt(text, PromptIcon(permission), localCacheRecovery ? kThisVisit : DefaultDuration(permission),
        fTor ? "Until Tor windows close" : fPrivate ? "Until private windows close" : "Always", answer, BMessenger(this));
    prompt->Lock();
    prompt->Layout(true);
    prompt->ResizeToPreferred();
    prompt->Unlock();
    if (BMessenger view; request.FindMessenger("view", &view) == B_OK) AnchorPrompt(prompt, view);
    fPromptWindows[key].window = BMessenger(prompt);
    prompt->Show();
}

bool SitePermissionService::AnswerOpenPrompt(int32 which, int32 deviceIndex, bool shareAudio, int32 duration)
{
    if (fPrompts.empty()) return false;
    const auto& [permission, origin, screenRequest] = fPrompts.begin()->first;
    BMessage answer(kPromptAnswered);
    answer.AddString("permission", permission.c_str());
    answer.AddString("origin", origin.c_str());
    answer.AddUInt64("identifier", fPrompts.begin()->second.front());
    answer.AddInt32("which", which);
    if (duration >= kThisVisit && duration <= kAlways) answer.AddInt32("duration", duration);
    if ((permission == "screen" || DeviceChooser(permission)) && which == 2) {
        const auto shown = fPromptWindows.find(fPrompts.begin()->first);
        if (shown == fPromptWindows.end() || shown->second.devices.empty()) return false;
        const auto& devices = shown->second.devices;
        answer.AddString("device_id", devices[std::clamp<int32>(deviceIndex, 0, int32(devices.size()) - 1)].c_str());
        answer.AddBool("share_audio", shown->second.audio && shareAudio);
    }
    Answered(answer);
    return true;
}

void SitePermissionService::Answered(const BMessage& message)
{
    const std::string permission = message.GetString("permission", ""), origin = message.GetString("origin", "");
    const int32 which = message.GetInt32("which", 1);
    const uint64 identifier = message.GetUInt64("identifier", 0);
    const auto key = KeyForPrompt(permission, origin, identifier);
    auto found = fPrompts.find(key);
    if (found == fPrompts.end()) return;
    if (std::find(found->second.begin(), found->second.end(), identifier) == found->second.end()) return;
    const auto identifiers = std::move(found->second);
    fPrompts.erase(found);
    for (const uint64 identifier : identifiers) fRequests.erase(identifier);
    // Answered from elsewhere (AnswerOpenPrompt) while its window is open;
    // a window that answered is closing already.
    if (auto shown = fPromptWindows.find(key); shown != fPromptWindows.end()) {
        shown->second.window.SendMessage(B_QUIT_REQUESTED);
        fPromptWindows.erase(shown);
    }
    const bool allowed = which == 2;
    if (Tracing())
        std::fprintf(stderr, "Summit permissions: %s %s for %s\n", which == 2 ? "allowed" : which == 0 ? "blocked" : "not now",
            permission.c_str(), LogAddress(origin, fPrivate).c_str());
    // "Not Now" answers this request only; Block and Allow are remembered,
    // a camera-and-microphone answer as both. A shared screen is asked for
    // every time.
    std::vector<std::string> saved;
    if (permission == "camera-microphone") saved = {"camera", "microphone"};
    else if (permission != "screen" && !DeviceChooser(permission)) saved = {permission};
    // For how long (#344): "this visit" and, in private and Tor windows,
    // every answer stay with this service's context; a normal window's
    // timed or lasting answers are saved.
    const int32 duration = std::clamp<int32>(message.GetInt32("duration", DefaultDuration(permission)), kThisVisit, kAlways);
    const int64 now = std::time(nullptr);
    const int64 until = duration == kDay ? now + 24 * 3600 : duration == kWeek ? now + 7 * 24 * 3600 : 0;
    const bool temporary = duration != kAlways;
    if (which != 1 && !fPrivate && duration != kThisVisit) {
        for (const auto& name : saved) fSave(name, origin, allowed, until);
    }
    const std::string device = message.GetString("device_id", "");
    if (auto context = fContext.lock()) {
        if (which != 1 && (fPrivate || duration == kThisVisit)) {
            for (const auto& name : saved) {
                context->SetSitePermission(name.c_str(), origin.c_str(), allowed ? 1 : 0);
                if (temporary) fTemporary[{name, origin}] = {VisitSite(name, origin), until, system_time()};
                else fTemporary.erase({name, origin});
            }
        } else if (which != 1) {
            for (const auto& name : saved) fTemporary.erase({name, origin});
        }
        for (const uint64 identifier : identifiers) {
            if (permission == "screen")
                context->RespondToMediaPermissionRequest(identifier, allowed && !device.empty(), device.c_str(),
                    message.GetBool("share_audio", false));
            else if (DeviceChooser(permission))
                context->RespondToMediaPermissionRequest(identifier, allowed && !device.empty(), device.c_str());
            else
                context->RespondToPermissionRequest(identifier, allowed);
        }
    }
}

void SitePermissionService::EndVisits(const std::set<std::string>& openSites, int64 now)
{
    auto context = fContext.lock();
    for (auto entry = fTemporary.begin(); entry != fTemporary.end();) {
        const auto& [key, visit] = *entry;
        const bool over = visit.until > 0 ? now >= visit.until
            : !openSites.count(visit.site) && system_time() - visit.given > 10 * 1000000LL;
        if (!over) {
            ++entry;
            continue;
        }
        if (Tracing())
            std::fprintf(stderr, "Summit permissions: %s for %s ended\n", key.first.c_str(), LogAddress(key.second, fPrivate).c_str());
        if (context) context->SetSitePermission(key.first.c_str(), key.second.c_str(), fSaved ? fSaved(key.first, key.second) : -1);
        entry = fTemporary.erase(entry);
    }
}

int64 SitePermissionService::NextVisitEnd(const std::set<std::string>& openSites, int64 now) const
{
    int64 next = 0;
    for (const auto& [key, visit] : fTemporary) {
        int64 end = 0;
        if (visit.until > 0) end = visit.until;
        else if (!openSites.count(visit.site))
            end = now + std::max<int64>(0, (visit.given + 10 * 1000000LL - system_time() + 999999) / 1000000);
        if (end && (!next || end < next)) next = end;
    }
    return next;
}

void SitePermissionService::PageLeft(const BMessenger* page)
{
    std::vector<BMessage> again;
    for (auto prompt = fPrompts.begin(); prompt != fPrompts.end();) {
        std::vector<uint64> kept, ended;
        for (const uint64 identifier : prompt->second) {
            BMessenger view;
            const auto request = fRequests.find(identifier);
            const bool known = request != fRequests.end() && request->second.FindMessenger("view", &view) == B_OK;
            BLooper* looper = nullptr;
            const bool left = known && (page ? view == *page : view.IsTargetLocal() && !view.Target(&looper));
            (left ? ended : kept).push_back(identifier);
        }
        if (ended.empty()) { ++prompt; continue; }
        // The question goes, and comes again for the others that wait for it.
        for (const uint64 identifier : kept) again.push_back(fRequests[identifier]);
        for (const uint64 identifier : prompt->second) fRequests.erase(identifier);
        const auto key = prompt->first;
        prompt = fPrompts.erase(prompt);
        if (const auto shown = fPromptWindows.find(key); shown != fPromptWindows.end()) {
            shown->second.window.SendMessage(B_QUIT_REQUESTED);
            fPromptWindows.erase(shown);
        }
        const auto& permission = std::get<0>(key);
        if (Tracing())
            std::fprintf(stderr, "Summit permissions: the page that asked for %s is gone\n", permission.c_str());
        if (auto context = fContext.lock())
            for (const uint64 identifier : ended) {
                if (permission == "screen" || DeviceChooser(permission))
                    context->RespondToMediaPermissionRequest(identifier, false, "");
                else
                    context->RespondToPermissionRequest(identifier, false);
            }
    }
    for (const auto& request : again) Ask(request);
}

void SitePermissionService::PageMoved(const BMessenger& from, const BMessenger& to)
{
    for (auto& [identifier, request] : fRequests)
        if (BMessenger view; request.FindMessenger("view", &view) == B_OK && view == from) request.ReplaceMessenger("view", to);
    BMessage moved(kPromptMoved);
    moved.AddMessenger("view", from);
    moved.AddMessenger("to", to);
    for (const auto& [key, prompt] : fPromptWindows) prompt.window.SendMessage(&moved);
}

void SitePermissionService::Cancelled(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    for (auto found = fPrompts.begin(); found != fPrompts.end(); ++found) {
        auto& identifiers = found->second;
        auto request = std::find(identifiers.begin(), identifiers.end(), identifier);
        if (request == identifiers.end()) continue;
        identifiers.erase(request);
        fRequests.erase(identifier);
        if (!identifiers.empty()) return;
        if (auto shown = fPromptWindows.find(found->first); shown != fPromptWindows.end()) {
            shown->second.window.SendMessage(B_QUIT_REQUESTED);
            fPromptWindows.erase(shown);
        }
        fPrompts.erase(found);
        return;
    }
}

void SitePermissionService::ShowNotification(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    const std::string origin = message.GetString("origin", ""), tag = message.GetString("tag", "");
    // The page's text, filtered and short (#440); the site that sent it
    // in the title, a slot of its own the page cannot push out of sight.
    const std::string title = DisplayText(message.GetString("title", ""), 100);
    const std::string body = DisplayText(message.GetString("body", ""), 300);
    if (!identifier) return;
    BMessenger view;
    message.FindMessenger("view", &view);
    if (PageWatcher::Owns(view)) return;
    // Nothing of a page whose space is locked (#1377).
    const bool locked = InLockedSpace(view);
    BNotification notification(B_INFORMATION_NOTIFICATION);
    notification.SetGroup("Summit");
    notification.SetTitle(locked ? "Locked space" : HostOf(origin).c_str());
    notification.SetContent((locked ? std::string("A page there has a message for you.") : title.empty() ? body : body.empty() ? title : title + "\n" + body).c_str());
    // A notification with the tag of an earlier one replaces it.
    notification.SetMessageID((tag.empty() ? "summit:" + std::to_string(identifier) : "summit:" + origin + "#" + tag).c_str());
    if (auto icon = locked ? nullptr : fFavicons->Icon(origin + "/")) notification.SetIcon(icon.get());
    // A click starts this executable with the identifier; as Summit is
    // running, the system hands the arguments to it (ArgvReceived).
    app_info info;
    if (be_app->GetAppInfo(&info) == B_OK) {
        notification.SetOnClickFile(&info.ref);
        notification.AddOnClickArg(kNotificationClickArgument);
        notification.AddOnClickArg(fPrivate ? "private" : "normal");
        notification.AddOnClickArg(std::to_string(identifier).c_str());
        // Browser profiles (#157): the click starts a Summit, which hands
        // it to the Summit of this profile.
        notification.AddOnClickArg("--profile");
        notification.AddOnClickArg(ProfileDirectory(CurrentProfileID()).c_str());
    }
    fNotifications[identifier] = {view};
    if (Tracing())
        std::fprintf(stderr, "Summit permissions: notification %llu shown for %s (%s)\n",
            static_cast<unsigned long long>(identifier), LogAddress(origin, fPrivate).c_str(), fPrivate ? "private" : "normal");
    if (fNotifications.size() > 200) fNotifications.erase(fNotifications.begin());
    // As BNotification::Send() builds it, asking air/OS's notification_server
    // to say when the notification goes away (docs/airos/NOTIFICATIONS.md);
    // stock Haiku's ignores the fields. The click still starts Summit with
    // the arguments above.
    BMessage request(kNotificationServerRequest);
    if (notification.Archive(&request) == B_OK && Looper()) {
        request.AddMessenger("_reply:target", BMessenger(this));
        BMessage gone(kNotificationGone);
        gone.AddUInt64("identifier", identifier);
        request.AddMessage("_reply:closed", &gone);
        BMessenger(kNotificationServerSignature).SendMessage(&request);
    } else
        notification.Send();
}

void SitePermissionService::NotificationClicked(uint64 identifier)
{
    auto found = fNotifications.find(identifier);
    if (Tracing())
        std::fprintf(stderr, "Summit permissions: notification %llu clicked (%s)\n",
            static_cast<unsigned long long>(identifier), found == fNotifications.end() ? "unknown" : "known");
    if (found == fNotifications.end()) return;
    // The page's tab comes forward, then the page hears the click (its
    // handler usually focuses itself or navigates).
    if (found->second.view.IsValid()) {
        BMessage show(kShowTabOfView);
        show.AddMessenger("view", found->second.view);
        BLooper* looper = nullptr;
        found->second.view.Target(&looper);
        if (looper) BMessenger(looper).SendMessage(&show);
    }
    if (auto context = fContext.lock()) context->NotificationClicked(identifier);
}

void SitePermissionService::StartLocation(bool)
{
    fWatching = true;
    auto context = fContext.lock();
    if (fTor) {
        if (context) context->GeolocationUnavailable("Location is not available in Tor windows.");
        return;
    }
    if (fLast && system_time() - fLast->at < kPositionLifetime && context)
        context->SetGeolocationPosition(fLast->latitude, fLast->longitude, fLast->accuracy, fLast->timestamp);
    else if (!fLookingUp) {
        fLookingUp = true;
        LookUpLocation(BMessenger(this), kLocationFound);
    }
    if (!fRefresh) {
        BMessage refresh(kLocationRefresh);
        fRefresh = std::make_unique<BMessageRunner>(BMessenger(this), &refresh, kRefreshInterval);
    }
}

void SitePermissionService::StopLocation()
{
    fWatching = false;
    fRefresh.reset();
}

void SitePermissionService::LocationResult(const BMessage& message)
{
    fLookingUp = false;
    auto context = fContext.lock();
    if (!context) return;
    const char* error = nullptr;
    if (message.FindString("error", &error) == B_OK) {
        std::fprintf(stderr, "Summit location: %s\n", error);
        if (fWatching) context->GeolocationUnavailable(error);
        return;
    }
    Position position;
    position.latitude = message.GetDouble("latitude", 0);
    position.longitude = message.GetDouble("longitude", 0);
    position.accuracy = message.GetDouble("accuracy", 25000);
    position.timestamp = message.GetDouble("timestamp", 0);
    position.at = system_time();
    fLast = position;
    if (fWatching) context->SetGeolocationPosition(position.latitude, position.longitude, position.accuracy, position.timestamp);
}
}
