#include "BrowserWindow.h"
#include "core/Wording.h"
#include "FontSize.h"
#include "CloseQuestionWindow.h"
#include "LossAlert.h"
#include "MemorySaverService.h"
#include "LinkRouter.h"
#include "core/PageAddress.h"
#include "core/SiteDefaults.h"
#include "core/RequestOtr.h"
#include "AppNetwork.h"
// Summit carries its own Mobile Kit (version 3), ahead of the system's.
#include "compat/MobileKit.h"

#if SUMMIT_MODERN_WEBKIT
#include "ExtensionShortcuts.h"
#include "FirstRunWindow.h"
#include "core/Protocol.h"
#include "core/TestingSwitches.h"
#include "core/TabSelection.h"
#endif
#include "ProtocolHandlers.h"
#include "ExtensionTiming.h"
#include "StallTrace.h"
#include "NavigationTrace.h"
#include "Chrome.h"
#include "Containers.h"
#include "FaviconCache.h"
#include "AddressSuggestions.h"
#include "LiveFoldersView.h"
#include "SiteSearchChip.h"
#include "TabCards.h"
#if SUMMIT_MODERN_WEBKIT
#include "ExtensionController.h"
#endif
#include "DirectWindowRescue.h"
#include "Messages.h"
#include "TorService.h"
#include "SecretVault.h"
#include "SharedProfile.h"
#include "LinkPrivacyService.h"
#include "BookmarkEditor.h"
#include "BookmarkImport.h"
#include "FileWork.h"
#include "BrowserImportWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "DevToolsWindow.h"
#include "PageSourceWindow.h"
#include "DownloadList.h"
#include "DownloadPlaces.h"
#include "DownloadsPanel.h"
#include "core/ExtensionBrowserData.h"
#include "core/ExtensionPrivacy.h"
#include "core/ExtensionStoreDownload.h"
#include "FrameHistory.h"
#include "CompositedDesktop.h"
#include "McpService.h"
#include "RemoteControlIcon.h"
#include "ExtensionNamespaces.h"
#include "UpdateChecker.h"
#include "core/StoreOffer.h"
#include <WebKit/WebKitInspector.h>
#endif
#include "core/Address.h"
#include "core/PasswordHealth.h"
#include "core/PrivacyStats.h"
#include "PrivacyStatsService.h"
#include "SafeBrowsingService.h"
#include <Node.h>
#include "core/UserAgent.h"
#include "core/BuildTarget.h"
#include "core/BookmarkIO.h"
#include "core/InternalPages.h"
#include "core/FeedPages.h"
#include "TilePages.h"
#include "core/PrivacyStats.h"
#include "core/Tor.h"
#include "core/Suggest.h"
#include "core/Zoom.h"
#include "core/ExtensionManagement.h"
#include "core/PageLanguage.h"
#include <Alert.h>
#include <Input.h>
#include <Bitmap.h>
#include <Clipboard.h>
#include <ControlLook.h>
#include <Screen.h>
#include <Application.h>
#include <atomic>
#include <CardLayout.h>
#include <Entry.h>
#include <FilePanel.h>
#include <FindDirectory.h>
#include <GroupView.h>
#include <Invoker.h>
#include <LayoutBuilder.h>
#include "PageTweaksPanel.h"
#include <MenuBar.h>
#include <MenuItem.h>
#include <MessageRunner.h>
#include <MessageFilter.h>
#include <NodeInfo.h>
#include <Mime.h>
#include <OS.h>
#include <Path.h>
#include <PopUpMenu.h>
#include <PropertyInfo.h>
#include <Roster.h>
#include <SplitView.h>
#include <StatusBar.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <WindowScreen.h>
#if SUMMIT_MODERN_WEBKIT
#include "ExtensionInstaller.h"
#include "AuthenticationPrompt.h"
#include "PasskeyPrompt.h"
#include "FingerprintReader.h"
#include "FeatureMessages.h"
#include "NoticeBar.h"
#include "PrintJob.h"
#include "WebApps.h"
#include "Profiles.h"
#include "core/Bookmarks.h"
#include "core/BookmarkQueries.h"
#include "CertificateInfoWindow.h"
#include "ReaderMode.h"
#include "core/Bangs.h"
#include "core/Commands.h"
#include "PageScripts.h"
#include "PageTranslation.h"
#include "FeedService.h"
#include "TranslateWindow.h"
#include "ContentBlockerPreferences.h"
#include "ShieldPanel.h"
#include "Vpn.h"
#include "BlockElementWindow.h"
#include <WebKit/WebKitInfo.h>
#include <WebKit/WebKitEmbedding.h>
#include <nlohmann/json.hpp>
#else
#include <WebDownload.h>
#include <WebKitInfo.h>
#include <WebPage.h>
#include <WebView.h>
#endif
#include <app/AppMisc.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <ctime>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <utility>

#if SUMMIT_MODERN_WEBKIT
// air/OS extends the native zoom policy to individual displays. Keep the
// whole-screen fallback for Haiku versions that do not export this API.
namespace BPrivate {
status_t get_display_frame(BRect, bool forZoom, BRect&) __attribute__((weak));
}
#endif

namespace summit {
#if SUMMIT_MODERN_WEBKIT
// A Firefox Add-ons item's add-on ID came from Mozilla ("slug"; "identifier"
// and "name" unless that failed).
static constexpr uint32 kStoreItemResolved = 'stir';
// The identifier of kLargestVideoScript's answer (reader requests
// count up from 1).
static constexpr uint64 kPictureInPictureQuery = uint64(1) << 61;
// The page script of Install as App… (#75).
static constexpr uint64 kWebAppQuery = (uint64(1) << 61) + 1;
static constexpr uint64 kBookmarkletQuery = (uint64(1) << 61) + 2;
// What a tab playing sound says it plays (navigator.mediaSession.metadata).
static constexpr uint64 kNowPlayingQuery = (uint64(1) << 61) + 3;
static std::string ShortLabel(const std::string& text, size_t limit);
// Every 20 seconds while the current tab asks for the screen to stay on.
static constexpr uint32 kKeepScreenAwake = 'kawk';
static constexpr bigtime_t kKeepScreenAwakeInterval = 20000000;
// The engine sends one 'wvfr' message when a coordinated frame reaches its
// native view. Count those deliveries only in explicit performance runs.
class FrameStatsWebKitView final : public BWebKitView {
public:
    using BWebKitView::BWebKitView;

    void ResetFrameStats()
    {
        fCaptureStart = system_time();
        fCaptureLastFrame = 0;
        fCaptureLongestGap = 0;
        fCaptureFirstFrameDelay = 0;
        fCaptureLongestInterframeGap = 0;
        fCaptureFrames = 0;
        fCaptureLongGaps = 0;
        fCaptureLongestQueueDelay = 0;
        fCaptureLongQueueDelays = 0;
        fWindowStart = 0;
        fLastFrame = 0;
        fLongestGap = 0;
        fLongGaps = 0;
        fFrames = 0;
        fLongestQueueDelay = 0;
        fLongQueueDelays = 0;
    }

    bool AppendFrameStats(BMessage& reply) const
    {
        if (!fCaptureStart)
            return false;
        const bigtime_t now = system_time();
        const bigtime_t elapsed = std::max<bigtime_t>(0, now - fCaptureStart);
        const bigtime_t pendingGap = std::max<bigtime_t>(0, now - (fCaptureLastFrame ? fCaptureLastFrame : fCaptureStart));
        reply.AddInt64("elapsed_us", elapsed);
        reply.AddInt32("frames", fCaptureFrames);
        reply.AddInt64("longest_gap_us", fCaptureLongestGap);
        reply.AddInt64("first_frame_delay_us", fCaptureFirstFrameDelay);
        reply.AddInt64("longest_interframe_gap_us", fCaptureLongestInterframeGap);
        reply.AddInt32("long_gaps", fCaptureLongGaps);
        reply.AddInt64("pending_gap_us", pendingGap);
        reply.AddInt64("queue_max_us", fCaptureLongestQueueDelay);
        reply.AddInt32("queue_over_33", fCaptureLongQueueDelays);
        return true;
    }

    // When the view was last shown (its tab selected) and when its first frame
    // after that arrived: a tab switch's latency, for benchmarks.
    void Show() override
    {
        BWebKitView::Show();
        fShownAt = system_time();
        fFirstFrameAfterShow = 0;
    }
    bigtime_t ShownAt() const { return fShownAt; }
    bigtime_t FirstFrameAfterShow() const { return fFirstFrameAfterShow; }

    void MessageReceived(BMessage* message) override
    {
        if (message->what == 'wvfr') {
            const bigtime_t now = system_time();
            if (fShownAt && !fFirstFrameAfterShow)
                fFirstFrameAfterShow = now;
            if (fCaptureStart) {
                const bigtime_t gap = now - (fCaptureLastFrame ? fCaptureLastFrame : fCaptureStart);
                fCaptureLongestGap = std::max(fCaptureLongestGap, gap);
                if (fCaptureLastFrame)
                    fCaptureLongestInterframeGap = std::max(fCaptureLongestInterframeGap, gap);
                else
                    fCaptureFirstFrameDelay = gap;
                if (gap > 33000)
                    ++fCaptureLongGaps;
                // SUMMIT_UI_FRAME_STATS=2 says when each late frame of a
                // burst arrived, on the clock of the compositor's trace.
                static const bool traceGaps = [] {
                    const char* value = std::getenv("SUMMIT_UI_FRAME_STATS");
                    return value && !std::strcmp(value, "2");
                }();
                if (traceGaps && gap > 25000 && fCaptureLastFrame)
                    std::fprintf(stderr, "Summit UI frame gap: at=%lld gap=%.1f ms frame=%u\n", static_cast<long long>(now), gap / 1000.0, fCaptureFrames);
                fCaptureLastFrame = now;
                ++fCaptureFrames;
            }
            if (!fWindowStart)
                fWindowStart = now;
            if (fLastFrame) {
                const bigtime_t gap = now - fLastFrame;
                fLongestGap = std::max(fLongestGap, gap);
                if (gap > 33000)
                    ++fLongGaps;
            }
            fLastFrame = now;
            ++fFrames;
            int64 queuedMicros = 0;
            if (message->FindInt64("summit:queuedMicros", &queuedMicros) == B_OK && queuedMicros > 0 && queuedMicros <= now) {
                const bigtime_t delay = now - queuedMicros;
                fLongestQueueDelay = std::max(fLongestQueueDelay, delay);
                if (delay > 33000)
                    ++fLongQueueDelays;
                if (fCaptureStart) {
                    fCaptureLongestQueueDelay = std::max(fCaptureLongestQueueDelay, delay);
                    if (delay > 33000)
                        ++fCaptureLongQueueDelays;
                }
            }
            const bigtime_t elapsed = now - fWindowStart;
            if (elapsed >= 1000000) {
                std::fprintf(stderr, "Summit UI frames: %.1f/s frames=%u longest=%.1f ms over33=%u queueMax=%.1f ms queueOver33=%u\n",
                    1000000.0 * fFrames / elapsed, fFrames, fLongestGap / 1000.0, fLongGaps,
                    fLongestQueueDelay / 1000.0, fLongQueueDelays);
                fWindowStart = now;
                fFrames = 0;
                fLongestGap = 0;
                fLongGaps = 0;
                fLongestQueueDelay = 0;
                fLongQueueDelays = 0;
            }
        }
        BWebKitView::MessageReceived(message);
    }

private:
    bigtime_t fShownAt { 0 };
    bigtime_t fFirstFrameAfterShow { 0 };
    bigtime_t fCaptureStart { 0 };
    bigtime_t fCaptureLastFrame { 0 };
    bigtime_t fCaptureLongestGap { 0 };
    bigtime_t fCaptureFirstFrameDelay { 0 };
    bigtime_t fCaptureLongestInterframeGap { 0 };
    unsigned fCaptureFrames { 0 };
    unsigned fCaptureLongGaps { 0 };
    bigtime_t fCaptureLongestQueueDelay { 0 };
    unsigned fCaptureLongQueueDelays { 0 };
    bigtime_t fWindowStart { 0 };
    bigtime_t fLastFrame { 0 };
    bigtime_t fLongestGap { 0 };
    unsigned fFrames { 0 };
    unsigned fLongGaps { 0 };
    bigtime_t fLongestQueueDelay { 0 };
    unsigned fLongQueueDelays { 0 };
};

class ExtensionActionMenuItem final : public BMenuItem {
public:
    ExtensionActionMenuItem(const char* label, BMessage* message) : BMenuItem(label, message) { }
    bool Selected() const { return IsSelected(); }
    status_t Activate() { return Invoke(); }
};
class ExtensionActionsMenu final : public BPopUpMenu {
public:
    explicit ExtensionActionsMenu(std::shared_ptr<std::atomic<bool>> cancelled)
        : BPopUpMenu("Extension actions", false, false), fCancelled(std::move(cancelled))
    {
        SetAsyncAutoDestruct(true);
        SetTrackingHook([](BMenu*, void* state) {
            return static_cast<std::atomic<bool>*>(state)->load();
        }, fCancelled.get());
    }
    void AttachedToWindow() override
    {
        BPopUpMenu::AttachedToWindow();
        BMessage tick('exmt');
        fTimer = std::make_unique<BMessageRunner>(BMessenger(this), &tick, 50000);
        if (fTimer->InitCheck() != B_OK) *fCancelled = true;
    }
    ~ExtensionActionsMenu() override
    {
        // menus.onHidden for a menu with extension items.
        if (fClosedTarget.IsValid()) fClosedTarget.SendMessage(&fClosed);
    }
    void SetClosedNotice(const BMessenger& target, const BMessage& closed) { fClosedTarget = target; fClosed = closed; }
    void DetachedFromWindow() override
    {
        fTimer.reset();
        BPopUpMenu::DetachedFromWindow();
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what == 'exmt') {
            // Haiku's tracking hook is outside its mouse-idle wait loop.
            // Deliver Escape on the menu looper to wake that loop as well.
            if (fCancelled->load()) { const char escape = B_ESCAPE; KeyDown(&escape, 1); }
            return;
        }
        BPopUpMenu::MessageReceived(message);
    }
    void KeyDown(const char* bytes, int32 count) override
    {
        if (count && (bytes[0] == B_ENTER || bytes[0] == B_SPACE)) {
            for (int32 i = 0; i < CountItems(); ++i) {
                auto* item = dynamic_cast<ExtensionActionMenuItem*>(ItemAt(i));
                if (!item || !item->Selected() || !item->IsEnabled()) continue;
                // BPopUpMenu::Go can repeat tracking during its opening-click
                // interval and discard a quick keyboard choice. Deliver once
                // here, then cancel tracking without leaving a chosen item.
                item->Activate();
                *fCancelled = true;
                const char escape = B_ESCAPE;
                BPopUpMenu::KeyDown(&escape, 1);
                return;
            }
        }
        BPopUpMenu::KeyDown(bytes, count);
        if (!Window()) {
            // Escape and native mnemonic activation can also finish during
            // the opening-click interval. Do not restart a dismissed menu.
            *fCancelled = true;
            return;
        }
        if (count && bytes[0] == B_DOWN_ARROW) {
            // Haiku's first Down traversal skips the final item when no item
            // was selected. If all actions are disabled, reach Manage as well.
            for (int32 i = 0; i < CountItems(); ++i)
                if (auto* item = dynamic_cast<ExtensionActionMenuItem*>(ItemAt(i)); item && item->Selected()) return;
            const char up = B_UP_ARROW;
            BPopUpMenu::KeyDown(&up, 1);
        }
    }
private:
    // The native tracking thread can outlive its browser window's derived
    // members. Keep the cancellation flag alive until the menu is destroyed.
    std::shared_ptr<std::atomic<bool>> fCancelled;
    std::unique_ptr<BMessageRunner> fTimer;
    BMessenger fClosedTarget;
    BMessage fClosed;
};
#endif
class AddressEnterFilter final : public BMessageFilter {
public:
    explicit AddressEnterFilter(BTextControl& control)
        : BMessageFilter(B_KEY_DOWN), fControl(control) { }

    // Keys the suggestion list under the field takes first (the arrow keys,
    // Escape, Tab); it returns true for the keys it used.
    std::function<bool(char)> fKeyHandler;

    filter_result Filter(BMessage* message, BHandler**) override
    {
        const char* bytes = nullptr;
        if (message->FindString("bytes", &bytes) != B_OK || !bytes || bytes[1] != '\0') return B_DISPATCH_MESSAGE;
        if (bytes[0] != B_ENTER) {
            const int32 modifiers = message->GetInt32("modifiers", 0);
            const bool listKey = bytes[0] == B_UP_ARROW || bytes[0] == B_DOWN_ARROW || bytes[0] == B_ESCAPE
                || (bytes[0] == B_TAB && !(modifiers & B_SHIFT_KEY)) || (bytes[0] == B_BACKSPACE && fControl.TextLength() == 0)
                || (bytes[0] == B_DELETE && (modifiers & B_SHIFT_KEY));
            if (listKey && fKeyHandler && fControl.TextView()->IsFocus() && (modifiers & (B_COMMAND_KEY | B_CONTROL_KEY)) == 0
                && fKeyHandler(bytes[0]))
                return B_SKIP_MESSAGE;
            return B_DISPATCH_MESSAGE;
        }
        if (fControl.IsEnabled() && fControl.TextView()->IsFocus()) {
            NavigationTraceBegin(message->GetInt64("when", 0), "Enter in the address field");
            // BTextControl normally suppresses Enter when the text matches its
            // saved value. An address must remain submit-able for retry/reload.
            // The modifiers go along (an extension's keyword, #391).
            BMessage invoked(fControl.Message() ? *fControl.Message() : BMessage(kNavigate));
            invoked.AddInt32("modifiers", message->GetInt32("modifiers", 0));
            fControl.Invoke(&invoked);
            fControl.TextView()->SelectAll();
        }
        return B_SKIP_MESSAGE;
    }

private:
    BTextControl& fControl;
};

// Text pasted or dropped into the address field is taken as it is, without
// inline completion (#664): notes it for the modification that follows.
class AddressPasteFilter final : public BMessageFilter {
public:
    AddressPasteFilter()
        : BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE) { }
    filter_result Filter(BMessage* message, BHandler**) override
    {
        if (message->what == B_PASTE || message->WasDropped()) fPasted = true;
        else if (message->what == B_KEY_DOWN) fPasted = false;
        return B_DISPATCH_MESSAGE;
    }
    bool fPasted = false;
};

// The address field's menu (a secondary click): the text view's own editing
// commands and Copy Clean Link (#324).
class AddressMenuFilter final : public BMessageFilter {
public:
    explicit AddressMenuFilter(BTextControl& control)
        : BMessageFilter(B_MOUSE_DOWN), fControl(control) { }
    filter_result Filter(BMessage* message, BHandler**) override
    {
        if (!(message->GetInt32("buttons", 0) & B_SECONDARY_MOUSE_BUTTON)) return B_DISPATCH_MESSAGE;
        BTextView* text = fControl.TextView();
        BPoint where;
        if (message->FindPoint("where", &where) != B_OK) return B_DISPATCH_MESSAGE;
        int32 start = 0, end = 0;
        text->GetSelection(&start, &end);
        auto* menu = new BPopUpMenu("address", false, false);
        auto add = [&](const char* label, uint32 what, BHandler* target, bool enabled) {
            auto* item = new BMenuItem(label, new BMessage(what));
            item->SetTarget(target);
            item->SetEnabled(enabled);
            menu->AddItem(item);
        };
        auto* window = dynamic_cast<BrowserWindow*>(fControl.Window());
        add("Undo", B_UNDO, text, window && window->AddressCanUndo());
        menu->AddSeparatorItem();
        add("Cut", B_CUT, text, start != end && text->IsEditable());
        add("Copy", B_COPY, text, start != end);
        add("Paste", B_PASTE, text, text->IsEditable());
        add("Paste and go", kPasteAndGo, fControl.Window(), text->IsEditable());
        add("Select all", B_SELECT_ALL, text, text->TextLength() > 0);
        menu->AddSeparatorItem();
        add("Copy clean link", kCopyCleanLink, fControl.Window(), true);
        add("Add search engine…", kAddSearchEngine, fControl.Window(), true);
        menu->SetAsyncAutoDestruct(true);
        menu->Go(text->ConvertToScreen(where), true, true, true);
        return B_SKIP_MESSAGE;
    }

private:
    BTextControl& fControl;
};

// The part of an address the address field emphasises (#434): the host's
// registrable domain ("evil.example" in accounts.google.com.evil.example),
// as byte offsets; the whole host for an IP address; nothing (0, 0) for an
// address without a host.
std::pair<size_t, size_t> AddressSiteSpan(const std::string& text)
{
    const auto scheme = text.find("://");
    if (scheme == std::string::npos || scheme == 0) return {0, 0};
    const size_t start = scheme + 3;
    size_t end = text.find_first_of("/?#", start);
    if (end == std::string::npos) end = text.size();
    std::string host = text.substr(start, end - start);
    if (!host.starts_with("[")) host = host.substr(0, host.find(':'));
    if (host.empty()) return {0, 0};
    const std::string site = RegistrableDomain(host);
    const auto at = site.empty() || site.size() > host.size() ? std::string::npos : host.size() - site.size();
    if (at == std::string::npos || host.compare(at, site.size(), site) != 0 || (at > 0 && host[at - 1] != '.'))
        return {start, start + host.size()};
    return {start + at, start + host.size()};
}

// Clicks put the address field into editing, which shows it plainly.
class AddressPlainFilter final : public BMessageFilter {
public:
    explicit AddressPlainFilter(std::function<void()> plain) : BMessageFilter(B_MOUSE_DOWN), fPlain(std::move(plain)) { }
    filter_result Filter(BMessage*, BHandler**) override
    {
        fPlain();
        return B_DISPATCH_MESSAGE;
    }

private:
    std::function<void()> fPlain;
};

// Undo and Redo of the field, which the text view cannot do (AddressUndo).
class AddressUndoFilter final : public BMessageFilter {
public:
    explicit AddressUndoFilter(uint32 what) : BMessageFilter(what), fWhat(what) { }
    filter_result Filter(BMessage*, BHandler** target) override
    {
        if (auto* view = dynamic_cast<BView*>(*target); view && view->Window()) view->Window()->PostMessage(fWhat == B_UNDO ? kAddressUndo : kAddressRedo);
        return B_SKIP_MESSAGE;
    }

private:
    uint32 fWhat;
};

class RemoteControlIcon final : public BView {
public:
    RemoteControlIcon()
        : BView("remote-control", B_WILL_DRAW)
        , fRobot(BRect(0, 0, ui::robotSize - 1, ui::robotSize - 1), B_RGBA32)
    {
        SetViewColor(B_TRANSPARENT_COLOR);
        if (fRobot.IsValid()) std::memcpy(fRobot.Bits(), ui::robotPixels.data(), sizeof(ui::robotPixels));
    }
    void Draw(BRect) override
    {
        if (!fRobot.IsValid()) return;
        const float size = std::min(Bounds().Height(), Bounds().Width());
        const float x = floorf((Bounds().Width() - size) / 2);
        const float y = floorf((Bounds().Height() - size) / 2);
        SetDrawingMode(B_OP_OVER);
        DrawBitmap(&fRobot, fRobot.Bounds(), BRect(x, y, x + size, y + size), B_FILTER_BITMAP_BILINEAR);
    }

private:
    BBitmap fRobot;
};

class AddressControl final : public BTextControl {
public:
    AddressControl() : BTextControl("address", nullptr, "", new BMessage(kNavigate))
    {
        // app_server needs this flag when the view is attached, before MCP starts.
        SetFlags(Flags() | B_DRAW_ON_CHILDREN);
        fFilter = new AddressEnterFilter(*this);
        TextView()->AddFilter(fFilter);
        fPasteFilter = new AddressPasteFilter;
        TextView()->AddFilter(fPasteFilter);
        TextView()->SetStylable(true);
        TextView()->AddFilter(new AddressPlainFilter([this] { Plain(); }));
        TextView()->SetDoesUndo(false);
        TextView()->AddFilter(new AddressUndoFilter(B_UNDO));
        TextView()->AddFilter(new AddressUndoFilter(B_REDO));
#if SUMMIT_MODERN_WEBKIT
        TextView()->AddFilter(new AddressMenuFilter(*this));
#endif
        SetModificationMessage(new BMessage(kAddressModified));
#if SUMMIT_MODERN_WEBKIT
        // The site being searched (#721).
        AddChild(fSiteSearch = new SiteSearchChip);
        fSiteSearch->Hide();
        fRemoteControl = new RemoteControlIcon;
        AddChild(fRemoteControl);
        fRemoteControl->Hide();
        // An off-the-record visit (#345): a mask first, before the shield;
        // its menu ends the visit.
        fOffTheRecord = new ToolButton("off-the-record", "", Icon::OffTheRecord, kOffTheRecordIndicator);
        AddChild(fOffTheRecord);
        fOffTheRecord->Hide();
        // The shield (#319) before the lock, as in Firefox.
        fShield = new ShieldButton;
        AddChild(fShield);
        fShield->Hide();
        fCertificate = new ToolButton("connection-certificate", "View connection certificate", Icon::Lock, kShowCertificate);
        AddChild(fCertificate);
        fCertificate->Hide();
        fReader = new ToolButton("reader", "Enter Reader mode", Icon::Reader, kToggleReader);
        fReader->SetMenuMessage(BMessage(kReaderLookMenu));
        AddChild(fReader);
        fReader->Hide();
        // Pages in another language (#334): its menu translates and sets
        // the rules.
        fTranslate = new ToolButton("translate", "Translate this page", Icon::Translate, kTranslateButton);
        AddChild(fTranslate);
        fTranslate->Hide();
        // Sites with feeds (#335): a preview to follow them.
        fFeed = new ToolButton("feed", "Follow this site's feed", Icon::Feed, kFeedButton);
        AddChild(fFeed);
        fFeed->Hide();
        // A site's onion service (Onion-Location, #331).
        fOnionLocation = new ToolButton("onion-location", "Open this site's .onion address in a Tor window", Icon::Onion,
            kOpenOnionLocation);
        AddChild(fOnionLocation);
        fOnionLocation->Hide();
        // What the page captures (#439), in red; paused in the field's ink.
        // Each opens a menu to pause, stop or forget the site's answer.
        auto capture = [this](const char* name, Icon icon, uint32 kind) {
            auto* message = new BMessage(kCaptureIcon);
            message->AddUInt32("kind", kind);
            auto* button = new ToolButton(name, "", icon, 0);
            button->SetMessage(message);
            AddChild(button);
            button->Hide();
            return button;
        };
        fScreen = capture("capture-screen", Icon::Screen, BWebKitView::CAPTURE_SCREEN);
        fMicrophone = capture("capture-microphone", Icon::Microphone, BWebKitView::CAPTURE_MICROPHONE);
        fCamera = capture("capture-camera", Icon::Camera, BWebKitView::CAPTURE_CAMERA);
#endif
    }

    void SetKeyHandler(std::function<bool(char)> handler) { fFilter->fKeyHandler = std::move(handler); }
    // Whether the last change was a paste or a drop, not typing.
    bool Pasted() const { return fPasteFilter->fPasted; }

    // While it is not edited, the field dims all but the site's registrable
    // domain (#434), and where the host has no room it draws a shorter one
    // (DrawShort()). Editing shows the text plainly.
    void SetText(const char* text) override
    {
        BTextControl::SetText(text);
        Emphasize();
        ShowStart();
        // The page's address, or a tab's: Undo goes back to it.
        if (auto* window = dynamic_cast<BrowserWindow*>(Window()); window && !TextView()->IsFocus()) window->AddressSet(text ? text : "");
    }
    void MakeFocus(bool focus) override
    {
        if (focus) Plain();
        BTextControl::MakeFocus(focus);
    }
    rgb_color FieldTextColor() const
    {
        return ThemeColorFor(this, "toolbar_field_text", fMobile ? BMobileKit::CurrentSkin().fieldText : ui_color(B_DOCUMENT_TEXT_COLOR));
    }
    void Plain()
    {
        BTextView* view = TextView();
        if (!fEmphasized) return;
        fEmphasized = false;
        BFont font;
        view->GetFontAndColor(0, &font);
        const rgb_color text = FieldTextColor();
        view->SetFontAndColor(0, view->TextLength(), &font, B_FONT_ALL, &text);
        view->SetFontAndColor(&font, B_FONT_ALL, &text);
    }
    void Emphasize()
    {
        BTextView* view = TextView();
        fEmphasized = true;
        Plain();
        if (view->IsFocus()) return;
        const std::string text = view->Text() ? view->Text() : "";
        const auto [start, end] = AddressSiteSpan(text);
        if (start >= end) return;
        const rgb_color strong = FieldTextColor();
        const rgb_color dim = Dimmed(strong);
        BFont font;
        view->GetFontAndColor(0, &font);
        view->SetFontAndColor(0, view->TextLength(), &font, B_FONT_ALL, &dim);
        view->SetFontAndColor(static_cast<int32>(start), static_cast<int32>(end), &font, B_FONT_ALL, &strong);
        fEmphasized = true;
    }
    // Another text, or another width: a button appeared, the window or the
    // sidebar was resized.
    void ShowStart()
    {
        BTextView* view = TextView();
        if (view->IsFocus()) return;
        view->ScrollTo(0, view->Bounds().top);
        Invalidate();
    }
    // Over the text view, whose text stays the whole address: what is left of
    // it where there is no room for the host (#1332), the site strong.
    void DrawShort()
    {
        BTextView* view = TextView();
        if (view->IsFocus()) return;
        const std::string text = view->Text() ? view->Text() : "";
        BFont font;
        view->GetFontAndColor(0, &font);
        const float room = view->Bounds().Width();
        const auto shown = AddressForRoom(text, [&](std::string_view part) {
            return font.StringWidth(part.data(), int32(part.size())) <= room;
        });
        if (shown == text) return;
        // All of it, when its own name had to be cut.
        const auto [first, last] = AddressSiteSpan(text);
        size_t start = first < last ? shown.find(text.substr(first, last - first)) : std::string::npos, end = start + (last - first);
        if (start == std::string::npos) start = 0, end = shown.size();
        const BRect frame = view->Frame();
        font_height height;
        font.GetHeight(&height);
        PushState();
        ClipToRect(frame);
        SetHighColor(view->ViewColor());
        SetLowColor(view->ViewColor());
        FillRect(frame);
        SetFont(&font);
        SetDrawingMode(B_OP_OVER);
        MovePenTo(frame.left, frame.top + view->PointAt(0).y - view->Bounds().top + ceilf(height.ascent));
        const rgb_color strong = FieldTextColor(), dim = Dimmed(strong);
        SetHighColor(dim);
        DrawString(shown.data(), int32(start));
        SetHighColor(strong);
        DrawString(shown.data() + start, int32(end - start));
        SetHighColor(dim);
        DrawString(shown.data() + end, int32(shown.size() - end));
        PopState();
    }
    rgb_color Dimmed(rgb_color strong) const
    {
        const rgb_color back = fMobile ? BMobileKit::CurrentSkin().fieldBackground : ui_color(B_DOCUMENT_BACKGROUND_COLOR);
        auto mix = [](uint8 a, uint8 b) { return static_cast<uint8>((a * 55 + b * 45) / 100); };
        return make_color(mix(strong.red, back.red), mix(strong.green, back.green), mix(strong.blue, back.blue));
    }

#if SUMMIT_MODERN_WEBKIT
    void SetSiteSearch(const std::string& label)
    {
        fSiteSearch->SetLabel(label);
        SetButtonVisible(fSiteSearch, !label.empty());
        InvalidateLayout();
        Layout(true);
        Invalidate();
    }
    ToolButton* CertificateButton() const { return fCertificate; }
    ToolButton* OffTheRecordButton() const { return fOffTheRecord; }
    void SetOffTheRecord(bool visible, const std::string& tip)
    {
        fOffTheRecord->SetToolTip(visible ? tip.c_str() : nullptr);
        fOffTheRecordShown = visible;
        SetButtonVisible(fOffTheRecord, visible && !fMobile);
    }
    // In the sidebar (#1036) the buttons for what a page offers are in a line
    // under the field: beside the text they would leave no room for the site.
    // The shield, the lock and the capture icons stay.
    void LendPageButtons(BGroupLayout* line)
    {
        for (auto* button : { fReader, fTranslate, fFeed, fOnionLocation }) {
            button->RemoveSelf();
            line->AddView(line->CountItems() - 1, button, 0);
        }
        InvalidateLayout();
    }
    void TakePageButtons()
    {
        for (auto* button : { fReader, fTranslate, fFeed, fOnionLocation }) {
            button->RemoveSelf();
            AddChild(button);
        }
        InvalidateLayout();
    }
    ToolButton* TranslateButton() const { return fTranslate; }
    ToolButton* FeedButton() const { return fFeed; }
    void SetOnionLocation(bool visible, const char* tip)
    {
        fOnionLocation->SetToolTip(tip);
        fOnionLocationShown = visible;
        SetButtonVisible(fOnionLocation, visible && !fMobile);
    }
    // A Tor window's onion site (#331): the lock is Tor's onion.
    void SetOnionSite(bool onion)
    {
        if (!onion) return;
        fCertificate->SetIcon(Icon::Onion);
        fCertificate->SetToolTip("Onion site: the connection is end-to-end encrypted by Tor");
        SetButtonVisible(fCertificate, true);
    }
    // The capture icons (#439): on, paused for camera, microphone, screen.
    void SetCapture(const std::array<std::pair<bool, bool>, 3>& state)
    {
        ToolButton* buttons[] = { fCamera, fMicrophone, fScreen };
        static const char* names[] = { "camera", "microphone", "screen" };
        for (size_t i = 0; i < 3; ++i) {
            const auto [on, paused] = state[i];
            fCaptureShown[i] = on;
            buttons[i]->SetAlert(!paused);
            buttons[i]->SetToolTip(on ? (std::string("This page is using your ") + names[i]
                + (paused ? " (paused)" : "")).c_str() : nullptr);
            SetButtonVisible(buttons[i], on && !fMobile);
        }
    }
    ToolButton* CaptureButton(uint32 kind) const
    {
        return kind == BWebKitView::CAPTURE_CAMERA ? fCamera : kind == BWebKitView::CAPTURE_MICROPHONE ? fMicrophone
            : kind == BWebKitView::CAPTURE_SCREEN ? fScreen : nullptr;
    }
    void SetFeed(bool visible, const std::string& tip)
    {
        fFeed->SetToolTip(tip.c_str());
        fFeedShown = visible;
        SetButtonVisible(fFeed, visible && !fMobile);
    }
    void SetTranslate(bool visible, bool active, const std::string& tip)
    {
        fTranslate->SetIcon(active ? Icon::TranslateActive : Icon::Translate);
        fTranslate->SetToolTip(tip.c_str());
        fTranslateShown = visible;
        SetButtonVisible(fTranslate, visible && !fMobile);
    }
    ShieldButton* Shield() const { return fShield; }
    // Web pages have the shield: count is the page's requests stopped,
    // down that the site's shields are down.
    void SetShield(bool visible, size_t count, bool down)
    {
        fShield->SetState(count, down);
        if (fMobile && visible != fShieldShown) {
            fShieldShown = visible;
            InvalidateLayout();
            Layout(true);
            Invalidate();
        } else if (fMobile && visible && (count != fShieldCount || down != fShieldDown))
            Invalidate(MobileShieldRect().InsetByCopy(-14, -4));
        fShieldShown = visible;
        fShieldCount = count;
        fShieldDown = down;
        SetButtonVisible(fShield, visible && !fMobile);
    }
    // insecure: a plain http page (#415), "Not secure".
    void SetCertificate(bool visible, bool verified, bool insecure = false)
    {
        fCertificate->SetIcon(verified && !insecure ? Icon::Lock : Icon::LockWarning);
        fCertificate->SetToolTip(insecure ? "Not secure: this page's connection is not encrypted"
            : verified ? "Encrypted connection — view certificate" : "Connection warning — view certificate");
        SetButtonVisible(fCertificate, visible);
    }
    void SetReader(bool visible, bool active, bool enabled)
    {
        fReader->SetIcon(active ? Icon::ReaderActive : Icon::Reader);
        fReader->SetToolTip(active ? "Exit Reader mode" : "Enter Reader mode");
        fReader->SetEnabled(enabled);
        if (fMobile && (visible != fReaderShown || active != fReaderActive || enabled != fReaderEnabled)) {
            fReaderShown = visible;
            fReaderActive = active;
            fReaderEnabled = enabled;
            InvalidateLayout();
            Layout(true);
            Invalidate();
        }
        fReaderShown = visible;
        fReaderActive = active;
        fReaderEnabled = enabled;
        SetButtonVisible(fReader, visible && !fMobile);
    }
    // The mobile field's shield and lock (left) and Reader pill (right),
    // inside the plate.
    BRect MobileShieldRect() const
    {
        const BRect plate = MobilePlate();
        const float size = floorf(plate.Height() * 0.5f);
        const float left = plate.left + ceilf(plate.Height() * 0.25f);
        const float top = floorf((plate.top + plate.bottom - size) / 2);
        return BRect(left, top, left + size, top + size);
    }
    BRect MobileLockRect() const
    {
        const BRect plate = MobilePlate();
        const float size = ToolIconSize();
        float left = plate.left + ceilf(plate.Height() * 0.25f);
        // After the shield and its count.
        if (fShieldShown) left = MobileShieldRect().right + ceilf(plate.Height() * 0.4f);
        const float top = floorf((plate.top + plate.bottom - size) / 2);
        return BRect(left, top, left + size, top + size);
    }
    BRect MobileReaderRect() const
    {
        const BRect plate = MobilePlate();
        BFont font(be_bold_font);
        font.SetSize(ceilf(be_plain_font->Size() * 0.85f));
        const float width = ceilf(font.StringWidth("Reader") + plate.Height() * 0.6f);
        const float inset = ceilf(plate.Height() * 0.18f);
        return BRect(plate.right - inset - width, plate.top + inset, plate.right - inset, plate.bottom - inset);
    }
    void MouseDown(BPoint where) override
    {
        if (fMobile && fShieldShown && MobileShieldRect().InsetByCopy(-6, -8).Contains(where)) {
            Window()->PostMessage(kToggleShieldPanel);
            return;
        }
        if (fMobile && HasButton(fCertificate) && MobileLockRect().InsetByCopy(-8, -8).Contains(where)) {
            Window()->PostMessage(kShowCertificate);
            return;
        }
        if (fMobile && fReaderShown && fReaderEnabled && MobileReaderRect().InsetByCopy(-4, -6).Contains(where)) {
            Window()->PostMessage(kToggleReader);
            return;
        }
        if (fMobile) {
            TextView()->MakeFocus(true);
            return;
        }
        BTextControl::MouseDown(where);
    }
    void SetRemoteControl(const std::string& tip)
    {
        fRemoteControl->SetToolTip(tip.empty() ? nullptr : tip.c_str());
        SetButtonVisible(fRemoteControl, !tip.empty());
    }
    void SetButtonVisible(BView* button, bool visible)
    {
        if (visible == !button->IsHidden(button)) return;
        if (visible) button->Show(); else button->Hide();
        InvalidateLayout();
        Layout(true);
        Invalidate();
    }
    // In the mobile view the field is a white plate sunk into the metal bar.
    void SetMobile(bool mobile)
    {
        if (fMobile == mobile) return;
        fMobile = mobile;
        SetButtonVisible(fOffTheRecord, fOffTheRecordShown && !mobile);
        SetButtonVisible(fShield, fShieldShown && !mobile);
        SetButtonVisible(fReader, fReaderShown && !mobile);
        SetButtonVisible(fTranslate, fTranslateShown && !mobile);
        SetButtonVisible(fFeed, fFeedShown && !mobile);
        SetButtonVisible(fOnionLocation, fOnionLocationShown && !mobile);
        SetButtonVisible(fCamera, fCaptureShown[0] && !mobile);
        SetButtonVisible(fMicrophone, fCaptureShown[1] && !mobile);
        SetButtonVisible(fScreen, fCaptureShown[2] && !mobile);
        ApplyMobileColors();
        InvalidateLayout();
        Invalidate();
    }
    void ApplyMobileColors()
    {
        const auto& skin = BMobileKit::CurrentSkin();
        const rgb_color background = ThemeColorFor(this, "toolbar_field", fMobile ? skin.fieldBackground : ui_color(B_DOCUMENT_BACKGROUND_COLOR));
        const rgb_color text = FieldTextColor();
        // The same button as on the desktop, so the same signs.
        fCertificate->SetField(fMobile ? std::optional(ToolButton::Field { background, text }) : std::nullopt);
        if (fMobile || background != ui_color(B_DOCUMENT_BACKGROUND_COLOR)) {
            TextView()->SetViewColor(background);
            TextView()->SetLowColor(background);
        } else {
            TextView()->SetViewUIColor(B_DOCUMENT_BACKGROUND_COLOR);
            TextView()->SetLowUIColor(B_DOCUMENT_BACKGROUND_COLOR);
        }
        BFont font;
        TextView()->GetFontAndColor(0, &font);
        TextView()->SetFontAndColor(0, TextView()->TextLength(), &font, B_FONT_ALL, &text);
        TextView()->SetFontAndColor(&font, B_FONT_ALL, &text);
        if (fEmphasized) Emphasize();
        TextView()->Invalidate();
    }
    BRect MobilePlate() const { return BMobileKit::VisibleRect(Bounds()); }
    void MessageReceived(BMessage* message) override
    {
        if (message->what == B_COLORS_UPDATED && fMobile) ApplyMobileColors();
        BTextControl::MessageReceived(message);
    }
    void Draw(BRect update) override
    {
        // The text view's focus changed (it invalidates the control): plain
        // while edited, emphasised again once left.
        if (const bool focused = TextView()->IsFocus(); focused != fWasFocused) {
            fWasFocused = focused;
            if (focused) Plain(); else Emphasize();
        }
        if (fMobile) {
            const auto& skin = BMobileKit::CurrentSkin();
            if (TextView()->ViewColor() != ThemeColorFor(this, "toolbar_field", skin.fieldBackground)) ApplyMobileColors();
            BMobileKit::FillBarBehind(this, update);
            const BRect plate = MobilePlate();
            const float radius = ceilf(plate.Height() / 5);
            const auto fieldColor = ThemeColorFor(this, "toolbar_field", skin.fieldBackground);
            BMobileKit::DrawPlate(this, plate, radius, fieldColor, fieldColor);
            // Sunk into the metal: a shadow along the inside of its top.
            PushState();
            SetDrawingMode(B_OP_ALPHA);
            SetHighColor(0, 0, 0, 46);
            StrokeLine(BPoint(plate.left + radius, plate.top + 1), BPoint(plate.right - radius, plate.top + 1));
            if (TextView()->IsFocus() && Window() && Window()->IsActive()) {
                rgb_color focus = skin.displayActive;
                focus.alpha = 160;
                SetHighColor(focus);
                SetPenSize(2);
                StrokeRoundRect(plate.InsetByCopy(1, 1), radius, radius);
            }
            PopState();
            if (fShieldShown) {
                const BRect shield = MobileShieldRect();
                PushState();
                SetLowColor(skin.fieldBackground);
                DrawShield(this, shield, fShieldDown ? skin.fieldPlaceholder : skin.fieldText, fShieldDown);
                DrawShieldBadge(this, BRect(shield.left, shield.top - 5, shield.right + 10, shield.bottom), fShieldCount, fShieldDown);
                PopState();
            }
            if (fReaderShown) {
                // Safari's purple Reader pill.
                const BRect pill = MobileReaderRect();
                rgb_color top = fReaderActive ? rgb_color{96, 56, 170, 255} : rgb_color{170, 140, 226, 255};
                rgb_color bottom = fReaderActive ? rgb_color{64, 30, 130, 255} : rgb_color{118, 80, 196, 255};
                if (!fReaderEnabled) top.alpha = bottom.alpha = 110;
                PushState();
                SetDrawingMode(B_OP_ALPHA);
                SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
                BMobileKit::FillGradient(this, pill, top, bottom, pill.Height() / 2);
                BFont font(be_bold_font);
                font.SetSize(ceilf(be_plain_font->Size() * 0.85f));
                SetFont(&font);
                BMobileKit::DrawCentered(this, "Reader", pill, rgb_color{255, 255, 255, 255}, rgb_color{0, 0, 0, 90});
                PopState();
            }
            return;
        }
        if (!HasButton(fSiteSearch) && !HasButton(fRemoteControl) && !HasButton(fOffTheRecord) && !HasButton(fShield) && !HasButton(fCertificate)
            && !HasButton(fReader) && !HasButton(fTranslate) && !HasButton(fFeed) && !HasButton(fOnionLocation)
            && !HasButton(fCamera) && !HasButton(fMicrophone) && !HasButton(fScreen) && !ThemeBehind(this)) {
            BTextControl::Draw(update);
            return;
        }
        // BTextControl normally outlines only its text view. Keep the outline
        // around the text view and both embedded buttons.
        BRect frame = fFullTextFrame.InsetByCopy(-2, -2);
        uint32 flags = IsEnabled() ? 0 : BControlLook::B_DISABLED;
        if (TextView()->IsFocus() && Window()->IsActive()) flags |= BControlLook::B_FOCUSED;
        SetHighColor(TextView()->ViewColor());
        FillRect(frame.InsetByCopy(2, 2));
        be_control_look->DrawTextControlBorder(this, frame, update, ThemeBehind(this) ? ChromeColorsFor(this).panel : ViewColor(), flags);
    }
    void DrawAfterChildren(BRect) override
    {
        DrawShort();
        if (fMobile || !HasButton(fRemoteControl)) return;
        // The native text view paints an opaque background. Tint the field
        // lightly, leaving the robot, security controls and focus border clear.
        const BRect text = TextView()->Frame();
        ClipToRect(text);
        SetDrawingMode(B_OP_ALPHA);
        SetBlendingMode(B_CONSTANT_ALPHA, B_ALPHA_OVERLAY);
        SetHighColor(255, 159, 10, 51);
        SetPenSize(8);
        for (float x = text.left - text.Height(); x < text.right + 8; x += 23)
            StrokeLine(BPoint(x - 4, text.bottom + 4), BPoint(x + text.Height() + 4, text.top - 4));
    }
    void DoLayout() override
    {
        BTextControl::DoLayout();
        if (fMobile) {
            // The text sits in the middle of the plate, the lock and the
            // Reader button inside its ends.
            const BRect plate = MobilePlate();
            font_height height;
            TextView()->GetFontHeight(&height);
            const float line = ceilf(height.ascent + height.descent + height.leading) + 4;
            BRect text(plate.left + ceilf(plate.Height() / 4), floorf((plate.top + plate.bottom - line) / 2),
                plate.right - ceilf(plate.Height() / 4), floorf((plate.top + plate.bottom + line) / 2));
            if (fShieldShown) text.left = MobileShieldRect().right + 12;
            if (HasButton(fCertificate)) {
                const BRect lock = MobileLockRect();
                fCertificate->MoveTo(lock.left - 3, plate.top + 2);
                fCertificate->ResizeTo(lock.Width() + 8, plate.Height() - 4);
                text.left = lock.right + 6;
            }
            if (fReaderShown) text.right = MobileReaderRect().left - 6;
            if (HasButton(fRemoteControl)) {
                fRemoteControl->MoveTo(text.LeftTop());
                fRemoteControl->ResizeTo(line, text.Height());
                text.left += line + 4;
            }
            PlaceSiteSearch(text);
            TextView()->MoveTo(text.LeftTop());
            TextView()->ResizeTo(std::max(1.0f, text.Width()), text.Height());
            TextView()->SetTextRect(TextView()->Bounds());
            ShowStart();
            return;
        } else fFullTextFrame = TextView()->Frame();
        const float width = Scaled(28);
        BRect text = fFullTextFrame;
        if (HasButton(fRemoteControl)) {
            fRemoteControl->MoveTo(text.LeftTop());
            fRemoteControl->ResizeTo(width, fFullTextFrame.Height());
            text.left += width + 2;
        }
        if (HasButton(fOffTheRecord)) {
            fOffTheRecord->MoveTo(text.LeftTop());
            fOffTheRecord->ResizeTo(width, fFullTextFrame.Height());
            text.left += width + 2;
        }
        if (HasButton(fShield)) {
            fShield->MoveTo(text.LeftTop());
            fShield->ResizeTo(width, fFullTextFrame.Height());
            text.left += width + 2;
        }
        if (HasButton(fCertificate)) {
            fCertificate->MoveTo(text.LeftTop());
            fCertificate->ResizeTo(width, fFullTextFrame.Height());
            text.left += width + 4;
        }
        // The capture icons at the right end, as in Chrome and Safari.
        for (ToolButton* button : { fCamera, fMicrophone, fScreen }) {
            if (!HasButton(button)) continue;
            button->MoveTo(text.right - width, fFullTextFrame.top);
            button->ResizeTo(width, fFullTextFrame.Height());
            text.right -= width + 2;
        }
        if (HasButton(fReader)) {
            fReader->MoveTo(text.right - width, fFullTextFrame.top);
            fReader->ResizeTo(width, fFullTextFrame.Height());
            text.right -= width + 4;
        }
        if (HasButton(fTranslate)) {
            fTranslate->MoveTo(text.right - width, fFullTextFrame.top);
            fTranslate->ResizeTo(width, fFullTextFrame.Height());
            text.right -= width + 2;
        }
        if (HasButton(fFeed)) {
            fFeed->MoveTo(text.right - width, fFullTextFrame.top);
            fFeed->ResizeTo(width, fFullTextFrame.Height());
            text.right -= width + 2;
        }
        if (HasButton(fOnionLocation)) {
            fOnionLocation->MoveTo(text.right - width, fFullTextFrame.top);
            fOnionLocation->ResizeTo(width, fFullTextFrame.Height());
            text.right -= width + 2;
        }
        PlaceSiteSearch(text);
        TextView()->MoveTo(text.LeftTop());
        TextView()->ResizeTo(std::max(1.0f, text.Width()), text.Height());
        TextView()->SetTextRect(TextView()->Bounds());
        ShowStart();
    }
    // At most half of what is left for the text.
    void PlaceSiteSearch(BRect& text)
    {
        if (!HasButton(fSiteSearch)) return;
        const float width = std::min(fSiteSearch->WantedWidth(), std::floor(text.Width() / 2));
        fSiteSearch->MoveTo(text.LeftTop());
        fSiteSearch->ResizeTo(width, text.Height());
        text.left += width + 4;
    }
#endif

    status_t Invoke(BMessage* message = nullptr) override
    {
        // Native BTextControl also invokes changed text when focus leaves.
        // A tab switch or beforeunload prompt must not submit an address draft.
        if (!TextView()->IsFocus()) return B_OK;
        return BTextControl::Invoke(message);
    }

private:
    AddressEnterFilter* fFilter;
    AddressPasteFilter* fPasteFilter;
#if SUMMIT_MODERN_WEBKIT
    bool HasButton(BView* button) const { return button && button->Parent() == this && !button->IsHidden(button); }
    SiteSearchChip* fSiteSearch = nullptr;
    RemoteControlIcon* fRemoteControl = nullptr;
    ToolButton* fOffTheRecord = nullptr;
    bool fOffTheRecordShown = false;
    ShieldButton* fShield = nullptr;
    ToolButton* fCertificate = nullptr;
    ToolButton* fReader = nullptr;
    ToolButton* fTranslate = nullptr;
    bool fTranslateShown = false;
    ToolButton* fFeed = nullptr;
    bool fFeedShown = false;
    ToolButton* fOnionLocation = nullptr;
    bool fOnionLocationShown = false;
    ToolButton* fCamera = nullptr;
    ToolButton* fMicrophone = nullptr;
    ToolButton* fScreen = nullptr;
    bool fCaptureShown[3] = {};
    BRect fFullTextFrame;
    bool fMobile = false;
    bool fEmphasized = false, fWasFocused = false;
    bool fReaderShown = false, fReaderActive = false, fReaderEnabled = false;
    bool fShieldShown = false, fShieldDown = false;
    size_t fShieldCount = 0;
#endif
};

// A click anywhere in the window may take the focus from the address field,
// whose suggestion list then closes.
class AddressFocusFilter final : public BMessageFilter {
public:
    AddressFocusFilter() : BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_MOUSE_DOWN) { }

    filter_result Filter(BMessage*, BHandler** target) override
    {
        if (target && *target && (*target)->Looper()) (*target)->Looper()->PostMessage(kAddressFocusCheck);
        return B_DISPATCH_MESSAGE;
    }
};

// Alt (Command) and the wheel over a page zoom it, as Ctrl and the wheel do
// in other browsers. Each notch is one zoom step.
class ZoomWheelFilter final : public BMessageFilter {
public:
    ZoomWheelFilter() : BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE) { }

    filter_result Filter(BMessage* message, BHandler** target) override
    {
        switch (message->what) {
            case B_KEY_DOWN: case B_KEY_UP: case B_UNMAPPED_KEY_DOWN: case B_UNMAPPED_KEY_UP:
            case B_MODIFIERS_CHANGED: case B_MOUSE_DOWN: case B_MOUSE_UP: case B_MOUSE_MOVED:
                // Input messages carry the modifier keys; wheel messages do not.
                fModifiers = message->GetInt32("modifiers", fModifiers);
                return B_DISPATCH_MESSAGE;
            case B_MOUSE_WHEEL_CHANGED: break;
            default: return B_DISPATCH_MESSAGE;
        }
        if (!target || !dynamic_cast<BrowserWebView*>(*target)) return B_DISPATCH_MESSAGE;
        // An active window hears of every modifier change. Asking input_server
        // instead costs a round trip on every notch of a scroll.
        auto* window = dynamic_cast<BWindow*>(Looper());
        const uint32 keys = window && window->IsActive() ? fModifiers : modifiers();
        if (!(keys & B_COMMAND_KEY)) return B_DISPATCH_MESSAGE;
#if SUMMIT_MODERN_WEBKIT
        if (auto* browser = dynamic_cast<BrowserWindow*>(Looper()); browser && !browser->WheelZooms()) return B_DISPATCH_MESSAGE;
#endif
        float delta = 0;
        if (message->FindFloat("be:wheel_delta_y", &delta) != B_OK || delta == 0)
            message->FindFloat("be:wheel_delta_x", &delta);
        // Smooth wheels send fractions of a notch.
        fPending += delta;
        while (std::fabs(fPending) >= 1) {
            const bool in = fPending < 0;
            fPending += in ? 1 : -1;
            Looper()->PostMessage(in ? kZoomIn : kZoomOut);
        }
        return B_SKIP_MESSAGE;
    }

private:
    float fPending = 0;
    int32 fModifiers = 0;
};

static bool Bookmarkable(const std::string& url)
{
    return IsBookmarkableURL(url);
}
// Menu labels are cut at a character boundary; BMenu does not truncate.
static std::string MenuLabel(const PageRecord& page)
{
    std::string label = page.title.empty() ? page.url : page.title;
    if (label.size() <= 70) return label;
    size_t cut = 70;
    while (cut && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
    return label.substr(0, cut) + "…";
}
// What the Bookmarks page's links must carry: random, made once per run and
// shared by every window (they all write the same page).
static const std::string& BookmarkPageSecret()
{
    static std::once_flag once;
    static std::string secret;
    std::call_once(once, [] {
        uint8 bytes[16];
        std::ifstream random("/dev/urandom", std::ios::binary);
        if (!random.read(reinterpret_cast<char*>(bytes), sizeof bytes))
            for (auto& byte : bytes) byte = uint8(std::rand() ^ system_time());
        for (uint8 byte : bytes) {
            secret += "0123456789abcdef"[byte >> 4];
            secret += "0123456789abcdef"[byte & 15];
        }
    });
    return secret;
}
// An address typed without its scheme is a web address.
static std::string BookmarkAddress(const std::string& typed)
{
    return NormalizeBookmarkAddress(typed);
}
#if SUMMIT_MODERN_WEBKIT
// The folder of Preferences › Browsing, or the usual one (#954).
static bool FindDownloads(SharedProfile& shared, BPath& path, std::string& error)
{
    const auto folder = DownloadFolderNow(shared.Read([](const Profile& profile) { return DownloadChoiceOf(profile); }), error);
    return !folder.empty() && path.SetTo(folder.c_str()) == B_OK;
}
#else
static bool FindDownloads(BPath& path, std::string& error)
{
    status_t status = find_directory(B_USER_DIRECTORY, &path);
    if (status == B_OK) status = path.Append("Downloads");
    if (status != B_OK) {
        error = "Could not locate the Downloads folder: " + std::string(std::strerror(status));
        return false;
    }
    std::error_code filesystemError;
    std::filesystem::create_directories(path.Path(), filesystemError);
    if (filesystemError) {
        error = "Could not open the Downloads folder: " + filesystemError.message();
        return false;
    }
    return true;
}
#endif

static void AddItem(BMenu* menu, const char* label, uint32 what, char key = 0, uint32 mods = 0)
{
    menu->AddItem(new BMenuItem(label, new BMessage(what), key, mods));
}
// Every browser window, for the Window menu. Each window keeps its own entry
// up to date; any window thread may read the list.
namespace {
#if SUMMIT_MODERN_WEBKIT
// The slot under the pages that docked Developer Tools are placed over: it
// says when it moves or changes size (the split's divider, the window).
constexpr uint32 kDockSlotChanged = 'dkch';
class DockSlot final : public BView {
public:
    // Under the pages (a height) or beside them (a width).
    explicit DockSlot(bool beside = false) : BView(beside ? "devtools-dock-side" : "devtools-dock", B_FRAME_EVENTS)
    {
        SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        SetExplicitMinSize(beside ? BSize(320, B_SIZE_UNSET) : BSize(B_SIZE_UNSET, 120));
    }
    void FrameMoved(BPoint) override { Changed(); }
    void FrameResized(float, float) override { Changed(); }

private:
    void Changed()
    {
        if (Window()) Window()->PostMessage(kDockSlotChanged);
    }
};
#endif
// takesTabs: an ordinary browser window, not a web app's or a pop-up.
struct WindowEntry { BMessenger window; uint64 key; std::string title; bool privateBrowsing = false, tor = false, takesTabs = false; };
std::mutex sWindowListLock;
std::vector<WindowEntry> sWindowList;
std::atomic<int32> sOpenWindows { 0 };
}
#if SUMMIT_MODERN_WEBKIT
std::vector<BrowserWindow::PeerWindow> BrowserWindow::PeerWindows() const
{
    std::vector<PeerWindow> others;
    std::lock_guard lock(sWindowListLock);
    for (const auto& entry : sWindowList)
        if (entry.key != fKey && entry.takesTabs && entry.privateBrowsing == fPrivate && entry.tor == fTor)
            others.push_back({ entry.window, entry.key, entry.title });
    std::sort(others.begin(), others.end(), [](const auto& a, const auto& b) { return a.key < b.key; });
    return others;
}
#endif
int32 BrowserWindow::CountOpenWindows() { return sOpenWindows.load(); }
bool BrowserWindow::FocusAnotherWindow()
{
    // The newest other browser window (the list has no stacking order).
    BMessenger other;
    {
        std::lock_guard lock(sWindowListLock);
        for (auto entry = sWindowList.rbegin(); entry != sWindowList.rend(); ++entry)
            if (entry->key != fKey && entry->window.IsValid()) { other = entry->window; break; }
    }
    return other.IsValid() && other.SendMessage(kActivateWindow) == B_OK;
}
void BrowserWindow::SetAddressMobile(bool mobile) { static_cast<AddressControl*>(fAddress)->SetMobile(mobile); }
#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::SetAddressShield(bool visible, size_t count, bool down)
{
    static_cast<AddressControl*>(fAddress)->SetShield(visible, count, down);
}
BRect BrowserWindow::ShieldPanelAnchor(float& width)
{
    width = 0;
    if (fMobile && fMobileUI.top) {
        const BRect frame = Frame();
        const float top = fMobileUI.top->ConvertToScreen(fMobileUI.top->Bounds()).bottom;
        width = frame.Width();
        return BRect(frame.left, top, frame.right, top);
    }
    if (fShieldButton && !fShieldButton->IsHidden(fShieldButton)) return fShieldButton->ConvertToScreen(fShieldButton->Bounds());
    BRect field = fAddress->ConvertToScreen(fAddress->Bounds());
    field.top = field.bottom;
    return field;
}
#endif
BMessenger BrowserWindow::OtherWindow(bool privateBrowsing) const
{
    std::lock_guard lock(sWindowListLock);
    for (auto entry = sWindowList.rbegin(); entry != sWindowList.rend(); ++entry)
        if (entry->key != fKey && entry->privateBrowsing == privateBrowsing && entry->window.IsValid()) return entry->window;
    return { };
}

#if SUMMIT_MODERN_WEBKIT
// View › Caret Browsing, Reduce Motion and Increase Contrast, and the
// minimum font size from Preferences: the profile's, for every tab (#118).
static BrowserWindow::AccessibilityAids ReadAccessibilityAids(SharedProfile& shared, bool privateWindow)
{
    return shared.Read([&](const Profile& profile) {
        return BrowserWindow::AccessibilityAids { profile.caretBrowsing, profile.reduceMotion, profile.increaseContrast, profile.minimumFontSize,
            profile.overrideColors, profile.httpsFirst,
            profile.preloadPages && !privateWindow && profile.contentBlocking != "aggressive",
            // Private windows keep the device objects (a page would see their
            // absence, #533); the engine gives them no devices there (#470).
            profile.deviceAccess, WebRTCIPPolicyInForce(profile, privateWindow), ExtensionNamespaces::FontSettingsKey(),
            profile.shiftContextMenu };
    });
}

// View › Override Page Colours: white text on black, links yellow (visited
// lilac), no background pictures; images and video are left as they are.
static constexpr const char* kOverrideColorsStyle =
    "*, *::before, *::after { background-color: #000 !important; color: #fff !important; border-color: #ccc !important;"
    " background-image: none !important; text-shadow: none !important; box-shadow: none !important;"
    " outline-color: #fff !important; caret-color: #fff !important; }"
    " a:link, a:link * { color: #ffe066 !important; } a:visited, a:visited * { color: #d4b8ff !important; }"
    " :focus-visible { outline: 2px solid #ffe066 !important; }"
    " ::selection { background-color: #fff !important; color: #000 !important; }"
    " img, video, canvas, svg, picture, iframe { background-color: transparent !important; }";

static void ApplyLeanLoading(BWebKitView* view)
{
    BMessage settings;
    settings.AddBool("leanLoading", true);
    view->SetPageSettings(settings);
}

static void ApplyAccessibilityAids(BWebKitView* view, const BrowserWindow::AccessibilityAids& aids)
{
    if (!view) return;
    BMessage settings;
    settings.AddBool("caretBrowsing", aids.caretBrowsing);
    settings.AddBool("reducedMotion", aids.reduceMotion);
    settings.AddBool("increasedContrast", aids.increaseContrast);
    settings.AddInt32("minimumFontSize", std::clamp(aids.minimumFontSize, 0, 72));
    settings.AddBool("httpsFirst", aids.httpsFirst);
    settings.AddBool("networkPrediction", aids.preloadPages);
    settings.AddBool("deviceAPIs", aids.deviceAccess);
    settings.AddInt32("webrtcIPPolicy", aids.webrtcIPPolicy);
#ifdef B_WEBKIT_HAS_FORCE_PASTE
    settings.AddBool("shiftContextMenu", aids.shiftContextMenu);
#endif
    // Fonts extensions chose (fontSettings, #394), else the engine's own.
    settings.RemoveName("minimumFontSize");
    ExtensionNamespaces::AddFontPageSettings(settings, std::clamp(aids.minimumFontSize, 0, 72));
    view->SetPageSettings(settings);
    view->SetUserStyleSheet(aids.overrideColors ? kOverrideColorsStyle : nullptr);
}
#endif

#if SUMMIT_MODERN_WEBKIT
// View › Sidebar: the loaded extensions' sidebars, read when it opens, the
// one shown marked; and Close Sidebar.
class SidebarMenu final : public BMenu {
public:
    SidebarMenu(std::shared_ptr<SharedProfile> shared, std::function<std::string()> shown,
        std::function<std::shared_ptr<const BBitmap>(const std::string&)> icon = { })
        : BMenu("Sidebar"), fShared(std::move(shared)), fShown(std::move(shown)), fIcon(std::move(icon)) { }
    void AttachedToWindow() override
    {
        RemoveItems(0, CountItems(), true);
        const std::string shown = fShown();
        for (const auto& sidebar : fShared->ExtensionSidebars()) {
            auto* message = new BMessage(kToggleSidebar);
            message->AddString("identifier", sidebar.identifier.c_str());
            message->AddString("url", sidebar.url.c_str());
            message->AddString("title", sidebar.title.c_str());
            // sidebarAction.setIcon's picture (#389).
            auto icon = fIcon ? fIcon(sidebar.identifier) : nullptr;
            auto* item = icon ? NewPageMenuItem(sidebar.title.c_str(), message, icon) : new BMenuItem(sidebar.title.c_str(), message);
            item->SetMarked(sidebar.identifier == shown);
            AddItem(item);
        }
        if (!CountItems()) {
            auto* none = new BMenuItem("No extension has a sidebar", nullptr);
            none->SetEnabled(false);
            AddItem(none);
        }
        AddSeparatorItem();
        auto* close = new BMenuItem("Close sidebar", new BMessage(kCloseSidebar));
        close->SetEnabled(!shown.empty());
        AddItem(close);
        SetTargetForItems(Window());
        BMenu::AttachedToWindow();
    }
private:
    std::shared_ptr<SharedProfile> fShared;
    std::function<std::string()> fShown;
    std::function<std::shared_ptr<const BBitmap>(const std::string&)> fIcon;
};
#endif

static BRect DefaultWindowFrame(const BrowserWindowOptions& options)
{
    BRect frame = options.frame.IsValid() ? options.frame
        : options.session.HasFrame() ? BRect(options.session.frame[0], options.session.frame[1], options.session.frame[2], options.session.frame[3])
        : BRect(75, 65, 1195, 745);
    // Keep the title tab reachable on the current screen.
    const BRect screen = BScreen().Frame();
    if (frame.Width() > screen.Width() - 10) frame.right = frame.left + screen.Width() - 10;
    if (frame.Height() > screen.Height() - 30) frame.bottom = frame.top + screen.Height() - 30;
    if (frame.left < 0 || frame.left > screen.right - 100) frame.OffsetTo(5, frame.top);
    if (frame.top < 25 || frame.top > screen.bottom - 100) frame.OffsetTo(frame.left, 25);
    return frame;
}

#ifndef B_DIRECT_DEVICE_PIXELS
#define B_DIRECT_DEVICE_PIXELS 0x00000400
#endif
#if SUMMIT_MODERN_WEBKIT && SUMMIT_AIROS
// Older SDKs predate the constructor hint. Older libgame versions leave
// it in Flags(), so clear it before subsequent SetFlags() calls.
static constexpr uint32 kNoDirectConnection = 0x00000800;

// A direct WebKit target names the physical display. A composited window
// instead needs WebKit's shared frames, whose view updates carry the page's
// damage rectangles.
static uint32 DirectPresentFlags()
{
    if (CompositedDesktop())
        return kNoDirectConnection;
    const char* value = std::getenv("SUMMIT_DIRECT_PRESENT");
    return value && !std::strcmp(value, "0") ? 0 : B_DIRECT_DEVICE_PIXELS;
}
#else
// A stock app_server drops the flag from a new window but refuses every
// later SetFlags() that still has it.
static uint32 DirectPresentFlags() { return 0; }
#endif

// SetFlags() as a stock app_server takes it: it refuses a set with a flag it
// does not know, B_DIRECT_DEVICE_PIXELS of an air/OS build included.
static void SetWindowFlags(BWindow* window, uint32 flags)
{
    if (window->SetFlags(flags) != B_OK && (flags & B_DIRECT_DEVICE_PIXELS))
        window->SetFlags(flags & ~B_DIRECT_DEVICE_PIXELS);
}

#if SUMMIT_MODERN_WEBKIT
// The page, or the largest part of it that scrolls when it does not itself.
#define SUMMIT_SCROLLER "(() => { const page = document.scrollingElement || document.documentElement;" \
    "let best = page; if (page.scrollHeight <= innerHeight + 1) { let area = 0;" \
    "for (let e = document.elementFromPoint(innerWidth / 2, innerHeight / 2); e; e = e.parentElement)" \
    "if (e.scrollHeight > e.clientHeight + 1 && /auto|scroll/.test(getComputedStyle(e).overflowY) && e.clientWidth * e.clientHeight > area)" \
    "{ best = e; area = e.clientWidth * e.clientHeight; } } best.scrollTo(best.scrollLeft, "
static const char* const kScrollTopScript = SUMMIT_SCROLLER "0); })()";
static const char* const kScrollBottomScript = SUMMIT_SCROLLER "best.scrollHeight); })()";
#endif

BrowserWindow::BrowserWindow(std::shared_ptr<SharedProfile> profile, std::string startURL,
    const BrowserWindowOptions& options
#if SUMMIT_MODERN_WEBKIT
    , std::shared_ptr<BWebKitContext> context, bool extensionsEnabled
#endif
    )
    : BrowserWindowBase(DefaultWindowFrame(options), "Summit", B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL,
          B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | DirectPresentFlags()),
#if SUMMIT_MODERN_WEBKIT
      fWebKitContext(std::move(context)),
#endif
      fShared(std::move(profile)), fKey(options.key), fPrivate(options.privateBrowsing || options.tor), fTor(options.tor), fStartURL(std::move(startURL))
{
#if SUMMIT_MODERN_WEBKIT
#if SUMMIT_AIROS
    if (Flags() & kNoDirectConnection)
        SetFlags(Flags() & ~kNoDirectConnection);
#endif
    if (options.tor && !options.torState.empty()) fTorState = nlohmann::json::parse(options.torState, nullptr, false);
#endif
#if SUMMIT_MODERN_WEBKIT
    // In a private window only extensions allowed there show (the engine
    // leaves the others out).
    fExtensionsEnabled = extensionsEnabled;
    fPopup = options.popup || options.extensionPopup || options.smallWindow;
    fExtensionPopup = options.extensionPopup;
    fSmall = options.smallWindow;
    fOwnerSpace = options.ownerSpace;
    ReadSpaceLocks();
    // windows.create({focused: false}): shown behind the active window
    // (OpenTabsForCommand lets it take the focus again).
    if (!options.focused) SetFlags(Flags() | B_AVOID_FOCUS);
#endif
    SetPrivateWindow(this, fPrivate);
#if SUMMIT_MODERN_WEBKIT
    CountPrivateWindow(true);
#endif
    SetTorWindow(this, fTor);
    ++sOpenWindows;
    {
        std::lock_guard lock(sWindowListLock);
        WindowEntry entry { BMessenger(this), fKey, "Summit", fPrivate };
#if SUMMIT_MODERN_WEBKIT
        entry.tor = fTor;
        entry.takesTabs = !fPopup && fWebApp.empty();
#endif
        sWindowList.push_back(std::move(entry));
    }
#if SUMMIT_MODERN_WEBKIT
    McpRegisterWindow({BMessenger(this), fKey, fPrivate});
#endif
    fShared->AddListener(BMessenger(this));
    fProtocolHandlers = std::make_unique<ProtocolHandlers>(fShared, fPrivate,
        [this](int64 id, const std::string& source) {
            if (IsClosing()) return false;
            const auto* tab = ActiveTab();
            return !id ? source.empty() : tab && tab->id == id && tab->url == source;
        }, [this](const std::string& url) {
            const auto* tab = ActiveTab();
            if (!tab) { CreateTab(url); return; }
            Navigate(url);
        },
        [this](const std::string& error) { ShowError(error); });
    AddHandler(fProtocolHandlers.get());
#if SUMMIT_MODERN_WEBKIT
    // A web app's window shows only its pages (#75).
    if (!options.webApp.empty()) {
        fShared->Read([&](const Profile& profile) {
            if (const auto* app = profile.FindWebApp(options.webApp)) {
                fWebApp = app->id;
                fWebAppScope = app->scope;
                fWebAppName = app->name;
            }
            return 0;
        });
    }
#endif
#if SUMMIT_MODERN_WEBKIT
    // The bookmarks to compare the first change with.
    ReportBookmarkChanges();
    // Memory is checked by the application, once for all windows (#621):
    // kCheckMemory comes when it is short (MemoryIsShort()).
#endif
    std::tie(fBookmarksBarVisible, fInterfaceStyle, fVerticalTabs, fVerticalTabsCollapsed) = fShared->Read([](const Profile& profile) {
        return std::make_tuple(profile.showBookmarksBar, profile.interfaceStyle, profile.verticalTabs, profile.verticalTabsCollapsed);
    });
    fVerticalTabsWidth = fShared->Read([](const Profile& profile) { return profile.verticalTabsWidth; });
    fAddressInSidebar = fShared->Read([](const Profile& profile) { return profile.addressInSidebar; });
    fSidebarRight = fShared->Read([](const Profile& profile) { return profile.sidebarSide == "right"; });
    // A private window shows icons it already knows but writes none.
    fFavicons = std::make_unique<FaviconCache>(fShared->Path().parent_path() / "Favicons", !fPrivate);
#if SUMMIT_MODERN_WEBKIT
    // Followed feeds are fetched while any window is open (#335).
    FeedService::For(fShared->Path().parent_path()).AddListener(BMessenger(this));
#endif
    auto* menu = new BMenuBar("menu");
    fDesktopMenu = menu;
    auto* file = new BMenu("File");
    AddItem(file, "New window", kNewWindow, 'N');
    AddItem(file, "New private window", kNewPrivateWindow, 'N', B_SHIFT_KEY);
#if SUMMIT_MODERN_WEBKIT
    // Brave's Private Window with Tor (#330).
    AddItem(file, "New private window with Tor", kNewTorWindow, 'N', B_SHIFT_KEY | B_OPTION_KEY);
    if (fTor) AddItem(file, "New Tor connection for this site", kNewTorCircuit, 'U', B_SHIFT_KEY);
#endif
#if SUMMIT_MODERN_WEBKIT
    // Browser profiles (#157).
    if (fWebApp.empty()) AddProfileMenu(file);
#endif
    AddItem(file, "New tab", kNewTab, 'T');
#if SUMMIT_MODERN_WEBKIT
    // Firefox's containers: filled with them when the menus open.
    if (!fPrivate && fWebApp.empty()) {
        fContainerMenu = new BMenu("New container tab");
        file->AddItem(fContainerMenu);
    }
    // Only main windows show live folders (#737).
    if (fWebApp.empty()) {
        auto* liveFolder = new BMenuItem("New live folder…", new BMessage(kNewLiveFolder));
        liveFolder->SetEnabled(!fPrivate && !fPopup);
        file->AddItem(liveFolder);
    }
#endif
    AddItem(file, "Open file…", kOpenFile, 'O');
#if SUMMIT_MODERN_WEBKIT
    file->AddSeparatorItem();
    // Not in a Tor window: installing fetches the manifest and icons over
    // the profile's network.
    if (fWebApp.empty() && !fTor) AddItem(file, "Install as app…", kInstallWebApp);
    else AddItem(file, "Open in Summit", kOpenInBrowser);
    if (fWebApp.empty()) {
        if (fSmall) {
            AddItem(file, "Open in main window", kSmallWindow, 'N', B_OPTION_KEY);
            if (!fPrivate && !fTor) file->AddItem(fOpenInSpaceMenu = new BMenu("Open in space"));
        } else {
            AddItem(file, "New small window", kNewSmallWindow, 'N', B_OPTION_KEY);
            AddItem(file, "Open in small window", kSmallWindow);
        }
    }
    AddItem(file, "Save page as…", kSavePage, 'S');
    AddItem(file, "Share…", kSharePage);
    AddItem(file, "E-mail page address", kEmailPage);
    fSendPageMenu = new BMenu("Send page to device");
    fSendPageMenu->SetEnabled(false);
    file->AddItem(fSendPageMenu);
    AddItem(file, "Save as PDF…", kSaveAsPDF, 'S', B_SHIFT_KEY);
    auto* capture = new BMenu("Capture page");
    AddItem(capture, "Capture visible page", kCaptureVisible);
    AddItem(capture, "Capture full page", kCapturePage);
    AddItem(capture, "Capture area", kCaptureArea);
    file->AddItem(capture);
    AddItem(file, "Page setup…", kPageSetup);
    AddItem(file, "Print…", kPrint, 'P');
#endif
    file->AddSeparatorItem();
    AddItem(file, "Import bookmarks and history…", kImportBookmarks);
    AddItem(file, "Import from another browser…", kImportFromBrowser);
    AddItem(file, "Export bookmarks…", kExportBookmarks);
#if SUMMIT_MODERN_WEBKIT
    if (!fPrivate && !fSmall && fWebApp.empty()) AddItem(file, "Export spaces…", kExportSpaces);
#endif
    file->AddSeparatorItem();
    AddItem(file, "Close window", kCloseWindow, 'W', B_SHIFT_KEY);
    AddItem(file, "Close tab", kCloseTab, 'W');
    AddItem(file, "Reopen closed tab", kReopenTab, 'T', B_SHIFT_KEY);
    file->AddSeparatorItem();
    AddItem(file, "About Summit", B_ABOUT_REQUESTED);
#if SUMMIT_MODERN_WEBKIT
    AddItem(file, "Check for updates…", kCheckForUpdates);
    // First-run setup again (#647).
    AddItem(file, "Run setup again…", kShowFirstRun);
#endif
    file->AddSeparatorItem();
    AddItem(file, "Quit", B_QUIT_REQUESTED, 'Q');
    // Quit ends the application, with every window.
    file->FindItem(B_QUIT_REQUESTED)->SetTarget(be_app);
    menu->AddItem(file);
    auto* edit = new BMenu("Edit");
    AddItem(edit, "Undo", B_UNDO, 'Z');
    AddItem(edit, "Redo", B_REDO, 'Z', B_SHIFT_KEY);
    edit->AddSeparatorItem();
    AddItem(edit, "Cut", B_CUT, 'X');
    AddItem(edit, "Copy", B_COPY, 'C');
#if SUMMIT_MODERN_WEBKIT
    // The page's address without its tracking parameters (#324). Not
    // Command+Shift+L, with which Bitwarden fills a login (#1045), and with
    // Option too L is the screen reader's (#1099).
    AddItem(edit, "Copy clean link", kCopyCleanLink, 'U', B_OPTION_KEY | B_SHIFT_KEY);
    // Copy Address and Copy as Markdown (#644): Command+Shift+C selects an
    // element in the page here (View menu), so Option joins in.
    AddItem(edit, "Copy address", kCopyAddress, 'C', B_OPTION_KEY);
    AddItem(edit, "Copy as Markdown", kCopyMarkdown, 'C', B_OPTION_KEY | B_SHIFT_KEY);
    AddItem(edit, "Copy link with highlight", kCopyLinkWithHighlight);
#endif
    AddItem(edit, "Paste", B_PASTE, 'V');
#if SUMMIT_MODERN_WEBKIT && defined(B_WEBKIT_HAS_FORCE_PASTE)
    // Into a field whose page refuses pasting (#638): typed, not pasted.
    AddItem(edit, "Force paste", B_WEBKIT_FORCE_PASTE);
#endif
    AddItem(edit, "Select all", B_SELECT_ALL, 'A');
    edit->AddSeparatorItem();
    AddItem(edit, "Find in page…", kFind, 'F');
    AddItem(edit, "Find next", kFindNext, 'G');
    AddItem(edit, "Find previous", kFindPrevious, 'G', B_SHIFT_KEY);
#if SUMMIT_MODERN_WEBKIT
    AddItem(edit, "Find and replace…", kFindReplace, 'F', B_SHIFT_KEY | B_OPTION_KEY);
    AddItem(edit, "Use selection for find", kFindSelection, 'E');
    AddItem(edit, "Jump to selection", kJumpToSelection, 'J', B_SHIFT_KEY);
    edit->AddSeparatorItem();
    fSpellingItem = new BMenuItem("Check spelling while typing", new BMessage(kToggleSpellChecking));
    edit->AddItem(fSpellingItem);
    auto* speech = new BMenu("Speech");
    AddItem(speech, "Start speaking", kStartSpeaking);
    AddItem(speech, "Stop speaking", kStopSpeaking);
    edit->AddItem(speech);
#endif
    edit->AddSeparatorItem();
#if SUMMIT_MODERN_WEBKIT
    AddItem(edit, "Add search engine…", kAddSearchEngine);
#endif
    AddItem(edit, "Settings…", kShowPreferences, ',');
    menu->AddItem(edit);
    // In View: what the window shows, the page's loading, zoom, what the
    // page looks like and plays; aids and developer tools in menus of their
    // own (#1049).
    auto* view = new BMenu("View");
    fBookmarksBarItem = new BMenuItem("Hide bookmarks bar", new BMessage(kToggleBookmarksBar), 'B', B_SHIFT_KEY);
    view->AddItem(fBookmarksBarItem);
#if SUMMIT_MODERN_WEBKIT
    fVerticalTabsItem = new BMenuItem("Vertical tabs", new BMessage(kToggleVerticalTabs), 'V', B_OPTION_KEY);
    fCollapseTabsItem = new BMenuItem("Collapse sidebar", new BMessage(kCollapseVerticalTabs), 'B', B_OPTION_KEY);
    view->AddItem(fVerticalTabsItem);
    view->AddItem(fCollapseTabsItem);
    fSidebarRightItem = new BMenuItem("Sidebar on the right", new BMessage(kSidebarSide));
    view->AddItem(fSidebarRightItem);
    // Spaces (#629): filled by RefreshSpacesMenu.
    fSpacesMenu = new BMenu("Spaces");
    view->AddItem(fSpacesMenu);
    // Extensions' sidebars (Firefox's sidebar_action), listed when opened.
    if (!fPrivate && !fPopup) view->AddItem(new SidebarMenu(fShared, [this] { return fSidebarExtension; },
        [this](const std::string& extension) -> std::shared_ptr<const BBitmap> {
            // The menu opens with the window locked.
            auto found = fSidebarIcons.find(extension);
            if (found == fSidebarIcons.end() || found->second.size() != 16 * 16 * 4) return nullptr;
            auto bitmap = std::make_shared<BBitmap>(BRect(0, 0, 15, 15), B_RGBA32);
            if (bitmap->InitCheck() != B_OK) return nullptr;
            for (int row = 0; row < 16; ++row)
                std::memcpy(static_cast<uint8*>(bitmap->Bits()) + row * bitmap->BytesPerRow(), found->second.data() + row * 64, 64);
            return bitmap;
        }));
    // #630: Command-Shift-S is Save as PDF; Command-Shift-F as in Orion.
    fCompactItem = new BMenuItem("Compact mode", new BMessage(kToggleCompactMode), 'S', B_SHIFT_KEY | B_OPTION_KEY);
    fFocusItem = new BMenuItem("Focus mode", new BMessage(kToggleFocusMode), 'F', B_SHIFT_KEY);
    view->AddItem(fCompactItem);
    view->AddItem(fFocusItem);
#endif
    view->AddSeparatorItem();
    AddItem(view, "Focus address", kFocusAddress, 'L');
    AddItem(view, "Reload", kReload, 'R');
    AddItem(view, "Stop", kStopLoading, 0);
    AddItem(view, "Home", kHome, 'H', B_SHIFT_KEY);
    view->AddSeparatorItem();
    AddItem(view, "Zoom in", kZoomIn, '+');
    AddItem(view, "Zoom out", kZoomOut, '-');
    AddItem(view, "Actual size", kZoomReset, '0');
    fZoomTextOnlyItem = new BMenuItem("Zoom text only", new BMessage(kToggleZoomTextOnly));
    view->AddItem(fZoomTextOnlyItem);
    // '+' is Shift-= on most keyboards, and shortcuts match their modifiers exactly.
    AddShortcut('+', B_SHIFT_KEY, new BMessage(kZoomIn));
    AddShortcut('=', 0, new BMessage(kZoomIn));
#if SUMMIT_MODERN_WEBKIT
    view->AddSeparatorItem();
    view->AddItem(fReaderLookMenu = new BMenu("Reader appearance"));
    view->AddItem(fDarkPagesItem = new BMenuItem("Dark pages", new BMessage(kToggleDarkPages)));
    view->AddItem(fDarkSiteItem = new BMenuItem("Dark page on this site", new BMessage(kToggleDarkSite)));
    // This site's look (#637).
    if (!fPopup) view->AddItem(new BMenuItem("Page tweaks…", new BMessage(kTogglePageTweaks)));
    auto* translation = new BMessage(kTranslatePage);
    translation->AddBool("offer", true);
    view->AddItem(new BMenuItem("Translate page…", translation));
    view->AddItem(new BMenuItem("Translate text…", new BMessage(kShowTranslateWindow)));
    view->AddSeparatorItem();
    AddItem(view, "Media controls", kMediaMenu);
    AddItem(view, "Picture in picture", kPictureInPicture, 'P', B_SHIFT_KEY);
    view->AddItem(fAutoPipItem = new BMenuItem("Automatic picture in picture on this site", new BMessage(kToggleAutoPip)));
    view->AddSeparatorItem();
    auto* aids = new BMenu("Accessibility");
    // F7, as in Firefox and Chrome; a menu shortcut cannot be a function key.
    fCaretBrowsingItem = new BMenuItem("Caret browsing (F7)", new BMessage(kToggleCaretBrowsing));
    fAids = ReadAccessibilityAids(*fShared, fPrivate);
    ReadTabPreferences();
    ReadLookPreferences();
    ReadReaderLook();
    fAppliedTweaks = WantedPageTweaks();
    fCaretBrowsingItem->SetMarked(fAids.caretBrowsing);
    aids->AddItem(fCaretBrowsingItem);
    // Pages' prefers-reduced-motion and prefers-contrast media queries.
    fReducedMotionItem = new BMenuItem("Reduce motion", new BMessage(kToggleReducedMotion));
    fReducedMotionItem->SetMarked(fAids.reduceMotion);
    aids->AddItem(fReducedMotionItem);
    fIncreasedContrastItem = new BMenuItem("Increase contrast", new BMessage(kToggleIncreasedContrast));
    fIncreasedContrastItem->SetMarked(fAids.increaseContrast);
    aids->AddItem(fIncreasedContrastItem);
    fOverrideColorsItem = new BMenuItem("Override page colors", new BMessage(kToggleOverrideColors));
    fOverrideColorsItem->SetMarked(fAids.overrideColors);
    aids->AddItem(fOverrideColorsItem);
    view->AddItem(aids);
    auto* developer = new BMenu("Developer");
    AddItem(developer, "View page source", kViewPageSource, 'U');
    AddItem(developer, "Developer tools", kShowDeveloperTools, 'I', B_SHIFT_KEY);
    auto* pick = new BMessage(kShowDeveloperTools);
    pick->AddString("panel", "elements");
    pick->AddBool("pick", true);
    developer->AddItem(new BMenuItem("Select element in page", pick, 'C', B_SHIFT_KEY));
    // Safari's Command-Option-R is the screen reader's (#1099); Command-Shift-M is Chrome's and Firefox's.
    fResponsiveItem = new BMenuItem("Enter responsive design mode", new BMessage(kResponsiveDesign), 'R', B_SHIFT_KEY | B_OPTION_KEY);
    developer->AddItem(fResponsiveItem);
    AddShortcut('M', B_SHIFT_KEY, new BMessage(kResponsiveDesign));
    view->AddItem(developer);
#endif
    menu->AddItem(view);
    fHistoryMenu = new BMenu("History");
#if SUMMIT_MODERN_WEBKIT
    // The tab's earlier and later pages, as the toolbar buttons' menus show
    // them (#151); Command-[ and Command-] still go one page.
    fBackMenu = new BMenu("Back");
    fForwardMenu = new BMenu("Forward");
    fHistoryMenu->AddItem(fBackMenu);
    fHistoryMenu->AddItem(fForwardMenu);
    AddShortcut('[', 0, new BMessage(kBack));
    AddShortcut(']', 0, new BMessage(kForward));
#else
    AddItem(fHistoryMenu, "Back", kBack, '[');
    AddItem(fHistoryMenu, "Forward", kForward, ']');
#endif
    AddItem(fHistoryMenu, "Home", kHome);
    fHistoryMenu->AddSeparatorItem();
    AddItem(fHistoryMenu, "Show history", kShowHistory, 'Y');
    AddItem(fHistoryMenu, "Show privacy report", kShowPrivacyReport);
    AddItem(fHistoryMenu, "Clear history…", kClearHistory);
#if SUMMIT_MODERN_WEBKIT
    // Tabs "Close tabs not used for" closed (#633), filled when the menus are.
    fReopenWindowItem = new BMenuItem("Reopen closed window", new BMessage(kReopenClosedWindow));
    fReopenWindowItem->SetEnabled(false);
    fHistoryMenu->AddItem(fReopenWindowItem);
    fRecentlyCleanedMenu = new BMenu("Recently cleaned");
    fHistoryMenu->AddItem(fRecentlyCleanedMenu);
    fDeviceTabsMenu = new BMenu("Tabs from other devices");
    fHistoryMenu->AddItem(fDeviceTabsMenu);
#endif
    fHistoryMenuFixed = fHistoryMenu->CountItems();
    menu->AddItem(fHistoryMenu);
    fBookmarksMenu = new BMenu("Bookmarks");
    AddItem(fBookmarksMenu, "Bookmark this page", kBookmark, 'D');
    AddItem(fBookmarksMenu, "Add to bookmarks bar", kAddToBookmarksBar, 'D', B_SHIFT_KEY);
    fEditBookmarkItem = new BMenuItem("Edit bookmark…", new BMessage(kEditBookmark));
    fBookmarksMenu->AddItem(fEditBookmarkItem);
    fRemoveBookmarkItem = new BMenuItem("Remove bookmark", new BMessage(kRemoveBookmark));
    fBookmarksMenu->AddItem(fRemoveBookmarkItem);
    fBookmarksMenu->AddSeparatorItem();
    AddItem(fBookmarksMenu, "New folder…", kNewBookmarkFolder);
    AddItem(fBookmarksMenu, "Show all bookmarks", kShowBookmarks, 'B');
#if SUMMIT_MODERN_WEBKIT
    // Reading List (#156). Safari's Command-Shift-D is Add to Bookmarks Bar
    // here, and Command-Option-D is the screen reader's (#1099).
    fBookmarksMenu->AddSeparatorItem();
    AddItem(fBookmarksMenu, "Add to reading list", kAddToReadingList, 'A', B_SHIFT_KEY);
    fReadingListMenu = new BMenu("Reading list");
    fReadingListMenu->AddItem(new BMenuItem("Show reading list", new BMessage(kShowReadingList)));
    fReadingListMenuFixed = fReadingListMenu->CountItems();
    fBookmarksMenu->AddItem(fReadingListMenu);
    // Feeds (#335).
    AddItem(fBookmarksMenu, "Show feeds", kShowFeeds);
#endif
    fBookmarksMenuFixed = fBookmarksMenu->CountItems();
    menu->AddItem(fBookmarksMenu);
    fWindowMenu = new BMenu("Window");
    AddItem(fWindowMenu, "Next tab", kNextTab);
    AddItem(fWindowMenu, "Previous tab", kPreviousTab);
    AddItem(fWindowMenu, "Move tab to new window", kMoveTabToNewWindow);
#if SUMMIT_MODERN_WEBKIT
    if (fWebApp.empty()) {
        fMoveTabMenu = new BMenu("Move tab to window");
        fWindowMenu->AddItem(new BMenuItem(fMoveTabMenu));
        AddItem(fWindowMenu, "Merge all windows", kMergeWindows);
    }
    // Names, icons, sorting into groups and undoing changes (#712, #723, #724).
    if (fWebApp.empty()) {
        AddItem(fWindowMenu, "Rename tab…", kRenameTab);
        AddItem(fWindowMenu, "Change tab icon…", kChangeTabIcon);
        AddItem(fWindowMenu, "Show tab details", kShowTabCard);
        AddItem(fWindowMenu, "Tidy tabs", kTidyTabs);
        AddItem(fWindowMenu, "Undo tab change", kUndoTabChange);
        AddItem(fWindowMenu, "Redo tab change", kRedoTabChange);
        fWindowMenu->AddSeparatorItem();
    }
#endif
    AddItem(fWindowMenu, "Lock private windows", kLockPrivateWindows);
#if SUMMIT_MODERN_WEBKIT
    // Tab tiling (#336): for the selected tab (RefreshTilingMenu).
    fTilingMenu = new BMenu("Tiling");
    auto tiling = [this](const char* label, const char* action, char key = 0, uint32 modifiers = 0, const char* arrangement = nullptr) {
        auto* message = new BMessage(kTileCommand);
        message->AddString("action", action);
        if (arrangement) message->AddString("arrangement", arrangement);
        fTilingMenu->AddItem(new BMenuItem(label, message, key, modifiers));
    };
    tiling("Tile with previous tab", "previous");
    tiling("Untile", "untile-all");
    fTilingMenu->AddSeparatorItem();
    tiling("Side by side", "arrange", 0, 0, "side-by-side");
    tiling("Stacked", "arrange", 0, 0, "stacked");
    tiling("Grid", "arrange", 0, 0, "grid");
    tiling("Follower mode", "follower");
    fTilingMenu->AddSeparatorItem();
    tiling("Next tile", "next-tile", ']', B_OPTION_KEY);
    tiling("Previous tile", "previous-tile", '[', B_OPTION_KEY);
    fWindowMenu->AddItem(fTilingMenu);
#endif
    fWindowMenu->AddSeparatorItem();
#if SUMMIT_MODERN_WEBKIT
    AddItem(fWindowMenu, "Downloads", kToggleDownloadsPanel, 'J');
    AddItem(fWindowMenu, "Show Downloads folder", kShowDownloads);
    // #640: also Shift+Esc (DispatchMessage), as in Chrome.
    AddItem(fWindowMenu, "Task manager", kShowTaskManager);
#else
    AddItem(fWindowMenu, "Downloads", kShowDownloads, 'J');
#endif
#if SUMMIT_MODERN_WEBKIT
    auto* extensions = new BMenuItem("Extensions…", new BMessage(kShowExtensions));
    extensions->SetEnabled(extensionsEnabled);
    fWindowMenu->AddItem(extensions);
#endif
    fWindowMenuFixed = fWindowMenu->CountItems();
    menu->AddItem(fWindowMenu);

    fToolbar = new BGroupView(B_HORIZONTAL, 4);
    auto* homeButton = fHomeButton = new ToolButton("home", "Home", Icon::Home, kHome);
    fBack = new ToolButton("back", "Back", Icon::Back, kBack);
    fForward = new ToolButton("forward", "Forward", Icon::Forward, kForward);
#if SUMMIT_MODERN_WEBKIT
    // A secondary click or a long press lists the tab's history (#151).
    BMessage backMenu(kBackForwardMenu), forwardMenu(kBackForwardMenu);
    backMenu.AddBool("forward", false);
    forwardMenu.AddBool("forward", true);
    fBack->SetMenuMessage(backMenu);
    fForward->SetMenuMessage(forwardMenu);
    fBack->SetOpensTab();
    fForward->SetOpensTab();
#endif
    fReload = new ToolButton("reload", "Reload / stop", Icon::Reload, kReloadOrStop);
#if SUMMIT_MODERN_WEBKIT
    fReload->SetOpensTab();
#endif
    fAddress = new AddressControl;
    fAddress->SetExplicitMinSize(BSize(fPopup ? 120 : 240, Scaled(30)));
    static_cast<AddressControl*>(fAddress)->SetKeyHandler([this](char key) { return AddressKey(key); });
    fSuggestions = std::make_unique<AddressSuggestions>(this);
    fZoomButton = new ZoomButton;
#if SUMMIT_MODERN_WEBKIT
    auto* downloadsButton = fDownloadsButton = new DownloadsButton;
#else
    auto* downloadsButton = new ToolButton("downloads", "Open Downloads", Icon::Downloads, kShowDownloads);
#endif
    fBookmarkButton = new ToolButton("bookmark", "Bookmark this page", Icon::Bookmark, kBookmarkButton);
#if SUMMIT_MODERN_WEBKIT
    fExtensionActions = new BGroupView("extension-actions", B_HORIZONTAL, 2);
    fPageActions = new BGroupView("page-actions", B_HORIZONTAL, 2);
    fCertificateButton = static_cast<AddressControl*>(fAddress)->CertificateButton();
    fShieldButton = static_cast<AddressControl*>(fAddress)->Shield();
#endif
    fTabStrip = new TabStripView();
#if SUMMIT_MODERN_WEBKIT
    fTabStrip->SetHoverCards(fTabPrefs.hoverCards);
#endif
    fProgress = new ProgressLine();
    fBookmarksBar = new BookmarksBar();
    fBookmarksBar->SetMenusCancelled(&fMenusCancelled);
    fTabStrip->SetMenusCancelled(&fMenusCancelled);
#if SUMMIT_MODERN_WEBKIT
    auto actionRow = [](const char* name, BView* content, BGroupView*& actions) {
        auto* row = new BGroupView(name, B_HORIZONTAL, 0);
        actions = new BGroupView("extension-buttons", B_HORIZONTAL, 2);
        BLayoutBuilder::Group<>(row).Add(content, 1).Add(actions, 0);
        actions->Hide();
        return row;
    };
    fTabRow = actionRow("tab-row", fTabStrip, fTabActions);
    // Media and calls across this window, including the selected tab.
    fMediaButton = new ToolButton("media", "Media controls", Icon::Media, kMediaMenu);
    static_cast<BGroupLayout*>(fTabRow->GetLayout())->AddView(1, fMediaButton, 0);
    fMediaButton->Hide();
    fLiveFolders = new LiveFoldersView(fShared, [this] { return OrdinaryPage(); });
    static_cast<BGroupLayout*>(fTabRow->GetLayout())->AddView(1, fLiveFolders, 0);
    fAddressRow = new SidebarTop("address-row", fTabStrip);
    fTabStrip->SetTop(fAddressRow);
    fAddressRow->GroupLayout()->SetInsets(Scaled(4), Scaled(4), Scaled(4), Scaled(4));
    fAddressExtras = new BGroupView("address-extras", B_HORIZONTAL, Scaled(3));
    fExtensionRow = new BGroupView("address-extensions", B_HORIZONTAL, 0);
    for (auto* line : {fAddressExtras, fExtensionRow}) {
        // Cut off, rather than making the sidebar wider.
        line->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
        line->GroupLayout()->AddItem(BSpaceLayoutItem::CreateGlue());
        fAddressRow->GroupLayout()->AddView(line, 0);
    }
    static_cast<BGroupLayout*>(fTabRow->GetLayout())->AddView(0, fAddressRow, 0);
    fAddressRow->Hide();
    fBookmarksRow = actionRow("bookmarks-row", fBookmarksBar, fBookmarkActions);
#else
    fTabRow = fTabStrip;
    fBookmarksRow = fBookmarksBar;
#endif
#if SUMMIT_MODERN_WEBKIT
    // Tiled tabs (#336) share the page area, whose gaps between them it draws
    // and lets be dragged.
    fPages = new TilePages({
        [this] { return TileSplittersOnScreen(); },
        [this](const TileSplitter& splitter, float position, bool done) { MoveTileSplitterOnScreen(splitter, position, done); },
        [this] { return FocusedTileFrame(); },
        [this](const TileSplitter& splitter) { EqualizeTilesOnScreen(splitter); },
    });
#else
    fPages = new BView("pages", 0);
#endif
#if SUMMIT_MODERN_WEBKIT
    // Pages in Responsive Design Mode are laid out at their device's size (#155).
    fCards = new PageCards([this](BView* view) { return ResponsivePageSize(view); }, [this](BSize shown) {
        // Said by the bar after this layout pass.
        BMessage message(kResponsiveShown);
        message.AddFloat("width", shown.width);
        message.AddFloat("height", shown.height);
        PostMessage(&message);
    });
    static_cast<PageCards*>(fCards)->SetTiles([this](BRect area) { return TileCardFrames(area); });
#else
    fCards = new BCardLayout();
#endif
    fPages->SetLayout(fCards);
    fPages->SetExplicitMinSize(fPopup ? BSize(160, 100) : BSize(320, 200));
    fFindBar = new BGroupView(B_HORIZONTAL, B_USE_HALF_ITEM_SPACING);
    fFindText = new BTextControl("find", "Find:", "", new BMessage(kFindNext));
    BLayoutBuilder::Group<>(fFindBar).SetInsets(B_USE_SMALL_SPACING, B_USE_HALF_ITEM_SPACING, B_USE_SMALL_SPACING, B_USE_HALF_ITEM_SPACING)
        .Add(fFindText).Add(new BButton("previous", "Previous", new BMessage(kFindPrevious)))
        .Add(new BButton("next", "Next", new BMessage(kFindNext)))
        .Add(new BButton("done", "Done", new BMessage(kCloseFind)));
    fFindBar->Hide();
    fStatus = new BStringView("status", "Ready");
    font_height statusFont;
    be_plain_font->GetHeight(&statusFont);
    const float statusHeight = std::max(21.0f, std::ceil(statusFont.ascent + statusFont.descent) + 6);
    fStatus->SetExplicitMinSize(BSize(150, statusHeight));
    fStatus->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, statusHeight));
    fStatus->SetTruncation(B_TRUNCATE_MIDDLE);
    fStatusProgress = new BStatusBar("page-progress");
    fStatusProgress->SetExplicitMinSize(BSize(120, B_SIZE_UNSET));
    fStatusProgress->SetExplicitMaxSize(BSize(160, statusHeight));
    fStatusProgress->SetBarHeight(Scaled(10));
    fStatusProgress->SetMaxValue(1.0f);
    auto* statusLine = new BGroupView(B_HORIZONTAL, 8);
    BLayoutBuilder::Group<>(statusLine).SetInsets(4, 0, 4, 0).Add(fStatus, 1).Add(fStatusProgress);
    fStatusProgress->Hide();
#if SUMMIT_MODERN_WEBKIT
    fNoticeBar = new NoticeBar();
    fPreviewBar = new BGroupView(B_HORIZONTAL, B_USE_DEFAULT_SPACING);
    fPreviewSite = new BStringView("preview-site", "Preview");
    fPreviewSite->SetExplicitMinSize(BSize(50, B_SIZE_UNSET));
    fPreviewSite->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fPreviewSite->SetTruncation(B_TRUNCATE_MIDDLE);
    fKeepPreview = new BButton("preview-keep", "Open as tab", nullptr);
    // #645: the live page as a tile beside the tab it came from.
    fSplitPreview = new BButton("preview-split", "Split", nullptr);
    fSplitPreview->SetToolTip("Show the page beside this tab");
    fDismissPreview = new BButton("preview-close", "Close", nullptr);
    fDismissPreview->SetToolTip("Close preview (Escape)");
    BLayoutBuilder::Group<>(fPreviewBar).SetInsets(B_USE_DEFAULT_SPACING, B_USE_HALF_ITEM_SPACING,
            B_USE_DEFAULT_SPACING, B_USE_HALF_ITEM_SPACING)
        .Add(fPreviewSite, 1).Add(fKeepPreview).Add(fSplitPreview).Add(fDismissPreview);
    fPreviewBar->Hide();
    // An installed Summit started with --testing keeps the environment's
    // test switches (#411): every window says so until dismissed.
    if (const auto& switches = summit::testing::ActiveSwitches(); !switches.empty()) {
        std::string names;
        for (const auto& name : switches) names += (names.empty() ? "" : ", ") + name;
        fWindowNotice = "Summit was started for testing, with protections or control changed by: " + names + ".";
    }
    fResponsiveBar = new ResponsiveBar();
    fResponsiveBar->Hide();
    // The sidebar: its title and a close button over the extension's page.
    fSidebar = new BGroupView("sidebar", B_VERTICAL, 0);
    fSidebarTitle = new BStringView("sidebar-title", "");
    fSidebarTitle->SetFont(be_bold_font);
    fSidebarTitle->SetTruncation(B_TRUNCATE_END);
    fSidebarTitle->SetExplicitMinSize(BSize(60, B_SIZE_UNSET));
    fSidebarTitle->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    auto* closeSidebar = new BButton("sidebar-close", "×", new BMessage(kCloseSidebar));
    closeSidebar->SetToolTip("Close the sidebar");
    closeSidebar->SetFlat(true);
    BLayoutBuilder::Group<>(fSidebar)
        .AddGroup(B_HORIZONTAL, 4).SetInsets(8, 2, 2, 2).Add(fSidebarTitle, 1).Add(closeSidebar).End();
    fSidebar->SetExplicitMinSize(BSize(180, B_SIZE_UNSET));
    fSidebar->Hide();
#endif
    BLayoutBuilder::Group<>(this, B_VERTICAL, 0)
        .Add(menu).Add(fToolbar).Add(fBookmarksRow).Add(fTabRow).Add(fProgress)
#if SUMMIT_MODERN_WEBKIT
        .Add(fPreviewBar).Add(fNoticeBar).Add(fResponsiveBar)
#endif
#if SUMMIT_MODERN_WEBKIT
        .AddSplit(B_HORIZONTAL, 0, 1.0f).GetSplitView(&fTabSplit)
            .AddSplit(B_HORIZONTAL, 0, 1.0f).GetSplitView(&fContentSplit)
                .Add(fSidebar, 0.25f)
                .AddSplit(B_HORIZONTAL, 0, 0.75f).GetSplitView(&fSideSplit)
                    .AddSplit(B_VERTICAL, 0, 0.75f).GetSplitView(&fPageSplit)
                        .Add(fPages, 0.65f)
                        .Add(fDock = new DockSlot(), 0.35f)
                    .End()
                    .Add(fSideDock = new DockSlot(true), 0.4f)
                .End()
            .End()
        .End()
#else
        .Add(fPages, 1)
#endif
#if SUMMIT_MODERN_WEBKIT
        .Add(BuildReplaceBar())
#endif
        .Add(fFindBar).Add(statusLine);
    fLayout = static_cast<BGroupLayout*>(GetLayout());
    fStatusLine = statusLine;
    BuildMobileChrome();
#if SUMMIT_MODERN_WEBKIT
    fNoticeBar->Hide();
    fDock->Hide();
    fSideDock->Hide();
    fSplitterSize = fContentSplit->SplitterSize();
    UpdateSplitters();
#endif
#if SUMMIT_MODERN_WEBKIT
    fFullScreenNotice = new BStringView("fullscreen-notice", "");
    fFullScreenNotice->SetAlignment(B_ALIGN_CENTER);
    fFullScreenNotice->SetTruncation(B_TRUNCATE_MIDDLE);
    fFullScreenNotice->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
    // BStringView otherwise caps the layout at its text's preferred width.
    // Showing the notice must not shrink a fullscreen window to that width.
    fFullScreenNotice->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fFullScreenNotice->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
    fFullScreenNotice->SetHighUIColor(B_PANEL_TEXT_COLOR);
    fLayout->AddView(fFullScreenNotice);
    fFullScreenNotice->Hide();
#endif
    // Glue that only the Safari-like look shows (ApplyInterfaceStyle), to
    // centre the address field.
    auto glue = [] {
        auto* view = new BView("toolbar-glue", 0);
        view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
        view->SetExplicitMinSize(BSize(0, 0));
        view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
        return view;
    };
    BLayoutBuilder::Group<>(fToolbar)
        .SetInsets(8, 7, 8, 7)
        .Add(fBack).Add(fForward).Add(homeButton)
        .Add(glue())
        // The larger the text, the less of the room is left empty beside the field.
        .Add(fAddress, 3 * FontScale() * FontScale()).Add(fZoomButton).Add(fReload).Add(glue())
        .Add(fBookmarkButton)
        .Add(downloadsButton)
#if SUMMIT_MODERN_WEBKIT
        .Add(fExtensionActions)
#endif
        ;
#if SUMMIT_MODERN_WEBKIT
    fExtensionActions->Hide();
    // Page actions (#373) at the end of the address field, as Firefox's.
    fToolbar->GroupLayout()->AddView(fToolbar->GroupLayout()->IndexOfView(fAddress) + 1, fPageActions);
    fPageActions->Hide();
    // Page Tweaks (#637): the paintbrush after the address field.
    if (fWebApp.empty() && !fPopup) {
        fTweaksButton = new ToolButton("page-tweaks", "Page tweaks: this site's look", Icon::Tweaks, kTogglePageTweaks);
        fToolbar->GroupLayout()->AddView(fToolbar->GroupLayout()->IndexOfView(fAddress) + 1, fTweaksButton);
    }
    // The VPN button (#333), after the downloads button and before the
    // extensions' buttons.
    if (fWebApp.empty() && !fPopup) {
        fVpnButton = new VpnButton;
        fToolbar->GroupLayout()->AddView(fToolbar->GroupLayout()->IndexOfView(fExtensionActions), fVpnButton);
        fVpnButton->Hide();
        SetUpVpnButton();
    }
#endif
    fZoomButton->Hide();
#if SUMMIT_MODERN_WEBKIT
    if (fSmall) {
        homeButton->Hide();
        fOpenInMainButton = new BButton("open-in-main-window", "Open in main window", new BMessage(kSmallWindow));
        fToolbar->GroupLayout()->AddView(fOpenInMainButton);
        RefreshSmallWindowSpaces();
        fKeepAboveButton = new ToolButton("keep-above", "Keep above other windows", Icon::Pin, kKeepAbove);
        fToolbar->GroupLayout()->AddView(fKeepAboveButton);
        if (fShared->Read([](const Profile& profile) { return profile.smallWindowsAbove; })) SetKeptAbove(true);
    }
#endif
#if SUMMIT_MODERN_WEBKIT
    // Browser profiles (#157): the window's profile, while there are several.
    if (!fPrivate && fWebApp.empty()) {
        fProfileBadge = new ProfileBadge;
        BLayoutBuilder::Group<>(fToolbar).Add(fProfileBadge);
    }
    ShowProfile();
#endif
#if SUMMIT_MODERN_WEBKIT
    fStopAgent = new BButton("stop-agent", "Stop", nullptr);
    BLayoutBuilder::Group<>(fToolbar).Add(fStopAgent);
    fStopAgent->Hide();
    ShowRemoteControl();
    // Opened while a client is using Summit: the indicator lapses here too.
    PostMessage(kAgentTabsChanged);
#if SUMMIT_AIROS
    // A window opened behind others is never deactivated.
    PostMessage(kLookForCover);
#endif
#endif
    if (fPrivate) {
        BLayoutBuilder::Group<>(fToolbar).Add(new PrivateBadge(fTor));
        // Views that Summit does not draw itself take the private colours too.
        const auto colors = ChromeColorsFor(true, fTor);
        const rgb_color panel = colors.panel;
        for (BView* view : std::initializer_list<BView*>{fToolbar, fAddress, fAddressRow, fAddressExtras, fExtensionRow, statusLine, fStatus, fStatusProgress}) {
            view->SetViewColor(panel);
            view->SetLowColor(panel);
        }
        for (int32 i = 0; i < fToolbar->CountChildren(); ++i)
            if (auto* child = fToolbar->ChildAt(i); !std::strcmp(child->Name(), "toolbar-glue")) child->SetViewColor(panel);
        fStatus->SetHighColor(colors.text);
    }
    ShowSearchEngine();
    AddCommonFilter(new ZoomWheelFilter);
    AddCommonFilter(new AddressFocusFilter);
    ApplyInterfaceStyle();
    if (!fBookmarksBarVisible || !fWebApp.empty() || fPopup) {
        fBookmarksRow->Hide();
        fBookmarksBarItem->SetLabel("Show bookmarks bar");
    }
#if SUMMIT_MODERN_WEBKIT
    for (char number = '1'; number <= '9'; ++number) {
        auto* select = new BMessage(kSelectTabNumber);
        select->AddInt32("number", number - '0');
        AddShortcut(number, B_COMMAND_KEY, select);
    }
#endif
    AddShortcut(B_TAB, B_CONTROL_KEY, new BMessage(kNextTab));
    AddShortcut(B_TAB, B_CONTROL_KEY | B_SHIFT_KEY, new BMessage(kPreviousTab));
#if SUMMIT_MODERN_WEBKIT
    // The keys chosen in Preferences › Shortcuts (#642) on the menus; then
    // Summit's own shortcuts win over extensions' (the Keyboard Shortcuts
    // window says so); a full browser window has them all.
    ApplyShortcutSettings();
#endif
    // Pop-ups as small as pages make them (sign-in and share dialogs), web
    // apps as their pages need (#95); the rest room for the whole toolbar.
    // A pop-up's menu bar, toolbar and status line are clipped rather than
    // keeping it wider: their items alone need about 335 pixels (the status
    // line 288 while a page loads), and a page that asks for a 200-pixel
    // window (window.open features, resizeTo) has to get it (#183: a pop-up
    // resized to 200 pixels while its next page loads waits for outerWidth
    // to follow).
    if (fPopup) {
        for (BView* view : std::initializer_list<BView*>{menu, fToolbar, statusLine})
            view->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
        SetSizeLimits(200, 10000, 150, 10000);
    }
    else if (!fWebApp.empty()) SetSizeLimits(320, 10000, 240, 10000);
    else SetSizeLimits(760, 10000, 450, 10000);
#if SUMMIT_MODERN_WEBKIT
    DownloadList::Default().AddListener(BMessenger(this));
    RefreshDownloadsButton();
    {
        uint8 secret[16];
        std::ifstream random("/dev/urandom", std::ios::binary);
        if (!random.read(reinterpret_cast<char*>(secret), sizeof secret))
            for (auto& byte : secret) byte = uint8(std::rand() ^ system_time());
        for (uint8 byte : secret) {
            fStoreOfferToken += "0123456789abcdef"[byte >> 4];
            fStoreOfferToken += "0123456789abcdef"[byte & 15];
        }
    }
    if (std::string downloadsError; UsualDownloadFolder(downloadsError).empty()) ShowError(downloadsError);
#else
    BWebPage::SetDownloadListener(BMessenger(this));
#endif

#if SUMMIT_MODERN_WEBKIT
    // Compact Mode and Focus Mode (#630): the window's, from its session; a
    // new window takes the last choice, a web app's window its app's.
    if (!fMobile && !fPopup && !fExtensionPopup) {
        const bool restored = !options.session.tabs.empty() && options.urls.empty();
        fCompact = restored ? options.session.compact
            : fWebApp.empty() && fShared->Read([](const Profile& profile) { return profile.compactMode; });
        fFocus = restored ? options.session.focus : !fWebApp.empty() && fShared->Read([&](const Profile& profile) {
            const auto* app = profile.FindWebApp(fWebApp);
            return app && app->focusMode;
        });
        fCompactItem->SetMarked(fCompact);
        fFocusItem->SetMarked(fFocus);
        if (fCompact || fFocus) ConcealChrome();
    } else {
        fCompactItem->SetEnabled(false);
        fFocusItem->SetEnabled(false);
    }
    // Spaces (#629): the window's, from its session, before its tabs.
    RefreshSpaces();
    fSpace = ResolveSpace(fSpaceList, options.session.space).id;
    RefreshSpacesMenu();
    // The profile's pins (#1030), before the tabs that are theirs.
    fClosedPins.insert(options.session.closedPins.begin(), options.session.closedPins.end());
    RefreshPins();
#endif
    if (!options.empty) {
#if SUMMIT_MODERN_WEBKIT
        if (options.newPage) CreateTab(options.newPageURL, true, nullptr, -1, 0, 0, options.newPage, options.container);
        else
#endif
        if (!options.urls.empty()) for (const auto& url : options.urls)
#if SUMMIT_MODERN_WEBKIT
            CreateTab(url, true, nullptr, -1, 0, 0, 0, options.container);
#else
            CreateTab(url);
#endif
        else if (!options.session.tabs.empty()) {
#if SUMMIT_MODERN_WEBKIT
            fRestoringSession = true;
            // Its tab groups, with new identifiers. Extension pages are made
            // later (kCreateTabOnApp) at their place; they join theirs then.
            std::vector<int64> groupIDs, restoredIDs;
            for (const auto& group : options.session.groups) {
                groupIDs.push_back(NewTabGroupID());
                fTabGroups.push_back({groupIDs.back(), group.title, group.color.empty() ? "grey" : group.color, group.collapsed});
            }
            // A group in a group (#736); one that cannot be is at the top.
            for (size_t i = 0; i < groupIDs.size(); ++i)
                if (const uint32 parent = options.session.groups[i].parent; parent && parent <= groupIDs.size())
                    fTabGroups[fTabGroups.size() - groupIDs.size() + i].parent = groupIDs[parent - 1];
            std::vector<int64> folderIDs;
            if (!PinsOn()) for (const auto& folder : options.session.pinFolders) {
                folderIDs.push_back(NewPinFolderID());
                fPinFolders.push_back({folderIDs.back(), folder.title, folder.icon, folder.color});
            }
            if (PinsOn()) ReadPins();
            for (size_t i = 0; i < options.session.tabs.size(); ++i) {
                const auto& page = options.session.tabs[i];
                fRestoringTitle = page.title;
                uint32 container = i < options.session.containers.size() ? options.session.containers[i] : 0;
                // (An older version opened the pin without its container.)
                if (PinsOn() && i < options.session.pinned && i < options.session.pinIDs.size())
                    if (const auto pin = fPins.find(options.session.pinIDs[i]); pin != fPins.end())
                        container = ContainerOfPinTab(container, GoneContainer(container), pin->second, PinContainer(pin->first));
                // A web page whose container is missing keeps its number, and
                // is not loaded unasked (HoldPage).
                const uint32 missing = GoneContainer(container) && !WebActionURL(page.url).empty() ? container : 0;
                if (GoneContainer(container)) container = 0;
                const size_t before = fTabs.size();
                if (PinsOn() && i < options.session.pinned && i < options.session.pinIDs.size() && !options.session.pinIDs[i].empty()
                    && summit::IsExtensionPageURL(page.url)) fRestoredPins.push_back({ int32(before), options.session.pinIDs[i] });
                const uint32 group = i < options.session.tabGroups.size() ? options.session.tabGroups[i] : 0;
                fRestoringState = page.sessionState;
                CreateTab(page.url, false, nullptr, -1, 0, 0, 0, container);
                restoredIDs.push_back(fTabs.size() > before ? fTabs.back().id : 0);
                if (fTabs.size() > before) {
                    if (missing) fTabs.back().container = missing;
                    fTabs.back().name = page.tabName;
                    fTabs.back().icon = page.tabIcon;
                    if (page.byForgetting) fTabs.back().byForgetting.Begin();
                }
                if (fTabs.size() > before) fTabs.back().space = i < options.session.tabSpaces.size() ? options.session.tabSpaces[i] : "";
                if (group && group <= groupIDs.size()) {
                    if (fTabs.size() > before) fTabs.back().group = groupIDs[group - 1];
                    else fRestoredTabGroups.push_back({int32(before), groupIDs[group - 1]});
                }
            }
            fRestoringSession = false;
            fRestoringTitle.clear();
            for (size_t i = 0; i < std::min(options.session.pinned, restoredIDs.size()); ++i) {
                // A skipped page must never pass its pin destination to the next tab.
                if (auto* tab = FindTabByID(restoredIDs[i])) {
                    tab->pinned = true;
                    tab->pinTarget = options.session.PinTarget(i);
                    tab->pinTitle = options.session.PinTitle(i);
                    if (i < options.session.pinIDs.size()) tab->pinID = options.session.pinIDs[i];
                    if (i < options.session.pinFolderOf.size())
                        if (const uint32 folder = options.session.pinFolderOf[i]; folder && folder <= folderIDs.size()) tab->pinFolder = folderIDs[folder - 1];
                    fWebKitContext->SetBrowserTabPinned(tab->view, true);
                }
            }
            // Tabs of pins that are gone are ordinary ones (#1030).
            RefreshPins(true);
            // When each was last used (#633); unknown: now.
            for (size_t i = 0; i < std::min(options.session.lastUsed.size(), restoredIDs.size()); ++i)
                if (auto* tab = FindTabByID(restoredIDs[i]); tab && options.session.lastUsed[i] > 0)
                    tab->lastUsed = std::min(options.session.lastUsed[i], TabUseNow());
            // A group whose tabs are all extension pages still to come stays until they are.
            if (fRestoredTabGroups.empty()) NormalizeTabGroups();
            // Its tilings (#336), shown when one of their tabs is selected.
            RestoreTilings(options.session.tilings, restoredIDs);
            // Extensions' hidden tabs and the values they kept with the tabs
            // and the window (BrowserWindowExtensionTabs.cpp).
            for (const uint32 index : options.session.hiddenTabs)
                if (index < restoredIDs.size() && index != options.session.selected)
                    if (auto* hidden = FindTabByID(restoredIDs[index]); hidden && !hidden->pinned) hidden->hidden = true;
            for (size_t i = 0; i < std::min(options.session.tabValues.size(), restoredIDs.size()); ++i)
                if (auto* valued = FindTabByID(restoredIDs[i]); valued && !options.session.tabValues[i].empty()) {
                    valued->sessionValues = options.session.tabValues[i];
                    BMessage properties;
                    properties.AddString("session_values", valued->sessionValues.c_str());
                    fWebKitContext->SetBrowserTabProperties(valued->view, properties);
                }
            fWindowSessionValues = options.session.windowValues;
            if (!fWindowSessionValues.empty()) {
                BMessage properties;
                properties.AddString("session_values", fWindowSessionValues.c_str());
                fWebKitContext->SetBrowserWindowProperties(BMessenger(this), properties);
            }
            // Its sidebar, once its extension has loaded (#389).
            fRestoreSidebar = options.session.sidebar;
            RestoreSidebar();
#else
            for (const auto& page : options.session.tabs) CreateTab(page.url, false);
#endif
            fHoldPages = options.loadNone;
            if (!fTabs.empty()) SelectTab(fTabs[std::min(options.session.selected, fTabs.size() - 1)].id);
            fHoldPages = false;
        } else CreateTab(fPrivate ? NewTabAddress() : HomeAddress());
        // Invalid command-line or saved URLs (or home page) may all have been rejected.
        if (fTabs.empty()) CreateTab("summit:home");
    }
    RefreshBookmarks();
#if SUMMIT_MODERN_WEBKIT
    fShareReady = !fPrivate && !fTor && !fSmall && !fPopup && !fExtensionPopup && fWebApp.empty() && !fMobile;
    fSharePlaceholder = fTabPrefs.shareAcrossWindows && options.urls.empty() && options.session.tabs.empty() && !options.newPage && !options.empty;
    PublishSharedTabs();
    // Before it is shown: its pages are laid out once.
    if (options.session.maximized && !options.frame.IsValid() && !fMobile && !fSmall && !fPopup) BWindow::Zoom();
#endif
    // Saved again shortly after whatever changes it (ScheduleSessionSave).
    SaveSession();
    BMobileKit::PrepareWindow(this, [this](bool mobile) { SetMobileView(mobile); });
}
BrowserWindow::~BrowserWindow()
{
#if SUMMIT_MODERN_WEBKIT
    // Its tabs are gone: their sites may be forgotten (#328), and their
    // temporary containers removed (#634).
    ReportOpenSites(true);
    Containers::Shared().SetHeld(uint64(reinterpret_cast<uintptr_t>(this)), {});
    fClosedTemporaryTimer.reset();
#endif
    RemoveHandler(fProtocolHandlers.get());
    fProtocolHandlers.reset();
#if SUMMIT_MODERN_WEBKIT
    fTranslationTimer.reset();
    fTranslator.reset();
    FeedService::For(fShared->Path().parent_path()).RemoveListener(BMessenger(this));
    if (fFeedsImportPanel) fFeedsImportPanel.reset();
    if (fFeedsExportPanel) fFeedsExportPanel.reset();
    if (fTileDropWindow && fTileDropWindow->Lock()) fTileDropWindow->Quit();
    if (fAuthenticationPrompt.IsValid()) fAuthenticationPrompt.SendMessage(B_QUIT_REQUESTED);
    if (fPasskeyPrompt.IsValid()) fPasskeyPrompt.SendMessage(B_QUIT_REQUESTED);
    if (fPasskeyAutofill.IsValid()) fPasskeyAutofill.SendMessage(B_QUIT_REQUESTED);
    CloseAutoFill();
    BWebKitView::WindowDirectConnected(this, nullptr);
    // Without its daemon thread ~BDirectWindow would wait for ever.
    if (DirectDaemonLost()) {
        std::fprintf(stderr, "Summit: the window's direct daemon is gone; closing without it\n");
        summit::ReleaseDeadDirectConnection(*this);
    }
#endif
    SetPrivateWindow(this, false);
    fShared->RemoveListener(BMessenger(this));
#if SUMMIT_MODERN_WEBKIT
    fClosingWindow = true;
    QuitTabCards();
    QuitGroupPanel();
    QuitGestureLabel();
    QuitSearchButton();
    StopCapture();
    CountPrivateWindow(false);
    PublishOpenTabs();
    PublishMemorySaverTabs(fKey, BMessenger(), {});
#endif
    {
        std::lock_guard lock(sWindowListLock);
        std::erase_if(sWindowList, [this](const WindowEntry& entry) { return entry.key == fKey; });
#if SUMMIT_MODERN_WEBKIT
        McpUnregisterWindow(fKey);
#endif
    }
#if SUMMIT_MODERN_WEBKIT
    if (fExtensionMenuCancelled) *fExtensionMenuCancelled = true;
    if (fCertificateWindow.IsValid()) fCertificateWindow.SendMessage(B_QUIT_REQUESTED);
    DownloadList::Default().RemoveListener(BMessenger(this));
    if (fVpnButtonShown) VpnService::Default().RemoveListener(BMessenger(this));
    if (fMediaPanel.IsValid()) fMediaPanel.SendMessage(B_QUIT_REQUESTED);
    if (fCloseQuestion.IsValid()) fCloseQuestion.SendMessage(B_QUIT_REQUESTED);
    CloseDownloadsPanel(true);
    CloseShieldPanel(true);
    if (fTweaksPanel.LockTarget()) {
        BLooper* panel = nullptr;
        fTweaksPanel.Target(&panel);
        panel->Quit();
    }
    fWebKitContext->SetBrowserWindowTabs(BMessenger(this), { }, nullptr, false);
    SaveSession();
    fSaveTimer.reset();
    for (auto& tab : fTabs) {
        CloseDeveloperTools(tab, true);
        tab.view->RemoveSelf();
        delete tab.view;
    }
    fTabs.clear();
#endif
}
#if SUMMIT_MODERN_WEBKIT
BrowserWindow::Tab* BrowserWindow::FindTab(const BMessenger& view)
{
    if (!view.IsValid()) return nullptr;
    if (fPreviewPage && fPreviewPage->messenger == view) return &*fPreviewPage;
    for (auto& tab : fTabs) if (tab.messenger == view) return &tab;
    return nullptr;
}
#else
BrowserWindow::Tab* BrowserWindow::FindTab(BWebView* view)
{
    for (auto& tab : fTabs) if (tab.view == view) return &tab;
    return nullptr;
}
#endif
BrowserWindow::Tab* BrowserWindow::ActiveTab()
{
    return FindTabByID(fSelected);
}
// Posts the burst from its own thread: the window thread has to stay free to
// draw the frames whose pacing is being measured.
status_t BrowserWindow::RunScrollBurst(void* data)
{
    std::unique_ptr<ScrollBurst> burst(static_cast<ScrollBurst*>(data));
    const bigtime_t started = system_time();
    int32 sent = 0;
    status_t result = B_OK;
    if (!burst->gesture.empty()) {
        // As air/OS's input server sends a touchpad's scroll gesture: a
        // began message without movement, a changed one for each report that
        // moved, an ended one; each with its own time, which kinetic
        // scrolling measures the speed with. Paced on absolute times.
        bigtime_t due = started;
        const size_t messages = burst->gesture.size();
        for (size_t index = 0; index < messages && result == B_OK; ++index) {
            const auto& step = burst->gesture[index];
            due += step.delay;
            snooze_until(due, B_SYSTEM_TIMEBASE);
            // B_WHEEL_PHASE_BEGAN, _CHANGED and _ENDED of air/OS's <Input.h>
            // (stock Haiku's has no phases).
            const int32 phase = index == 0 ? 1 : index + 1 == messages ? 3 : 2;
            const bool moves = phase == 2;
            burst->event.ReplaceInt64("when", system_time());
            burst->event.ReplaceFloat("be:wheel_precise_delta_x", moves ? step.dx : 0);
            burst->event.ReplaceFloat("be:wheel_precise_delta_y", moves ? step.dy : 0);
            burst->event.ReplaceInt32("be:wheel_phase", phase);
            result = burst->view.SendMessage(&burst->event, static_cast<BHandler*>(nullptr), 2000000);
            if (result == B_OK)
                ++sent;
        }
        BMessage completed(kScrollBurstCompleted);
        completed.AddInt32("sent", sent);
        completed.AddInt32("status", result);
        completed.AddInt64("duration_us", system_time() - started);
        burst->window.SendMessage(&completed);
        return result;
    }
    for (int32 index = 0; index < burst->count; ++index) {
        // A full view port throttles the burst instead of dropping events.
        result = burst->view.SendMessage(&burst->event, static_cast<BHandler*>(nullptr), 2000000);
        if (result != B_OK)
            break;
        ++sent;
        if (burst->interval) snooze(burst->interval);
    }
    BMessage completed(kScrollBurstCompleted);
    completed.AddInt32("sent", sent);
    completed.AddInt32("status", result);
    completed.AddInt64("duration_us", system_time() - started);
    burst->window.SendMessage(&completed);
    return result;
}
void BrowserWindow::SimulateScroll(const BMessage& message, BMessage& reply)
{
    // The MCP server (BrowserWindowMcp.cpp) may: whoever turned it on allowed
    // it. Its flag counts only in Summit's own messages (#427).
    const char* enabled = std::getenv("SUMMIT_ENABLE_INPUT_SYNTHESIS");
    const bool fromMcp = message.GetBool("mcp", false) && !message.IsSourceRemote();
    if (!fromMcp && (!enabled || std::strcmp(enabled, "1") != 0)) {
        reply.AddString("error", "input synthesis is disabled");
        return;
    }
    auto* tab = ActiveTab();
    if (!tab || !tab->view) {
        reply.AddString("error", "no active tab");
        return;
    }
    if (fScrollBurstActive) {
        reply.AddString("error", "a scroll burst is already active");
        return;
    }
    const int32 count = message.GetInt32("count", 60);
    const int32 interval = message.GetInt32("interval_ms", 16);
    const float delta = message.GetFloat("delta", 3.0f);
    const float deltaX = message.GetFloat("delta_x", 0.0f);
    if (count < 1 || count > 100000 || interval < 0 || interval > 10000
        || !std::isfinite(delta) || std::fabs(delta) > 1000
        || !std::isfinite(deltaX) || std::fabs(deltaX) > 1000) {
        reply.AddString("error", "unusable burst parameters");
        return;
    }
    auto burst = std::make_unique<ScrollBurst>();
    status_t status = B_OK;
    burst->view = BMessenger(tab->view, this, &status);
    if (status != B_OK || !burst->view.IsValid()) {
        reply.AddString("error", "the page view cannot be addressed");
        return;
    }
    burst->window = BMessenger(this);
    burst->count = count;
    burst->interval = bigtime_t(interval) * 1000;
    burst->event.what = B_MOUSE_WHEEL_CHANGED;
    // gesture_delay_ms, gesture_dx, gesture_dy: a touchpad gesture's steps.
    for (int32 index = 0; ; ++index) {
        float stepDelay, stepX, stepY;
        if (message.FindFloat("gesture_delay_ms", index, &stepDelay) != B_OK
            || message.FindFloat("gesture_dx", index, &stepX) != B_OK
            || message.FindFloat("gesture_dy", index, &stepY) != B_OK)
            break;
        if (!std::isfinite(stepDelay) || stepDelay < 0 || stepDelay > 10000 || !std::isfinite(stepX)
            || !std::isfinite(stepY) || std::fabs(stepX) > 1000 || std::fabs(stepY) > 1000 || index >= 100000) {
            reply.AddString("error", "unusable gesture step");
            return;
        }
        burst->gesture.push_back({ bigtime_t(stepDelay * 1000), stepX, stepY });
    }
    if (!burst->gesture.empty()) {
        burst->event.AddInt64("when", system_time());
        burst->event.AddFloat("be:wheel_delta_x", 0);
        burst->event.AddFloat("be:wheel_delta_y", 0);
        burst->event.AddInt32("be:device_subtype", B_TOUCHPAD_POINTING_DEVICE);
        burst->event.AddFloat("be:wheel_precise_delta_x", 0);
        burst->event.AddFloat("be:wheel_precise_delta_y", 0);
        burst->event.AddInt32("be:wheel_phase", 1);
    } else {
        burst->event.AddFloat("be:wheel_delta_x", deltaX);
        burst->event.AddFloat("be:wheel_delta_y", delta);
    }
    // A wheel notch applies where the pointer is. Name the middle of the page
    // instead of moving the pointer, so a burst does not take the mouse away
    // from whoever is using the machine.
    BRect bounds = tab->view->Bounds();
    BPoint centre(bounds.left + bounds.Width() / 2, bounds.top + bounds.Height() / 2);
    // FindPoint() clears the point it does not find, which sent every burst
    // without a named point to the page's top left corner.
    BPoint at = centre, named;
    if (message.FindPoint("at", &named) == B_OK) {
        if (!std::isfinite(named.x) || !std::isfinite(named.y) || !bounds.Contains(named)) {
            reply.AddString("error", "wheel point is outside the page view");
            return;
        }
        at = named;
    }
    burst->event.AddPoint("summit:view_where", at);
    // BWindow routes a wheel message to the view named by "_view_token", and
    // only falls back to whichever view the pointer last moved over. Without
    // the token a synthesized notch is delivered to that other view, or
    // dropped, and the page never scrolls.
    burst->event.AddInt32("_view_token", _get_object_token_(tab->view));
    thread_id thread = spawn_thread(&BrowserWindow::RunScrollBurst, "summit scroll burst",
        B_DISPLAY_PRIORITY, burst.get());
    if (thread < 0) {
        reply.AddString("error", "no thread for the burst");
        return;
    }
#if SUMMIT_MODERN_WEBKIT
    if (auto* statsView = dynamic_cast<FrameStatsWebKitView*>(tab->view))
        statsView->ResetFrameStats();
#endif
    burst.release();
    fScrollBurstActive = true;
    fScrollBurstRequested = count;
    fScrollBurstSent = 0;
    fScrollBurstDuration = 0;
    fScrollBurstStatus = B_OK;
#if SUMMIT_MODERN_WEBKIT
    fScrollBurstCompletionFrameStatsAvailable = false;
#endif
    resume_thread(thread);
    reply.AddInt32("count", count);
    reply.AddInt32("interval_ms", interval);
    reply.AddFloat("delta", delta);
    reply.AddPoint("at", at);
}
#if SUMMIT_MODERN_WEBKIT
// Before the page's images are asked for: the setting reaches the web
// process right after the load that has just begun.
void BrowserWindow::MakeTabLean(Tab& tab)
{
    tab.lean = true;
    if (tab.view) ApplyLeanLoading(tab.view);
}
#endif
std::string BrowserWindow::StoredURL(const BString& url) const
{
    // Haiku's URL notification can use file:/path before WebKit commits
    // the canonical file:///path form. Both refer to our built-in pages.
    const std::string value = url.String();
#if SUMMIT_MODERN_WEBKIT
    for (const auto& tab : fTabs)
        if (auto found = tab.readerOriginals.find(value); found != tab.readerOriginals.end()) return found->second;
#endif
    auto matches = [&](const std::string& file) {
        return value == file || (file.rfind("file:///", 0) == 0 && value == "file:" + file.substr(7));
    };
    if (matches(fStartURL)) return "summit:home";
#if SUMMIT_MODERN_WEBKIT
    if (fTor) {
        const std::string torPage = FileURL((fShared->PagesDirectory() / "tor.html").string());
        const std::string withoutFragment = value.substr(0, value.find('#'));
        if (matches(torPage) || (withoutFragment != value && (withoutFragment == torPage
                || (torPage.rfind("file:///", 0) == 0 && withoutFragment == "file:" + torPage.substr(7)))))
            return "summit:tor";
    }
#endif
    if (fPrivate && matches(FileURL((fShared->PagesDirectory() / "private.html").string()))) return "summit:home";
    if (matches(FileURL(GeneratedStartPagePath().string()))) return "summit:home";
    for (const char* page : {kHistoryPage, kBookmarksPage, kReadingListPage, kPrivacyReportPage, kFeedsPage, kArchivePage})
        if (matches(InternalPageLocation(page)) || matches(FileURL(InternalPagePath(page).string()))) return page;
#if SUMMIT_MODERN_WEBKIT
    if (auto preview = FeedPreviewForFile(value); !preview.empty()) return preview;
#endif
    if (BookmarkQueryForURL(url)) return kBookmarksPage;
    return value;
}
#if SUMMIT_MODERN_WEBKIT
std::string BrowserWindow::PreviewTarget(const Tab& source, std::string_view link) const
{
    // An off-the-record visit can only stay in its store on the same
    // site. It cannot follow arbitrary redirects in a temporary view.
    const bool canShare = !fPopup && fWebApp.empty() && !fClosingWindow && !fFullScreenTab && fTabs.size() < 512
        && !source.offTheRecord && source.offTheRecordPending.empty() && source.extensionViewOrigin.empty()
        && !source.closeQueued && !source.closeRequested && !source.closeApproved;
    return fPreview.Target(link, source.id, fSelected, canShare);
}

void BrowserWindow::ShowLinkPreview(Tab&& page, int64 source)
{
    fPreview = { source, page.id };
    auto& preview = fPreviewPage.emplace(std::move(page));
    fSelected = preview.id;
    fHoveredLink.clear();
    HideSuggestions();
    CloseAutoFill();
    ClosePasskeyAutofill();
    for (auto* button : { fKeepPreview, fDismissPreview }) {
        auto* action = new BMessage(button == fKeepPreview ? kKeepLinkPreview : kCloseLinkPreview);
        action->AddInt64("page", fSelected);
        button->SetMessage(action);
    }
    auto* split = new BMessage(kTabHygiene);
    split->AddString("action", "split-preview");
    split->AddInt64("page", fSelected);
    fSplitPreview->SetMessage(split);
    fSplitPreview->SetEnabled(!fMobile);
    fPreviewBar->Show();
    fAddress->SetText(DisplayURL(preview.url).c_str());
    ShowCard(preview.view);
    FocusShown(preview);
    ShowTabStatus(preview);
    RefreshNoticeBar();
    RefreshChrome();
    LoadIn(preview, preview.url);
}

void BrowserWindow::FinishLinkPreview(int64 page, bool keep, bool select)
{
    const auto next = fPreview.Finish(page, keep);
    if (!next || !fPreviewPage) return;
    if (fFullScreenTab == page) ExitPageFullScreen();
    fPreviewBar->Hide();
    fPreview = {};
    fSelected = next;
    if (keep) {
        // Keep the current card and its live page, including its navigation
        // state, scroll position and any outstanding load.
        fTabs.push_back(std::move(*fPreviewPage));
    } else ReleasePage(*fPreviewPage);
    fPreviewPage.reset();
    if (select) {
        std::set<int64> highlighted;
        if (!keep)
            for (const auto& tab : fTabs) if (tab.highlighted) highlighted.insert(tab.id);
        SelectTab(next, false, highlighted);
    }
    if (keep) SaveSession();
}

// The tab shows another page: what the last one asked is over.
void BrowserWindow::PageLeft(Tab& tab)
{
    fProtocolHandlers->TabLeft(tab.id);
    for (const auto& url : tab.heldDownloads) fHeldDownloadPaths.erase(url);
    if (!std::exchange(tab.heldDownloads, {}).empty() && tab.id == fSelected) RefreshNoticeBar();
    if (!tab.view) return;
    BMessage left(kPageLeft);
    left.AddMessenger("view", BMessenger(tab.view));
    be_app->PostMessage(&left);
}

void BrowserWindow::ReleasePage(Tab& tab)
{
    tab.view->RemoveSelf();
    CancelTranslation(tab);
    DropTabAuthentications(tab.id);
    CloseDeveloperTools(tab);
    RemoveCrashView(tab);
    RemoveLoadErrorView(tab, false);
    RemoveSafetyWarning(tab, false);
    if (tab.unloadedView) {
        tab.unloadedView->RemoveSelf();
        delete std::exchange(tab.unloadedView, nullptr);
    }
    if (fPictureInPictureTab == tab.id) EndPictureInPicture();
    fAutoPipControl.PageGone(uint64_t(tab.id));
    delete tab.view;
    be_app->PostMessage(kPagesReleased);
}

void BrowserWindow::CreateTab(const std::string& input, bool select, const char* extensionIdentifier, int32 index, uint64 command,
    int64 replaces, uint64 newPage, uint32 container, bool withOpener, int64 previewOf)
#else
void BrowserWindow::CreateTab(const std::string& input, bool select, BWebView* adopted)
#endif
{
#if SUMMIT_MODERN_WEBKIT
    // An extension learns about a failure through its own promise; only the
    // user's own requests interrupt with an alert.
    auto fail = [&](const std::string& error) {
        if (newPage) BWebKitView::DeclineNewPage(newPage);
        if (command) TabOpenedForCommand(command, nullptr, error);
        else if (!newPage) ShowError(error);
    };
    // A tab an off-the-record visit's page opened joins the visit (#345).
    const auto visit = std::exchange(fNewTabVisit, nullptr);
    const bool waits = std::exchange(fNewTabWaits, false);
    // A restored or reopened tab's back/forward list (#627).
    const std::string restoredState = std::exchange(fRestoringState, {});
    if (fClosingWindow) { fail("The window is closing."); return; }
#else
    auto fail = [&](const std::string& error) { ShowError(error); };
#endif
#if !SUMMIT_MODERN_WEBKIT
    // BWebPage is owned by the application looper. Its constructor accesses
    // WebCore and takes the application lock; never call it from a window thread.
    if (!adopted && find_thread(nullptr) != be_app->Thread()) {
        BMessage create(kCreateTabOnApp);
        create.AddString("url", input.c_str());
        create.AddBool("select", select);
        create.AddMessenger("window", BMessenger(this));
        be_app->PostMessage(&create);
        return;
    }
#endif
    size_t count = fTabs.size();
#if SUMMIT_MODERN_WEBKIT
    if (fPreviewPage) ++count;
#endif
    if (count >= kMaxTabs) { fail("The session has reached its 512-tab limit."); return; }
#if SUMMIT_MODERN_WEBKIT
    // The engine loads a page another page opened; its address is only shown.
    auto address = newPage ? Address { input, "", false } : ResolveAddress(input);
    std::string httpOffer;
    address.url = TypedAddressToLoad(address, httpOffer);
#else
    auto address = ResolveAddress(input);
#endif
    if (!address.error.empty()) { fail(address.error); return; }
    // Private windows may search with an engine of their own (#624).
    if (fPrivate && !fTor && address.search) address.url = SearchURL(address.terms, true);
    if (IsExternalScheme(URLScheme(address.url))) {
#if SUMMIT_MODERN_WEBKIT
        if (newPage || command) { fail("Open external links from the page or address field."); return; }
        // Restoring a session must never launch another application.
        if (fRestoringSession) return;
#endif
        auto* tab = ActiveTab();
        fProtocolHandlers->Open(address.url, tab ? tab->id : 0, tab ? tab->url : "");
        return;
    }
#if SUMMIT_MODERN_WEBKIT
    const bool extensionPage = !newPage && summit::IsExtensionPageURL(address.url);
    if (extensionPage && !extensionIdentifier) {
        // The application owns the live extension catalog. Resolve its current
        // origin and create the privileged view on WebKit's application thread.
        BMessage create(kCreateTabOnApp);
        create.AddString("url", address.url.c_str());
        create.AddBool("select", select);
        create.AddMessenger("window", BMessenger(this));
        // A restored tab keeps its place: the tabs after it are added while
        // its extension may still be loading.
        create.AddInt32("index", index < 0 && fRestoringSession ? static_cast<int32>(fTabs.size()) : index);
        create.AddUInt64("command", command);
        create.AddBool("with_opener", withOpener);
        create.AddInt64("replaces", replaces);
        if (be_app->PostMessage(&create) != B_OK) fail("Could not open the extension page.");
        return;
    }
    BWebKitView* webView = nullptr;
    // Containers keep apart what sites store; private windows and extension
    // pages have none.
    if (fPrivate || extensionPage || visit) container = 0;
    auto context = visit && !extensionPage ? visit->context : ContainerContext(container);
    if (!context) { fail("The container is not available."); return; }
    if (extensionPage) {
        if (!*extensionIdentifier) { fail("This extension is not available."); return; }
        status_t status;
        webView = fWebKitContext->CreateExtensionView(PageCardFrame(), "web-page", extensionIdentifier, BMessenger(this), withOpener ? command : 0, &status);
        if (!webView) { fail("Could not open the extension page: " + std::string(std::strerror(status))); return; }
    } else {
        const char* frameStats = std::getenv("SUMMIT_UI_FRAME_STATS");
        if (newPage)
            webView = new BWebKitView(PageCardFrame(), "web-page", BMessenger(this), newPage, B_FOLLOW_ALL, context);
        else if (frameStats && (std::strcmp(frameStats, "1") == 0 || std::strcmp(frameStats, "2") == 0))
            webView = new FrameStatsWebKitView(PageCardFrame(), "web-page", BMessenger(this), B_FOLLOW_ALL, context);
        else
            webView = new BWebKitView(PageCardFrame(), "web-page", BMessenger(this), B_FOLLOW_ALL, context);
    }
    if (webView->InitCheck() != B_OK) {
        const status_t status = webView->InitCheck();
        delete webView;
        newPage = 0; // The view declined it.
        fail("Could not create the web page: " + std::string(std::strerror(status)));
        return;
    }
    if (fAids != AccessibilityAids { }) ApplyAccessibilityAids(webView, fAids);
    ApplyAutoscroll(webView);
    TakeDroppedFiles(webView);
#else
    auto* webView = adopted ? adopted : new BWebView("web-page");
#endif
    webView->SetExplicitMinSize(fPopup ? BSize(160, 100) : BSize(320, 200));
    webView->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
#if SUMMIT_MODERN_WEBKIT
    // The card layout and the tab list share one order; keep them in step.
    const size_t position = index < 0 ? fTabs.size() : std::min(static_cast<size_t>(index), fTabs.size());
    fCards->AddView(static_cast<int32>(position), webView);
    Tab created { };
    const std::string pin = TakeRestoredPin(index, extensionPage ? address.url : "");
    created.id = pin.empty() ? fNextID++ : PinNumber(pin);
    if (!pin.empty()) {
        created.pinned = true;
        created.pinID = pin;
        created.pinTarget = fPins.at(pin).url;
    }
    created.view = webView;
    created.url = address.url;
    created.httpOffer = httpOffer;
    created.title = address.url == "summit:home" ? "Start page" : address.url == kHistoryPage ? "History"
        : address.url == kBookmarksPage ? "Bookmarks" : address.url == kReadingListPage ? "Reading list"
        : address.url == kPrivacyReportPage ? "Privacy report" : address.url == kFeedsPage ? "Feeds"
        : address.url == kArchivePage ? "Recently cleaned" : "Loading…";
    // A tab a page opened has a blank page until its own is there.
    if (newPage) created.hasPage = address.url == "about:blank";
    created.pageRevision = fPagesRevision;
    created.lastSelected = system_time();
    created.lastUsed = TabUseNow();
    created.container = container;
    // The window's space (#629); a restored tab gets its own after this.
    created.space = ActiveSpace().id;
    if (!extensionPage) created.offTheRecord = visit;
    AttachPageView(created, webView, extensionPage);
    // As in other browsers, a restored session's tabs wait to be selected
    // before they load: a window of fifteen tabs would otherwise start fifteen
    // page loads and web processes at once, with only one of them on screen.
    // So does an extension's tabs.create({discarded: true}) (fOpenDiscarded).
    const bool deferred = (fRestoringSession || fOpenDiscarded) && !newPage && !extensionPage && !address.url.starts_with("summit:")
        && address.url != "about:blank";
    if (!newPage && !extensionPage && !visit && !fPrivate) created.sessionState = restoredState;
    if (deferred) {
        created.deferredURL = LoadableURL(address.url);
        if (!fRestoringTitle.empty()) created.title = fRestoringTitle;
        else if (fOpenDiscarded) created.title = fDiscardedTitle.empty() ? address.url : fDiscardedTitle;
        else {
            // Saved without a title: its site had not answered (SaveSession).
            created.title = DisplayURL(address.url);
        }
        fWebKitContext->SetBrowserTabDiscarded(webView, true, address.url.c_str(), created.title.c_str());
    }
    // A tab that comes back (an extension's tabs.create has a command).
    if (!created.sessionState.empty() || (deferred && !command && !(fOpenDiscarded ? fDiscardedTitle : fRestoringTitle).empty())) {
        created.answeredURL = address.url;
        created.answeredTitle = created.title;
    }
    // The site's remembered zoom is set before its page loads.
    created.zoomKey = WindowZoomKey(address.url);
    created.pageZoom = fShared->SiteZoom(created.zoomKey, fPrivate);
    if (!IsDefaultZoom(created.pageZoom)) webView->SetZoomFactor(created.pageZoom);
    const int64 createdID = created.id;
    if (previewOf) {
        ShowLinkPreview(std::move(created), previewOf);
        return;
    }
    // A tab opened next to a tab of a group from a page of that group (a
    // link) joins the group, as in Chrome.
    if (const auto* opener = ActiveTab(); index >= 0 && opener && opener->group && position > 0
        && position <= fTabs.size() && fTabs[position - 1].group == opener->group && !fRestoringSession)
        created.group = opener->group;
    // A restored extension page, made at its place after the others: its group.
    if (extensionIdentifier && index >= 0)
        for (auto entry = fRestoredTabGroups.begin(); entry != fRestoredTabGroups.end(); ++entry)
            if (entry->first == index) {
                if (FindTabGroup(entry->second)) created.group = entry->second;
                fRestoredTabGroups.erase(entry);
                break;
            }
    // A view that takes another tab's place (an extension page and a web
    // page need different kinds): the same tab to extensions (tabs.onReplaced).
    if (replaces)
        if (const auto* old = FindTabByID(replaces)) {
            fWebKitContext->SetBrowserTabReplaced(old->view, webView);
            created.name = old->name;
            created.icon = old->icon;
            // The old tab's close is no change of the user's.
            fRedoneCloses.insert(replaces);
            fReopenedTabs[replaces] = createdID;
        }
    fTabs.insert(fTabs.begin() + position, std::move(created));
    if (!pin.empty()) {
        fWebKitContext->SetBrowserTabPinned(webView, true);
        RefreshPins(true);
    }
    // The tabs hidden by Compact or Focus Mode: a word that it opened (#630).
    if (!select && fSelected && !fRestoringSession && !extensionPage) NoticeBackgroundTab(AddressHost(address.url));
    if (select || fSelected == 0) SelectTab(createdID);
    else if (auto* active = ActiveTab()) {
        // Inserting before the visible card shifts its index.
        for (size_t i = 0; i < fTabs.size(); ++i)
            if (fTabs[i].id == active->id) ShowCard(TabCard(fTabs[i]));
    }
#else
    fCards->AddView(webView);
    fTabs.push_back({fNextID++, webView, address.url, address.url == "summit:home" ? "Start page" : "Loading…"});
    if (select || fSelected == 0) SelectTab(fTabs.back().id);
#endif
#if SUMMIT_MODERN_WEBKIT
    if (!newPage && !deferred && !waits) {
        auto* tab = FindTabByID(createdID);
        if (tab && !tab->sessionState.empty()) {
            tab->deferredURL = LoadableURL(address.url);
            LoadDeferredTab(*tab);
        } else if (tab) LoadIn(*tab, address.url);
        else webView->LoadURL(LoadableURL(address.url).c_str());
    }
#else
    if (!adopted) webView->LoadURL(LoadableURL(address.url).c_str(), select);
#endif
    if (select && address.url == "summit:home") fAddress->MakeFocus();
#if SUMMIT_MODERN_WEBKIT
    SyncBrowserWindow();
#endif
    RefreshChrome();
#if SUMMIT_MODERN_WEBKIT
    if (replaces && replaces != createdID) CloseTab(replaces);
    // Answer after the registry submission above, so the engine can already
    // resolve the new view as a tab of this window.
    if (command) {
        auto created = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == createdID; });
        TabOpenedForCommand(command, created == fTabs.end() ? nullptr : &*created, "The tab closed before it could be reported.");
    }
#endif
}
BRect BrowserWindow::PageCardFrame()
{
    const BSize smallest = fPopup ? BSize(160, 100) : BSize(320, 200);
    BRect frame = fCards->LayoutArea();
    if (!frame.IsValid()) frame = BRect(0, 0, 0, 0);
    frame.right = std::max(frame.right, frame.left + smallest.width - 1);
    frame.bottom = std::max(frame.bottom, frame.top + smallest.height - 1);
    return frame;
}

void BrowserWindow::ShowCard(BView* view)
{
    const int32 index = view ? fCards->IndexOfView(view) : -1;
    if (index < 0) return;
#if SUMMIT_MODERN_WEBKIT
    // The tab's card now; it is shown alone or as a tile (#336).
    if (fPreviewPage && (fPreviewPage->view == view || fPreviewPage->crashView == view
        || fPreviewPage->errorView == view || fPreviewPage->safetyView == view))
        fPreviewPage->card = view;
    for (auto& tab : fTabs)
        if (tab.view == view || tab.crashView == view || tab.errorView == view || tab.safetyView == view
            || tab.unloadedView == view) {
            tab.card = view;
            break;
        }
    ApplyTiling();
    return;
#endif
    if (fCards->ItemAt(index) != fCards->VisibleItem()) {
        // Moved and sized while still hidden, the page has its size before
        // the engine learns that it is shown. The layout that follows keeps
        // it (or makes it the responsive design size).
        const BRect frame = PageCardFrame();
        if (view->Frame().LeftTop() != frame.LeftTop()) view->MoveTo(frame.LeftTop());
        if (view->Frame().Size() != frame.Size()) view->ResizeTo(frame.Size());
    }
    fCards->SetVisibleItem(index);
}

#if SUMMIT_MODERN_WEBKIT
static std::string_view extensionOrigin(std::string_view url)
{
    if (!summit::IsExtensionPageURL(url)) return { };
    auto authority = url.find("://");
    if (authority == std::string_view::npos) return { };
    return url.substr(0, url.find_first_of("/?#", authority + 3));
}

bool BrowserWindow::Tab::RequiresNewView(std::string_view destination) const
{
    return extensionViewOrigin != extensionOrigin(destination);
}

void BrowserWindow::AttachPageView(Tab& tab, BWebKitView* webView, bool extensionPage)
{
    tab.view = webView;
    tab.freezer.Reset();
    if (fOccluded) webView->SetOccluded(true);
    tab.extensionViewOrigin = extensionPage ? extensionOrigin(tab.url) : std::string_view { };
    tab.messenger = BMessenger(webView);
    Containers::Shared().NoteView(tab.messenger, fPrivate || extensionPage || tab.offTheRecord ? 0 : tab.container);
    tab.frames = new FrameHistory();
    webView->AddFilter(tab.frames);
    webView->SetURLSchemeHandler("summit-reader", BMessenger(this));
    // Local: web pages cannot link to it, and its History rows can open file:// pages.
    webView->SetURLSchemeHandler("summit-page", BMessenger(this), B_WEBKIT_SCHEME_LOCAL);
    tab.standInChannel = extensionPage ? std::string() : AddPageScripts(webView, Unrecorded(tab));
    tab.pageToolScripts = 0;
    AddPageToolScripts(tab);
    if (fDarkPages) ApplyDarkPages(tab);
    // Page Tweaks (#637) and website colours (#643). A new view (also one
    // that replaces an unloaded tab's) starts at the plain text size and
    // without the last page's media.
    tab.tweakTextHost = "\n";
    tab.tweakTextZoom = tab.textZoom = 1;
    tab.editingGeneration = -1;
    tab.ResetMedia();
    if (!extensionPage) ApplyPageTweaks(webView);
#ifdef B_WEBKIT_HAS_PAGE_COLORS
    if (fUseWebsiteColors && !fPrivate && !fTor) webView->SetPageColorSampling(true);
#endif
    // Sites that ask for a name and password get a sign-in sheet (#87).
    if (!extensionPage) webView->SetAuthenticationRequests(true);
#ifdef B_WEBKIT_HAS_WHEEL_OBSERVER
    if (!extensionPage && fMouse.historySwipe) webView->SetWheelObserver(true);
#endif
#ifdef B_WEBKIT_HAS_FORM_RESEND
    webView->SetFormResendRequests(true);
#endif
    // Summit's own passkeys (#111): a page's WebAuthn request that no
    // extension takes asks the user (PasskeyPrompt). They are user-verifying
    // only where a finger confirms them (#422).
    if (!extensionPage) webView->SetPasskeyRequests(true, fingerprint::KnownAvailable());
    // navigator.share() shows the share menu (#153).
    if (!extensionPage) webView->SetShareRequests(true);
    webView->SetCustomUserAgent(NormalUserAgent(tab));
}

std::shared_ptr<BWebKitContext> BrowserWindow::ContainerContext(uint32 container) const
{
    if (!container) return fWebKitContext;
    return summit::Containers::Shared().Context(container);
}

void BrowserWindow::ContainersChanged(const BMessage& message)
{
    if (!strcmp(message.GetString("event", ""), "removed")) {
        // Its data is being erased: as in Firefox, its tabs close.
        const uint32 removed = message.GetUInt32("container", 0);
        std::vector<int64> doomed;
        for (const auto& tab : fTabs) if (removed && tab.container == removed) doomed.push_back(tab.id);
        for (auto id : doomed) CloseTab(id);
        // And none that was closed opens again, by Undo neither.
        const auto was = [&](const auto& closed) { return removed && closed.container == removed; };
        std::erase_if(fClosedTabs, was);
        std::erase_if(fClosedDetails, was);
        std::erase_if(fUndoTabs, was);
    }
    // A question on show whose container is there now.
    for (auto& tab : fTabs) if (tab.unloadedView && GoneContainer(tab.container) && TabOnScreen(tab.id)) HoldPage(tab);
    RefreshChrome();
}


void BrowserWindow::UpdateSessionState(Tab& tab)
{
    // A tab still to load keeps the list it was saved with.
    if (!tab.deferredURL.empty()) return;
    // Private windows and off-the-record visits keep no history (#345).
    if (Unrecorded(tab) || !tab.view) {
        tab.sessionState.clear();
        return;
    }
#ifdef B_WEBKIT_HAS_SESSION_STATE
    // Nothing comes back once the page is closing (or when the engine is
    // busy): the list from the last time stays.
    if (auto state = tab.view->SessionState(); !state.empty()) tab.sessionState = std::move(state);
#endif
}

void BrowserWindow::ForgetWaysBack()
{
    // Private windows and off-the-record visits are in no history: their
    // lists go when they close.
    if (fPrivate) return;
    for (auto& tab : fTabs) {
        if (Unrecorded(tab)) continue;
        // A sleeping tab will load its current address. A busy view may
        // time out when asked for a new list, so discard the old one first.
        tab.sessionState.clear();
        if (!tab.deferredURL.empty() || !tab.view) continue;
        tab.view->ClearBackForwardList();
        UpdateSessionState(tab);
    }
    RefreshChrome();
    SaveSession();
}

void BrowserWindow::LoadDeferredTab(Tab& tab)
{
    if (GoneContainer(tab.container)) return; // Its question is not answered.
    RemoveUnloadedPage(tab);
    tab.imported = 0;
    // Wanted soon after Memory Saver unloaded it: it stays longer (#735).
    if (const bigtime_t saved = std::exchange(tab.savedAt, 0); saved && system_time() - saved < 1800000000LL) tab.reopenedAt = system_time();
    const std::string url = std::exchange(tab.deferredURL, {});
#ifdef B_WEBKIT_HAS_SESSION_STATE
    // Back and Forward work as before, and the page returns to where it was.
    SafeBrowsingService::Shared().WaitForLists(std::chrono::milliseconds(500));
    LoadStarts(tab, LoadStart::Summit);
    if (!tab.sessionState.empty() && tab.view->RestoreSessionState(tab.sessionState.data(), tab.sessionState.size()) == B_OK)
        return;
    LoadIn(tab, url);
#else
    tab.view->LoadURL(url.c_str());
#endif
}

std::string BrowserWindow::DiscardTab(int64 id, bool force)
{
    auto* tab = FindTabByID(id);
    if (!tab) return "The tab is not in this window.";
    if (!tab->deferredURL.empty()) return { };
    // What a page would lose, or the user would notice, stays loaded.
    if (TabOnScreen(id) || fPreview.source == id) return "The tab is shown.";
    if (!force && (tab->playingAudio || tab->capturingCamera || tab->capturingMicrophone || tab->capturingScreen || tab->keepScreenAwake))
        return "The tab plays sound, captures or keeps the screen on.";
    if (tab->url.empty() || tab->url.starts_with("summit:") || summit::IsExtensionPageURL(tab->url) || !Bookmarkable(tab->url))
        return "The tab does not show a web page.";
    if (tab->closeQueued || tab->closeRequested || tab->devTools.IsValid() || tab->crashView || tab->errorView
        || tab->readerActive || fPictureInPictureTab == id || fFullScreenTab == id)
        return "The tab is busy.";
    // Its session would end with its page (#345).
    if (tab->offTheRecord || !tab->offTheRecordPending.empty()) return "The tab is off the record.";
    if (Unanswered(*tab)) return "The tab is waiting for its site.";
    auto context = ContainerContext(tab->container);
    if (!context) return "The tab's container is gone.";
    auto* webView = new BWebKitView(PageCardFrame(), "web-page", BMessenger(this), B_FOLLOW_ALL, context);
    if (webView->InitCheck() != B_OK) {
        delete webView;
        return "Could not create the unloaded page.";
    }
    if (tab->lean) ApplyLeanLoading(webView);
    if (fAids != AccessibilityAids { }) ApplyAccessibilityAids(webView, fAids);
    ApplyAutoscroll(webView);
    TakeDroppedFiles(webView);
    webView->SetExplicitMinSize(fPopup ? BSize(160, 100) : BSize(320, 200));
    webView->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    if (!IsDefaultZoom(tab->pageZoom)) webView->SetZoomFactor(tab->pageZoom);
    // Its back/forward list and place on the page come back when it is
    // selected again (#627).
    UpdateSessionState(*tab);
    // The new view takes the old one's card; the old page and its process
    // go. Extensions see the same tab (tabs.onReplaced).
    auto* old = tab->view;
    fWebKitContext->SetBrowserTabReplaced(old, webView);
    fCards->AddView(fCards->IndexOfView(old), webView);
    CancelTranslation(*tab);
    DropTabAuthentications(id);
    old->RemoveSelf();
    delete old;
    be_app->PostMessage(kPagesReleased);
    AttachPageView(*tab, webView, false);
    // It keeps its address, title, icon and its saved back/forward list.
    tab->deferredURL = LoadableURL(tab->url);
    tab->loading = tab->back = tab->forward = false;
    tab->progress = 0;
    tab->hasPage = false;
    tab->askedURL.clear();
    tab->processID = 0;
    tab->pageIdentifier = 0;
    tab->processExited = tab->unresponsive = tab->waitedForPage = false;
    tab->readerAvailable = false;
    tab->translation = { };
    tab->certificate.reset();
    tab->connectionCertificate.MakeEmpty();
    tab->softwareRendering = false;
    // A pinned tab closed while it played or captured (#632): that ended with its page.
    tab->playingAudio = tab->keepScreenAwake = false;
    tab->capturingCamera = tab->capturingMicrophone = tab->capturingScreen = false;
    tab->nowPlaying.clear();
    if (force) UpdateKeepScreenAwake();
    fWebKitContext->SetBrowserTabDiscarded(webView, true, tab->url.c_str(), tab->title.c_str());
    if (auto* active = ActiveTab()) ShowCard(TabCard(*active));
    SyncBrowserWindow();
    RefreshChrome();
    return { };
}

// Off-the-record visits (#345, BrowserWindowOffTheRecord.cpp): as DiscardTab,
// the tab gets a new view, here in another session, that loads url at once.
bool BrowserWindow::MoveTabToSession(Tab& tab, std::shared_ptr<OffTheRecordVisit> visit, const std::string& url)
{
    auto context = visit ? visit->context : ContainerContext(tab.container);
    if (!context) return false;
    auto* webView = new BWebKitView(PageCardFrame(), "web-page", BMessenger(this), B_FOLLOW_ALL, context);
    if (webView->InitCheck() != B_OK) {
        delete webView;
        return false;
    }
    if (tab.lean) ApplyLeanLoading(webView);
    if (fAids != AccessibilityAids { }) ApplyAccessibilityAids(webView, fAids);
    ApplyAutoscroll(webView);
    TakeDroppedFiles(webView);
    webView->SetExplicitMinSize(fPopup ? BSize(160, 100) : BSize(320, 200));
    webView->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    if (!IsDefaultZoom(tab.pageZoom)) webView->SetZoomFactor(tab.pageZoom);
    auto* old = tab.view;
    const bool focused = old->IsFocus();
    // Extensions see the same tab when it stays in the window's session;
    // a visit's tab is not one of theirs (SyncBrowserWindow).
    if (!tab.offTheRecord && !visit) fWebKitContext->SetBrowserTabReplaced(old, webView);
    fCards->AddView(fCards->IndexOfView(old), webView);
    CancelTranslation(tab);
    DropTabAuthentications(tab.id);
    if (tab.safetyView) RemoveSafetyWarning(tab, false);
    if (tab.errorView) RemoveLoadErrorView(tab, false);
    if (tab.crashView) RemoveCrashView(tab);
    old->RemoveSelf();
    delete old;
    // The old visit (if this was its last tab) ends here.
    tab.offTheRecord = std::move(visit);
    AttachPageView(tab, webView, false);
    tab.offTheRecordPending.clear();
    tab.url = url;
    tab.deferredURL.clear();
    tab.loading = tab.back = tab.forward = false;
    tab.progress = 0;
    tab.hasPage = false;
    tab.answeredURL.clear();
    tab.askedURL.clear();
    tab.processID = 0;
    tab.pageIdentifier = 0;
    tab.processExited = tab.unresponsive = tab.waitedForPage = false;
    tab.readerAvailable = false;
    tab.translation = { };
    tab.certificate.reset();
    tab.connectionCertificate.MakeEmpty();
    tab.softwareRendering = false;
    tab.capturingCamera = tab.capturingMicrophone = tab.capturingScreen = false;
    tab.historyTitleKey.clear();
    tab.lastVisit = 0;
    tab.nextTransition = 0;
    if (PrepareTabNavigation(tab)) LoadIn(tab, url);
    if (auto* active = ActiveTab()) ShowCard(TabCard(*active));
    if (focused || (tab.id == fSelected && !StripKeepsFocus())) FocusShown(tab);
    SyncBrowserWindow();
    RefreshChrome();
    return true;
}

BrowserWindow::Tab* BrowserWindow::LeastRecentlyUsedTab()
{
    Tab* chosen = nullptr;
    for (auto& tab : fTabs) {
        if (TabOnScreen(tab.id) || tab.id == fPreview.source || !tab.deferredURL.empty() || tab.playingAudio
            || tab.url.starts_with("summit:") || !tab.autoDiscardable || tab.offTheRecord) continue;
        if (!chosen || tab.lastSelected < chosen->lastSelected) chosen = &tab;
    }
    return chosen;
}

static int64 UnloadSetting(const char* name, int64 fallback)
{
    const char* value = std::getenv(name);
    return value && *value ? std::strtoll(value, nullptr, 10) : fallback;
}

// What is left of the memory, and the limits below which tabs are unloaded.
struct MemoryReading {
    int64 total = 0, available = 0, below = 0;
};

static bool ReadMemory(MemoryReading& reading)
{
    system_info info;
    if (get_system_info(&info) != B_OK) return false;
    const int64 total = static_cast<int64>(info.max_pages) * B_PAGE_SIZE;
    // What is left of the RAM: free pages and the file cache's, which the
    // kernel gives up when something needs them. Not info.free_memory: that
    // counts the swap file too, so with swap on it stayed far above the
    // limit while the RAM filled and the machine paged.
    const int64 freeRam = static_cast<int64>(info.max_pages - std::min(info.used_pages, info.max_pages)) * B_PAGE_SIZE;
    // Nor only the RAM: the kernel refuses memory once what it has promised
    // (committed) reaches the RAM and swap, however much RAM no page uses
    // yet. Without swap the commit ran out first: in a 16 GB VM with 24 tabs
    // page faults failed and web processes and the browser died with 5 GB
    // of RAM free (16 December). info.free_memory is what is left of it.
    const int64 available = std::min(freeRam, std::max<int64>(0, info.free_memory));
    reading.total = total;
    reading.available = available;
    reading.below = UnloadSetting("SUMMIT_UNLOAD_BELOW_MIB", std::max<int64>(512, total / 10 / (1024 * 1024))) * 1024 * 1024;
    return true;
}

bool BrowserWindow::MemoryIsShort()
{
    // Every 5 s: on the 16 GB laptop six new tabs of a heavy site took 4 GB
    // in under 10 s, and a check every 30 s came after the machine had run
    // out (6 November). One get_system_info() for the application; the
    // windows look at their tabs only when this says so.
    MemoryReading reading;
    if (!ReadMemory(reading)) return false;
    const int64 percent = UnloadSetting("SUMMIT_UNLOAD_TIGHT_PERCENT", 25);
    return reading.available < reading.below || (percent > 0 && reading.available * 100 < reading.total * percent);
}

void BrowserWindow::UnloadTabsIfMemoryIsLow()
{
    // Low: less than a tenth of the memory, and at least 512 MiB, is left.
    // SUMMIT_UNLOAD_BELOW_MIB and SUMMIT_UNLOAD_AFTER_S change the limit and
    // how long a tab must have been behind (default five minutes); 0 for
    // either turns this off. Below half the limit the machine is seconds from
    // running out: see UnloadTabsBeforeMemoryRunsOut().
    auto setting = [](const char* name, int64 fallback) { return UnloadSetting(name, fallback); };
    MemoryReading reading;
    if (!ReadMemory(reading)) return;
    const int64 total = reading.total, available = reading.available, below = reading.below;
    const int64 after = setting("SUMMIT_UNLOAD_AFTER_S", 300) * 1000000;
    // Reclaim cached icons even if Preferences disables unloading tabs.
    if (available < below) fFavicons->TrimForLowMemory();
    if (below <= 0 || after <= 0 || !fShared->Read([](const Profile& profile) { return profile.unloadWhenMemoryIsLow; })) return;
    if (available >= below) {
        // This one reads every candidate process's areas: every 30 s will do.
        if (system_time() - fLastBloatedTabCheck >= 30000000) {
            fLastBloatedTabCheck = system_time();
            UnloadBloatedTabsIfMemoryIsTight(available, total, setting);
        }
        return;
    }
    if (available < below / 2) {
        UnloadTabsBeforeMemoryRunsOut(below - available, setting);
        return;
    }
    // One tab a check, the longest unseen first, as long as memory stays low.
    std::vector<Tab*> candidates;
    for (auto& tab : fTabs)
        if (!TabOnScreen(tab.id) && tab.deferredURL.empty() && tab.autoDiscardable && system_time() - tab.lastSelected >= after) candidates.push_back(&tab);
    std::sort(candidates.begin(), candidates.end(), [](const Tab* a, const Tab* b) { return a->lastSelected < b->lastSelected; });
    for (auto* tab : candidates) {
        const std::string title = tab->title;
        if (DiscardTab(tab->id).empty()) {
            fStatus->SetText(("Unloaded “" + title + "” to free memory; it loads again when you select it.").c_str());
            return;
        }
    }
}

// Tabs that stay awake however long they are hidden (#617): what the user
// would miss (sound, capture, a call, notifications, a waiting dialog), what
// the user works with (Developer Tools, Split View, Picture in Picture, full
// screen, Reader view), and pages that are not ordinary web pages. The engine
// refuses more by itself (connections, loads, locks; WebKitView.h).
bool BrowserWindow::FreezeExempt(const Tab& tab) const
{
    if (!tab.view || !tab.deferredURL.empty() || tab.processExited || tab.crashView || tab.errorView || tab.safetyView) return true;
    if (tab.playingAudio || tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen || tab.keepScreenAwake) return true;
    if (tab.url.empty() || tab.url.starts_with("summit:") || summit::IsExtensionPageURL(tab.url) || !tab.extensionViewOrigin.empty())
        return true;
    if (tab.devTools.IsValid() || tab.dialogWaiting || tab.readerActive || tab.closeQueued || tab.closeRequested
        || fPictureInPictureTab == tab.id || fFullScreenTab == tab.id || TilingOf(tab.id))
        return true;
    // A page the user keeps at hand.
    if (tab.pinned) return true;
    // A site allowed to send notifications.
    const std::string origin = summit::ProtocolOrigin(tab.url);
    return !origin.empty() && fShared->Read([&](const Profile& profile) {
        const auto permission = profile.sitePermissions.find("notifications");
        if (permission == profile.sitePermissions.end()) return false;
        const auto found = permission->second.find(origin);
        return found != permission->second.end() && found->second;
    });
}

// Window thread. A window covered for a second stops drawing its pages
// (#619) as a minimized one does; any part of it uncovered draws them at
// once (their views show the last frame until the next). Not while a page
// of it captures (a call's own video; a shared screen may show this window),
// plays in Picture in Picture or MCP tools worked on it in the last minute
// (WebDriver's pages are the engine's own case). SUMMIT_COVERED_DRAWING=1
// draws covered windows as before.
void BrowserWindow::UpdateCoverage()
{
    static const bool disabled = [] {
        const char* value = std::getenv("SUMMIT_COVERED_DRAWING");
        return value && !std::strcmp(value, "1");
    }();
    constexpr bigtime_t settle = 1000000, mcpHold = 60000000;
    const bigtime_t now = system_time();
    const bool coveredNow = !disabled && fCoveredByOthers.load();
    bool exempt = fPictureInPictureTab != 0;
    for (const auto& tab : fTabs)
        exempt = exempt || tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen;
    bigtime_t recheck = 0;
    if (coveredNow && fLastMcpRequest && now - fLastMcpRequest < mcpHold) {
        exempt = true;
        recheck = fLastMcpRequest + mcpHold - now;
    }
    bool occluded = coveredNow && !exempt;
    if (occluded && !fOccluded && now - fCoveredSince < settle) {
        occluded = false;
        recheck = std::max(recheck, fCoveredSince + settle - now);
    }
    if (occluded != fOccluded) {
        fOccluded = occluded;
        for (auto& tab : fTabs)
            if (tab.view) tab.view->SetOccluded(occluded);
        if (std::getenv("SUMMIT_COVERAGE_TRACE"))
            std::fprintf(stderr, "[coverage] window %s: pages %s\n", Title(), occluded ? "not drawn (covered)" : "drawn");
    }
    fCoverageRunner.reset();
    if (recheck > 0) {
        BMessage message(kCoverageSettled);
        fCoverageRunner = std::make_unique<BMessageRunner>(BMessenger(this), &message, recheck, 1);
    }
}

void BrowserWindow::UpdateTabFreezing()
{
    const bool enabled = fShared->Read([](const Profile& profile) { return profile.freezeHiddenTabs; });
    const int64 now = system_time() / 1000;
    int64 next = 0;
    for (auto& tab : fTabs) {
        // No page running: nothing frozen.
        if (!tab.view || tab.processExited) {
            tab.freezer.Reset();
            continue;
        }
        const summit::TabFreezer::Facts facts { enabled, TabOnScreen(tab.id) || fPreview.source == tab.id, FreezeExempt(tab) };
        const auto action = tab.freezer.Update(facts, now, fFreezeTimings);
        if (action != summit::FreezeAction::None && tab.view) tab.view->SetFrozen(action == summit::FreezeAction::Freeze);
        if (const int64 due = tab.freezer.NextCheck(); due && (!next || due < next)) next = due;
    }
    if (fFreezeRunner && next == fFreezeDue) return;
    fFreezeDue = next;
    fFreezeRunner.reset();
    if (!next) return;
    BMessage check(kCheckFreezing);
    fFreezeRunner = std::make_unique<BMessageRunner>(BMessenger(this), &check, std::max<int64>(next - now, 500) * 1000, 1);
}

// Resident memory of a web process, without the screen buffer every one of
// them maps from app_server (shared, "direct present back buffer").
static int64 WebProcessResidentBytes(team_id team)
{
    int64 bytes = 0;
    area_info area;
    ssize_t cookie = 0;
    while (get_next_area_info(team, &cookie, &area) == B_OK)
        if (std::strcmp(area.name, "direct present back buffer")) bytes += area.ram_size;
    return bytes;
}

// Before memory is low: once less than a quarter of the RAM is left, a tab
// unseen for half an hour whose web process has grown past 1 GiB is unloaded,
// the biggest first, one a check. Long-running web apps grow to 1-2 GiB in the
// background (the laptop's Jira tabs 0.7-2 GiB, Todoist 1.1 GiB on 2 Nov) and
// little of it comes back without a reload. Pinned tabs and tabs sharing their
// process with another tab of this window stay. SUMMIT_UNLOAD_TIGHT_PERCENT
// (25), SUMMIT_UNLOAD_IDLE_S (1800) and SUMMIT_UNLOAD_IDLE_MIB (1024) change
// the limits; 0 for any turns this off.
void BrowserWindow::UnloadBloatedTabsIfMemoryIsTight(int64 available, int64 total, const std::function<int64(const char*, int64)>& setting)
{
    const int64 percent = setting("SUMMIT_UNLOAD_TIGHT_PERCENT", 25);
    const int64 idle = setting("SUMMIT_UNLOAD_IDLE_S", 1800) * 1000000;
    const int64 minimum = setting("SUMMIT_UNLOAD_IDLE_MIB", 1024) * 1024 * 1024;
    if (percent <= 0 || idle <= 0 || minimum <= 0 || available * 100 >= total * percent) return;
    std::map<int32, int> tabsPerProcess;
    for (const auto& tab : fTabs) if (tab.processID > 0) ++tabsPerProcess[tab.processID];
    std::vector<std::pair<int64, Tab*>> candidates;
    for (auto& tab : fTabs) {
        if (TabOnScreen(tab.id) || tab.pinned || !tab.deferredURL.empty() || !tab.autoDiscardable || tab.processID <= 0
            || tabsPerProcess[tab.processID] > 1 || system_time() - tab.lastSelected < idle) continue;
        const int64 size = WebProcessResidentBytes(tab.processID);
        if (size >= minimum) candidates.emplace_back(size, &tab);
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    for (auto& [size, tab] : candidates) {
        const std::string title = tab->title;
        if (DiscardTab(tab->id).empty()) {
            fStatus->SetText(("Unloaded “" + title + "” (" + std::to_string(size / (1024 * 1024))
                + " MB, unused for a while) to free memory; it loads again when you select it.").c_str());
            return;
        }
    }
}

// Less than half the low-memory limit left (about 780 MiB on the 16 GB
// laptop): Haiku has no out-of-memory killer, and past this point it pages
// until the whole machine stops answering, as the laptop did on 6 November
// with ten tabs (six of manage.auth0.com, 490 MiB of process and up to
// 250 MiB of GPU memory each) and a few more opened at once. Waiting for a
// tab to be five minutes, or one minute, behind came too late: every tab
// had been looked at in the last minutes. So the longest unseen background
// tabs go now, as long as each has been behind for 10 s
// (SUMMIT_UNLOAD_CRITICAL_AFTER_S; a tab just switched away from, or just
// opened in the background, stays), until their processes' memory covers
// what is missing, at most four a check. The next ones go 10 s later at the
// earliest: a process takes a few seconds to end and give its memory back,
// and a check 5 s later still saw the memory short and unloaded four more.
void BrowserWindow::UnloadTabsBeforeMemoryRunsOut(int64 missing, const std::function<int64(const char*, int64)>& setting)
{
    if (fLastCriticalUnload && system_time() - fLastCriticalUnload < 10000000) return;
    const int64 after = std::max<int64>(0, setting("SUMMIT_UNLOAD_CRITICAL_AFTER_S", 10)) * 1000000;
    std::map<int32, int> tabsPerProcess;
    for (const auto& tab : fTabs) if (tab.processID > 0) ++tabsPerProcess[tab.processID];
    std::vector<Tab*> candidates;
    for (auto& tab : fTabs)
        if (!TabOnScreen(tab.id) && tab.deferredURL.empty() && tab.autoDiscardable && system_time() - tab.lastSelected >= after) candidates.push_back(&tab);
    std::sort(candidates.begin(), candidates.end(), [](const Tab* a, const Tab* b) { return a->lastSelected < b->lastSelected; });
    int64 freed = 0;
    int unloaded = 0;
    std::string first;
    for (auto* tab : candidates) {
        if (unloaded == 4 || freed >= missing) break;
        const std::string title = tab->title;
        // Only a process no other tab of this window keeps goes with the tab.
        const int32 process = tab->processID;
        const int64 size = process > 0 && tabsPerProcess[process] == 1 ? WebProcessResidentBytes(process) : 0;
        if (!DiscardTab(tab->id).empty()) continue;
        if (process > 0) --tabsPerProcess[process];
        freed += size;
        if (!unloaded++) first = title;
    }
    if (unloaded) fLastCriticalUnload = system_time();
    if (unloaded == 1)
        fStatus->SetText(("Memory is almost gone: unloaded “" + first + "”; it loads again when you select it.").c_str());
    else if (unloaded > 1)
        fStatus->SetText(("Memory is almost gone: unloaded “" + first + "” and " + std::to_string(unloaded - 1)
            + " more tab" + (unloaded > 2 ? "s" : "") + "; they load again when you select them.").c_str());
}

void BrowserWindow::ReplaceTabView(const Tab& tab, const std::string& url)
{
    int32 index = -1;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == tab.id) index = static_cast<int32>(i);
    // Views are created on the application thread; the old tab closes once the new one exists.
    BMessage create(kCreateTabOnApp);
    create.AddString("url", url.c_str());
    create.AddBool("select", tab.id == fSelected);
    create.AddMessenger("window", BMessenger(this));
    create.AddInt32("index", index);
    create.AddInt64("replaces", tab.id);
    be_app->PostMessage(&create);
}
#endif
void BrowserWindow::SelectAfterRemoval(int64 fallback)
{
#if SUMMIT_MODERN_WEBKIT
    for (const auto& command : fCloseCommands) {
        if (command.clearHighlightsOnActiveClose && command.tabs.contains(fSelected)) {
            SelectTab(fallback);
            return;
        }
    }
#endif
    std::set<int64> remaining;
    int64 first = 0;
    for (const auto& tab : fTabs) {
        if (!tab.highlighted) continue;
        if (!first) first = tab.id;
        remaining.insert(tab.id);
    }
    SelectTab(first ? first : fallback, false, remaining);
}

void BrowserWindow::SelectTab(int64 id, bool forClose, const std::set<int64>& highlighted)
{
#if SUMMIT_MODERN_WEBKIT
    if (fSwipeOwner && fSwipeOwner != id) FinishSwipe(false);
    if (auto* row = FindTabByID(id); row && row->mirror) {
        fTakeShared = row->sharedID;
        PublishSharedTabs();
        return;
    }
    if (!UsePin(id)) return;
    // One of a locked space (#1377): the window goes there, and asks.
    if (const auto* tab = FindTabByID(id); tab && !fOwnerSpace && !MayShow(*tab)) {
        FollowTabToSpace(*tab);
        if (SpaceShut(ActiveSpace().id)) {
            fCoveredTab = id;
            CoverLockedSpace();
        } else if (!fSelected || fSelected == id) ShowTabOfSpace(); // its space was deleted on another device
        return;
    }
    if (fPreviewPage && id != fPreview.page && FindTabByID(id))
        FinishLinkPreview(fPreview.page, false, false);
    if (fFullScreenTab && fFullScreenTab != id) ExitPageFullScreen();
    // The badge names the client driving the selected tab (#648).
    if (!fAgentTabs.empty() || !fAgentClient.empty()) PostMessage(kAgentTabsChanged);
#endif
#if !SUMMIT_MODERN_WEBKIT
    (void)forClose;
#endif
    for (size_t i = 0; i < fTabs.size(); ++i) {
        if (fTabs[i].id != id) continue;
#if SUMMIT_MODERN_WEBKIT
        if (!forClose) ++fSelectionGeneration;
        // A tab of another space (Switch to Tab, Ctrl-Tab, an extension's
        // tabs.update): its space first (#629).
        FollowTabToSpace(fTabs[i]);
#endif
        if (fSelected != id) {
            // The switcher shows the page as it was last seen.
            if (fMobile)
                if (auto* previous = FindTabByID(fSelected)) CaptureTabPicture(*previous);
            fBackgroundInsert = -1;
#if SUMMIT_MODERN_WEBKIT
            fHoveredLink.clear();
            // Where the user left the page it hides (#627).
            if (auto* previous = FindTabByID(fSelected); previous && !forClose) UpdateSessionState(*previous);
            DropFormQuestion(fSelected);
            fProtocolHandlers->TabLeft(fSelected);
            // Left now: its last use (#633).
            if (auto* previous = FindTabByID(fSelected); previous && !fRestoringSession) previous->lastUsed = TabUseNow();
            CloseTabCard();
            if (!forClose) TabLeft(fSelected);
            if (!forClose && !fRestoringSession) AutoPictureInPictureLeft(fSelected, id);
#endif
        }
        for (auto& tab : fTabs)
            tab.highlighted = tab.id != id && highlighted.contains(tab.id);
        fSelected = id;
#if SUMMIT_MODERN_WEBKIT
        ReplacePageChanged();
        PageToolsLeavePage();
        AutoPictureInPictureShown(id);
        LeaveSiteSearch();
        HideSuggestions();
        if (!forClose) fTabs[i].selectionOrder = ++fTabOrder;
        // A frozen tab wakes before it is shown; the one left starts its wait (#617).
        UpdateTabFreezing();
#endif
        // A hidden tab that is selected is back in the strip, as in Firefox.
        fTabs[i].hidden = false;
        // Tabs can be reordered (tabs.move) without moving their views, so
        // find the tab's own card rather than assuming the same position.
        ShowCard(fTabs[i].view);
#if SUMMIT_MODERN_WEBKIT
        RemoveSpaceCover();
#endif
#if SUMMIT_MODERN_WEBKIT
        // A page whose process ended while the tab was behind loads again;
        // the one that ended in front says what happened, and so does one
        // with a crash report to ask about.
        if (fTabs[i].processExited && fTabs[i].exitedInBackground && !fTabs[i].crashReport.path.empty()) {
            fTabs[i].exitedInBackground = false;
            ShowCrashView(fTabs[i]);
        } else if (fTabs[i].processExited && fTabs[i].exitedInBackground && !fRestoringSession) ReloadCrashedTab(fTabs[i], LoadStart::Summit);
        else if (fTabs[i].crashView) ShowCard(fTabs[i].crashView);
#endif
#if !SUMMIT_MODERN_WEBKIT
        SetCurrentWebView(fTabs[i].view);
        fTabs[i].view->WebPage()->ResendNotifications();
#else
        ShowTabStatus(fTabs[i]);
        // Not under a question about another address: Go Back loads it. Nor a
        // tab that closes with the others: its first load would count as a
        // page that went on, and the tab would stay.
        if (!fRestoringSession && !fTabs[i].safetyView && !fTabs[i].closeQueued && !fTabs[i].deferredURL.empty() && !HoldPage(fTabs[i])) {
            LoadDeferredTab(fTabs[i]);
            fWebKitContext->SetBrowserTabDiscarded(fTabs[i].view, false);
        }
        if (!forClose) fTabs[i].lastSelected = system_time();
        if (!forClose && !fRestoringSession) {
            auto& selections = fTabs[i].selections;
            selections.push_back(system_time());
            if (selections.size() > 20) selections.erase(selections.begin());
        }
        if (!fRestoringSession) fTabs[i].lastUsed = TabUseNow();
        fOpenerReturn.Selected(id);
        if (!forClose && !fRestoringSession && fTabs[i].certificate && !fTabs[i].certificate->asked)
            AskAboutCertificate(fTabs[i]);
        PutAwaySheets();
        ShowAuthenticationPrompt();
        ShowPasskeyPrompt();
        // Again once the address field shows this tab (WaitsBehind).
        if (!fAuthentications.empty()) BMessenger(this).SendMessage(kAuthenticationBehind);
        ClosePasskeyAutofill();
        CloseAutoFill();
        ProbeReader(fTabs[i]);
        ProbeTranslation(fTabs[i]);
#endif
#if SUMMIT_MODERN_WEBKIT
        // What stands in the page's place comes first: the focus goes to
        // what is shown.
        if (fTabs[i].errorView) ShowLoadErrorView(fTabs[i]);
        ShowUnloadedPage(fTabs[i]);
        ShowSafetyWarningCard(fTabs[i]);
        if (!StripKeepsFocus()) FocusShown(fTabs[i]);
#else
        fTabs[i].view->MakeFocus();
#endif
        fAddressOfPage = DisplayURL(fTabs[i].ShownURL());
        fAddress->SetText(fAddressOfPage.c_str());
        RefreshInternalPage(fTabs[i]);
#if SUMMIT_MODERN_WEBKIT
        // The dock shows this tab's tools, if they are docked.
        PlaceDockedDeveloperTools();
        ShowResponsiveDesign();
        SyncBrowserWindow();
        RefreshNoticeBar();
        UpdateKeepScreenAwake();
#endif
        RefreshChrome();
        AnnouncePointer();
        return;
    }
}

// Haiku sends a wheel notch to the view the pointer last moved over. When a
// window opens, or a tab's page view takes the place of another, under a
// pointer that has not moved since, there is no such view (or it is the hidden
// one), and every notch is dropped until the mouse happens to move. Putting
// the pointer back where it already is makes input_server send a mouse-moved
// event, which gives the notches a target without moving anything on screen.
void BrowserWindow::AnnouncePointer()
{
    BPoint where;
    uint32 buttons = 0;
    if (get_mouse(&where, &buttons) != B_OK || buttons || !Frame().Contains(where))
        return;
    set_mouse_position(static_cast<int32>(where.x), static_cast<int32>(where.y));
}
#if SUMMIT_MODERN_WEBKIT
static bool keepScreenAwakeTraced()
{
    static const bool traced = [] {
        const char* value = std::getenv("SUMMIT_KEEP_AWAKE_TRACE");
        return value && !std::strcmp(value, "1");
    }();
    return traced;
}

// A video with sound playing in the current tab, or a page's screen wake
// lock, keeps the screen on (#88): every 20 seconds the pointer is put where
// it already is, which input_server counts as use of the computer, as
// airTime and MediaPlayer do. The engine stops asking when the video pauses
// or ends, the lock is released, or the page is hidden.
void BrowserWindow::UpdateKeepScreenAwake()
{
    const auto* tab = ActiveTab();
    const bool wanted = tab && tab->keepScreenAwake;
    if (wanted == !!fKeepAwakeTimer) return;
    if (wanted) {
        BMessage kick(kKeepScreenAwake);
        fKeepAwakeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &kick, kKeepScreenAwakeInterval);
    } else
        fKeepAwakeTimer.reset();
    if (keepScreenAwakeTraced())
        std::fprintf(stderr, "Summit keep awake: %s (window %llu, tab %lld)\n", wanted ? "on" : "off",
            static_cast<unsigned long long>(fKey), static_cast<long long>(tab ? tab->id : 0));
}

// Only where the user can see the page, and not while a button is held (a
// drag would jump).
void BrowserWindow::KeepScreenAwake()
{
    const auto* tab = ActiveTab();
    if (!tab || !tab->keepScreenAwake || IsHidden() || IsMinimized() || !(Workspaces() & (1u << current_workspace())))
        return;
    BPoint where;
    uint32 buttons = 0;
    if (get_mouse(&where, &buttons) != B_OK || buttons)
        return;
    const bigtime_t idle = idle_time();
    set_mouse_position(static_cast<int32>(where.x), static_cast<int32>(where.y));
    if (keepScreenAwakeTraced())
        std::fprintf(stderr, "Summit keep awake: pointer kept at %.0f,%.0f at %lld (idle for %.1f s)\n", where.x, where.y,
            static_cast<long long>(system_time()), idle / 1000000.0);
}
#endif

void BrowserWindow::CloseTab(int64 id)
{
#if SUMMIT_MODERN_WEBKIT
    if (fClosingWindow) return;
    if (auto* row = FindTabByID(id); row && row->mirror) {
        fCloseShared = fTakeShared = row->sharedID;
        PublishSharedTabs();
        return;
    }
    if (fPreviewPage && id == fPreview.page) {
        FinishLinkPreview(id, false);
        return;
    }
    for (auto& tab : fTabs) {
        if (tab.id != id || tab.closeRequested || tab.closeQueued || tab.closeApproved) continue;
        tab.closeQueued = true;
        ContinueTabCloses();
        return;
    }
}

void BrowserWindow::StartCloseRequest(Tab& tab)
{
    SUMMIT_QUIT_TRACE("asking tab %lld to close", static_cast<long long>(tab.id));
    tab.closeQueued = false;
    tab.closeRequested = true;
    // Its back/forward list for Reopen Closed Tab (#627), while the page is
    // still there to ask.
    UpdateSessionState(tab);
    DropFormQuestion(tab.id);
    tab.view->RequestClose();
}

void BrowserWindow::ContinueTabCloses()
{
    if (fCloseCommitPending) return;
    if (fClosingWindow) { ContinueWindowClose(); return; }
    // One outstanding decision avoids overlapping beforeunload prompts and
    // lets a cancelled window close reset completed approvals safely.
    if (std::any_of(fTabs.begin(), fTabs.end(), [](const Tab& tab) { return tab.closeRequested; })) return;
    // A page can request window.close while another approval is committing.
    // Keep that completed approval queued instead of requesting it again.
    // Those that an import's Undo closes have no page to ask: all at once.
    for (const auto& tab : fTabs) {
        if (!tab.closeApproved) continue;
        std::vector<int64> together { tab.id };
        if (tab.imported < 0)
            for (const auto& other : fTabs) if (other.id != tab.id && other.closeApproved && other.imported < 0) together.push_back(other.id);
        CommitTabCloses(together, false);
        return;
    }
    for (auto& tab : fTabs) {
        if (!tab.closeQueued) continue;
        if (tab.imported < 0) {
            for (auto& other : fTabs) if (other.closeQueued && other.imported < 0) StartCloseRequest(other);
        } else StartCloseRequest(tab);
        return;
    }
    if (fImportUndone.IsValid()) TellImportDone(std::exchange(fImportUndone, {}));
}

BrowserWindow::CloseFocusState BrowserWindow::CaptureCloseFocus() const
{
    CloseFocusState state;
    state.selected = fSelected;
    for (const auto& tab : fTabs) {
        if (tab.highlighted) state.highlighted.insert(tab.id);
    }
    if (auto* focus = CurrentFocus()) state.focus = BMessenger(focus);
    state.address = fAddress->Text();
    fAddress->TextView()->GetSelection(&state.selectionStart, &state.selectionEnd);
    state.generation = fSelectionGeneration;
    return state;
}

void BrowserWindow::RestoreCloseFocus(const CloseFocusState& state)
{
    if (std::none_of(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == state.selected; })) return;
    SelectTab(state.selected, true, state.highlighted);
    fAddress->SetText(state.address.c_str());
    BLooper* looper = nullptr;
    if (auto* focus = dynamic_cast<BView*>(state.focus.Target(&looper)); focus && looper == this) {
        auto* tab = ActiveTab();
        if (tab && focus == tab->view) FocusShown(*tab);
        else focus->MakeFocus();
    }
    // BTextControl selects all text when its editor regains focus.
    fAddress->TextView()->Select(state.selectionStart, state.selectionEnd);
}

void BrowserWindow::WebKitClosePrompt(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    auto* tab = FindTab(sender);
    if (!tab || !tab->closeRequested) return;
    // The bridge sends this before the actual dialog message to this same
    // window looper, so making the card visible precedes native presentation.
    if (tab->id == fSelected) return;
    if (fClosingWindow) {
        if (!fClosePromptTab || !fWindowCloseFocus || fWindowCloseFocus->generation != fSelectionGeneration)
            fWindowCloseFocus = CaptureCloseFocus();
        fClosePromptTab = tab->id;
    } else if (!tab->closeFocus || tab->closeFocus->generation != fSelectionGeneration)
        tab->closeFocus = CaptureCloseFocus();
    SelectTab(tab->id, true);
}

void BrowserWindow::BeginWindowClose()
{
    if (fExtensionMenuCancelled) *fExtensionMenuCancelled = true;
    *fMenusCancelled = true;
    if (fClosingWindow) return;
    if (fPreviewPage) FinishLinkPreview(fPreview.page, false);
    if (fCloseCommitPending) { fWindowCloseQueued = true; return; }
    fWindowCloseQueued = false;
    fWindowCloseInvalidated = false;
    SUMMIT_QUIT_TRACE("window close begins (%zu tabs)", fTabs.size());
    // Approval is provisional until every tab agrees. Keep live documents,
    // undo state and the full saved session intact when any tab chooses Stay.
    // Each tab's back/forward list and scroll position as they are now (#627).
    for (auto& tab : fTabs) UpdateSessionState(tab);
    SaveSession();
    SUMMIT_QUIT_TRACE("session saved");
    fWindowCloseFocus = CaptureCloseFocus();
    fClosePromptTab = 0;
    for (const auto& tab : fTabs) {
        if (tab.closeRequested && tab.closeFocus && tab.closeFocus->generation == fSelectionGeneration && tab.id == fSelected) {
            fWindowCloseFocus = tab.closeFocus;
            fClosePromptTab = tab.id;
            break;
        }
    }
    fClosingWindow = true;
    ContinueWindowClose();
}

void BrowserWindow::ContinueWindowClose()
{
    if (!fClosingWindow || fCloseCommitPending) return;
    if (std::any_of(fTabs.begin(), fTabs.end(), [](const Tab& tab) { return tab.closeRequested; })) return;
    if (fWindowCloseInvalidated) {
        CancelWindowClose();
        fStatus->SetText("Close cancelled");
        return;
    }
    if (auto* selected = ActiveTab(); selected && !selected->closeApproved) {
        StartCloseRequest(*selected);
        return;
    }
    // One at a time, as a page can ask about unsaved work. Tabs without a
    // page have nothing to say: all of them at once, after the others.
    const auto empty = [](const Tab& tab) { return !tab.hasPage && !tab.deferredURL.empty(); };
    for (auto& tab : fTabs) {
        if (tab.closeApproved || empty(tab)) continue;
        StartCloseRequest(tab);
        return;
    }
    bool asked = false;
    for (auto& tab : fTabs) {
        if (tab.closeApproved) continue;
        StartCloseRequest(tab);
        asked = true;
    }
    if (asked) return;
    // The application asks about unfinished downloads before Summit quits.
    std::vector<int64> identifiers;
    for (const auto& tab : fTabs) identifiers.push_back(tab.id);
    CommitTabCloses(identifiers, true);
}

// Another page came after the tab was asked to close, such as the one that was
// loading: that page is asked too. One that never stops going on stays.
bool BrowserWindow::AskCloseAgain(Tab& tab)
{
    tab.closeOvertaken = false;
    if (fCloseCommitPending || tab.closeRepeats >= 20) return false;
    ++tab.closeRepeats;
    tab.closeApproved = false;
    StartCloseRequest(tab);
    return true;
}

void BrowserWindow::InvalidateWindowClose()
{
    if (!fClosingWindow) return;
    fWindowCloseInvalidated = true;
    // Keep the pending request owned by the window-close sequence until its
    // definitive reply. Resetting now could turn a late approval into an
    // ordinary tab-close event after cancellation.
    ContinueWindowClose();
}

bool BrowserWindow::PrepareNavigation()
{
    if (fCloseCommitPending && (fCommitWholeWindow
        || std::find(fCommitTabs.begin(), fCommitTabs.end(), fSelected) != fCommitTabs.end()))
        return false;
    ++fSelectionGeneration;
    InvalidateWindowClose();
    return true;
}

void BrowserWindow::CommitTabCloses(const std::vector<int64>& identifiers, bool wholeWindow)
{
    if (fCloseCommitPending) return;
    std::vector<BWebKitView*> views;
    for (auto id : identifiers) {
        auto found = std::find_if(fTabs.begin(), fTabs.end(), [id](const Tab& tab) { return tab.id == id; });
        if (found == fTabs.end()) return;
        views.push_back(found->view);
    }
    fCloseCommitPending = true;
    fCommitWholeWindow = wholeWindow;
    fCommitTabs = identifiers;
    BWebKitView::CommitClose(views, BMessenger(this), ++fCloseCommitIdentifier);
}

void BrowserWindow::WebKitCloseCommitted(const BMessage& message)
{
    uint64 identifier;
    bool closed;
    if (!fCloseCommitPending || message.FindUInt64("identifier", &identifier) != B_OK
        || identifier != fCloseCommitIdentifier || message.FindBool("closed", &closed) != B_OK) return;
    fCloseCommitPending = false;
    auto identifiers = std::exchange(fCommitTabs, { });
    SUMMIT_QUIT_TRACE("close committed: %s", closed ? "closed" : "kept");
    if (fCommitWholeWindow) {
        if (!closed) {
            bool again = false;
            if (!fWindowCloseInvalidated)
                for (auto& tab : fTabs) again |= tab.closeOvertaken && AskCloseAgain(tab);
            if (again) return;
            CancelWindowClose();
            fStatus->SetText("Close cancelled");
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        {
            std::vector<PageRecord> closed;
            for (const auto& tab : fTabs) if (auto page = ListedPage(tab); page && !GoneContainer(tab.container)) {
                closed.push_back(std::move(*page));
                closed.back().sessionState = tab.sessionState;
                closed.back().tabName = tab.name;
                closed.back().tabIcon = tab.icon;
                ClosedPlace place = PlaceOf(tab);
                place.selected = tab.id == fSelected;
                closed.back().closedPlace = std::make_shared<const ClosedPlace>(std::move(place));
            }
            if (!fQuittingApp) RecordClosedSession(closed, closed.size() > 1, 0);
        }
#endif
        for (auto& tab : fTabs) {
            tab.view->RemoveSelf();
            delete tab.view;
        }
        fTabs.clear();
        be_app->PostMessage(kPagesReleased);
        fSelected = 0;
        --sOpenWindows;
        SUMMIT_QUIT_TRACE("window's views deleted");
        if (fCloseWindowCommand) RespondToCommand(std::exchange(fCloseWindowCommand, 0), B_OK);
        BMessage ready(kWindowReadyToClose);
        ready.AddMessenger("window", BMessenger(this));
        be_app->PostMessage(&ready);
        return;
    }
    fManyTabs = identifiers.size() > 1;
    for (auto id : identifiers) {
        auto found = std::find_if(fTabs.begin(), fTabs.end(), [id](const Tab& tab) { return tab.id == id; });
        if (found == fTabs.end()) continue;
        auto focus = found->closeFocus;
        const bool restoreFocus = focus && id == fSelected && focus->generation == fSelectionGeneration;
        if (closed)
            FinishCloseTab(id);
        else if (!fWindowCloseQueued && found->closeOvertaken && AskCloseAgain(*found))
            continue;
        else {
            found->closeApproved = found->closeRequested = found->closeQueued = false;
            found->closeRepeats = 0;
            found->imported = 0;
            found->closeFocus.reset();
            found->view->ResetCloseRequest();
            TabCloseSettled(id, false);
        }
        if (restoreFocus) RestoreCloseFocus(*focus);
    }
    if (std::exchange(fManyTabs, false)) {
        SyncBrowserWindow();
        RefreshChrome();
    }
    if (!closed) { SaveSession(); fStatus->SetText("Close cancelled"); }
    if (fWindowCloseQueued) BeginWindowClose();
    else ContinueTabCloses();
}

void BrowserWindow::CancelWindowClose()
{
    for (auto& tab : fTabs) {
        tab.closeQueued = tab.closeRequested = tab.closeApproved = tab.closeOvertaken = false;
        tab.closeRepeats = 0;
        tab.closeFocus.reset();
        tab.view->ResetCloseRequest();
    }
    // Tab closes an extension asked for were absorbed by this window close.
    while (!fCloseCommands.empty()) TabCloseSettled(*fCloseCommands.front().tabs.begin(), false);
    fClosingWindow = false;
    fWindowCloseInvalidated = false;
    fWindowCloseQueued = false;
    fMenusCancelled = std::make_shared<std::atomic<bool>>(false);
    if (fWindowCloseFocus && fClosePromptTab == fSelected && fWindowCloseFocus->generation == fSelectionGeneration)
        RestoreCloseFocus(*fWindowCloseFocus);
    fWindowCloseFocus.reset();
    fClosePromptTab = 0;
    SaveSession();
    if (fCloseWindowCommand) RespondToCommand(std::exchange(fCloseWindowCommand, 0), B_CANCELED, { }, "The window was kept open.");
    BMessage cancelled(kWindowCloseCancelled);
    cancelled.AddMessenger("window", BMessenger(this));
    be_app->PostMessage(&cancelled);
}

void BrowserWindow::WebKitCloseResult(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    auto* tab = FindTab(sender);
    if (!tab) return;
    if (tab->id == fPreview.page) {
        if (message.what == B_WEBKIT_CLOSE_REQUESTED) FinishLinkPreview(tab->id, false);
        return;
    }
    SUMMIT_QUIT_TRACE("tab %lld %s", static_cast<long long>(tab->id), message.what == B_WEBKIT_CLOSE_CANCELLED ? "stays" : "may close");
    if (message.what == B_WEBKIT_CLOSE_CANCELLED) {
        if (!tab->closeRequested) return;
        if (tab->closeOvertaken && AskCloseAgain(*tab)) return;
        tab->closeRequested = false;
        tab->closeRepeats = 0;
        if (!fClosingWindow) TabCloseSettled(tab->id, false);
        if (fClosingWindow)
            CancelWindowClose();
        else {
            auto focus = std::exchange(tab->closeFocus, std::nullopt);
            if (focus && tab->id == fSelected && focus->generation == fSelectionGeneration)
                RestoreCloseFocus(*focus);
            // Not loaded because it was to close.
            if (tab = FindTab(sender); tab && tab->id == fSelected && !tab->safetyView && !tab->deferredURL.empty() && !HoldPage(*tab)) {
                LoadDeferredTab(*tab);
                fWebKitContext->SetBrowserTabDiscarded(tab->view, false);
            }
            SaveSession();
            ContinueTabCloses();
        }
        fStatus->SetText("Close cancelled");
        return;
    }
    tab->closeRequested = tab->closeQueued = tab->closeOvertaken = false;
    if (fClosingWindow) {
        tab->closeApproved = true;
        ContinueWindowClose();
        return;
    }
    tab->closeApproved = true;
    ContinueTabCloses();
}

// Every tab of a big close can come back (#818). The older ones without
// their back lists, once those take as much as the profile keeps of them.
template<typename Closed, typename State> static void LimitClosed(std::vector<Closed>& tabs, State state)
{
    constexpr size_t kMostClosedTabs = 1024;
    if (tabs.size() > kMostClosedTabs) tabs.erase(tabs.begin());
    size_t bytes = 0;
    for (auto tab = tabs.rbegin(); tab != tabs.rend(); ++tab) {
        auto& data = state(*tab);
        if (bytes + data.size() > kMaxSessionStateTotal) std::string().swap(data);
        else bytes += data.size();
    }
}

void BrowserWindow::FinishCloseTab(int64 id)
{
    if (id == fPreview.source) FinishLinkPreview(fPreview.page, false);
    if (fFullScreenTab == id) ExitPageFullScreen();
#endif
    for (size_t i = 0; i < fTabs.size(); ++i) {
        if (fTabs[i].id != id) continue;
        const bool selected = id == fSelected;
#if SUMMIT_MODERN_WEBKIT
        // Undo Tab Change (#724): the tabs closed together are one change.
        if (const bool bulk = fBulkClose.pending.contains(id); !fRedoneCloses.erase(id) && (!bulk || !fBulkClose.noted)) {
            NoteTabChange(!bulk ? "Close tab" : fBulkClose.pending.size() == 1 ? "Close tab" : "Close tabs");
            fBulkClose.noted = bulk;
        }
        // A tile's neighbour takes its focus (#336).
        const int64 nextTile = UntileTab(id, false);
        // An extension's successor, else the tab that opened it (#633).
        const int64 successor = fTabs[i].successor ? fTabs[i].successor : fOpenerReturn.AfterClose(id, fTabPrefs.returnToOpener);
        fOpenerReturn.Forget(id);
#endif
        // An off-the-record visit's tab cannot be reopened (#345).
#if SUMMIT_MODERN_WEBKIT
        const bool forgotten = fForgottenCloses.erase(id);
#else
        const bool forgotten = false;
#endif
        if (const auto page = ListedPage(fTabs[i]); page && !forgotten
#if SUMMIT_MODERN_WEBKIT
            && !GoneContainer(fTabs[i].container)
#endif
            ) {
#if SUMMIT_MODERN_WEBKIT
            UpdateSessionState(fTabs[i]);
            fClosedTabs.push_back({*page, fTabs[i].container, system_time(), id, i});
            fClosedTabs.back().page.sessionState = fTabs[i].sessionState;
            fClosedTabs.back().page.tabName = fTabs[i].name;
            fClosedTabs.back().page.tabIcon = fTabs[i].icon;
            fClosedTabs.back().page.closedPlace = std::make_shared<const ClosedPlace>(PlaceOf(fTabs[i]));
            fClosedDetails.push_back({i, page->url, page->title, fTabs[i].sessionState, fTabs[i].group, fTabs[i].container, id,
                fTabs[i].name, fTabs[i].icon, fTabs[i].space});
            LimitClosed(fClosedDetails, [](ClosedForUndo& closed) -> std::string& { return closed.sessionState; });
#else
            fClosedTabs.push_back({*page});
#endif
#if SUMMIT_MODERN_WEBKIT
            LimitClosed(fClosedTabs, [](ClosedTab& closed) -> std::string& { return closed.page.sessionState; });
#else
            if (fClosedTabs.size() > 25) fClosedTabs.erase(fClosedTabs.begin());
#endif
#if SUMMIT_MODERN_WEBKIT
            const auto called = fCommandCloses.extract(id);
            RecordClosedSession({fClosedTabs.back().page}, false, i,
                fBulkClose.pending.contains(id) ? &fBulkClose.batch : called ? called.mapped().get() : nullptr);
            // A temporary container's closed tab holds it a short while (#634).
            if (fClosedTabs.back().container && summit::Containers::Shared().IsTemporary(fClosedTabs.back().container)
                && !fClosedTemporaryTimer) {
                BMessage expire(kExpireClosedTemporaryTabs);
                fClosedTemporaryTimer = std::make_unique<BMessageRunner>(BMessenger(this), &expire, kClosedTemporaryTabLifetime, 1);
            }
#endif
        }
#if SUMMIT_MODERN_WEBKIT
        Containers::Shared().ForgetRouted(fTabs[i].messenger);
        // For the Undo of a bulk close (#633), with its back list.
        NoteTabClosing(fTabs[i], i);
        ReleasePage(fTabs[i]);
#else
        auto* webView = fTabs[i].view;
        if (selected) SetCurrentWebView(nullptr);
        webView->RemoveSelf();
        webView->Shutdown();
#endif
#if SUMMIT_MODERN_WEBKIT
        const std::string closedPin = fTabs[i].pinID;
        if (fShareJoined && fTabs[i].sharedID && !fClosingWindow) fSharedClosed.push_back(fTabs[i].sharedID);
        RemoveSharedPicture(fTabs[i]);
#endif
        fTabs.erase(fTabs.begin() + i);
#if SUMMIT_MODERN_WEBKIT
        // The space's pins stay (#1030): one of them is shown, and the
        // window does not close with its last ordinary tab.
        const int64 pin = selected && !fClosingWindow && !(nextTile && FindTabByID(nextTile)) && !(successor && FindTabByID(successor))
            ? PinToSelect(closedPin) : 0;
        if (fTabs.empty()) fSelected = 0;
        if (pin) SelectAfterRemoval(pin);
        else
#endif
        if (fTabs.empty()) {
            fSelected = 0;
#if SUMMIT_MODERN_WEBKIT
            // Closing the last tab closes the window when others remain open.
            if (!fClosingWindow && CountOpenWindows() > 1) PostMessage(B_QUIT_REQUESTED);
            else if (!fClosingWindow)
#endif
            {
                CreateTab(fPrivate ? NewTabAddress() : HomeAddress());
#if SUMMIT_MODERN_WEBKIT
                fStandInTab = fTabs.empty() ? 0 : fTabs.back().id;
                fStandInURL = fTabs.empty() ? "" : fTabs.back().url;
#endif
            }
        }
#if SUMMIT_MODERN_WEBKIT
        else if (selected && nextTile && FindTabByID(nextTile)) SelectAfterRemoval(nextTile);
        else if (!selected) ApplyTiling();
#endif
#if SUMMIT_MODERN_WEBKIT
        else if (selected) SelectAfterRemoval(TabAfterClose(i, successor));
#else
        else if (selected) SelectAfterRemoval(fTabs[std::min(i, fTabs.size() - 1)].id);
#endif
#if SUMMIT_MODERN_WEBKIT
        SyncBrowserWindow();
#endif
        RefreshChrome();
#if SUMMIT_MODERN_WEBKIT
        TabCloseSettled(id, true);
#endif
        return;
    }
}
void BrowserWindow::RunBookmarklet(const std::string& url)
{
    auto* tab = ActiveTab();
    if (!IsBookmarkletURL(url)) return;
    // Internal pages have a summit: stored URL even though the engine loads
    // generated files. Never give a saved script their browser privileges.
    if (!tab || !Bookmarkable(tab->url) || IsBookmarkletURL(tab->url) || tab->loading) {
        fStatus->SetText("Open a webpage before running this bookmarklet.");
        return;
    }
#if SUMMIT_MODERN_WEBKIT
    if (tab->processExited || tab->errorView || tab->readerActive || !tab->loadError.empty() || !tab->loadGeneration) {
        fStatus->SetText("This page cannot run bookmarklets.");
        return;
    }
    HideSuggestions();
    fAddressTyped.clear();
    fAddressShown = DisplayURL(tab->ShownURL());
    fAddress->SetText(fAddressShown.c_str());
    FocusShown(*tab);
    tab->view->RunBookmarklet(url.c_str(), BMessenger(this), kBookmarkletQuery, tab->loadGeneration);
    fStatus->SetText("Running bookmarklet…");
#else
    fStatus->SetText("Bookmarklets require Summit's modern engine.");
#endif
}
#if SUMMIT_MODERN_WEBKIT
// A new tab beside this one for what was entered in the address field, in the
// same container. Not for what opens no page.
void BrowserWindow::MakeTabForEntry(const std::string& text)
{
    const auto* tab = ActiveTab();
    if (!tab || !fWebApp.empty() || fSmall || fMobile || IsClosing()) return;
    const auto address = ResolveAddress(text, BookmarkKeywordOwns());
    if (!address.error.empty() || IsBookmarkletURL(address.url) || IsBookmarkQueryURL(address.url)
        || IsExternalScheme(URLScheme(address.url))) return;
    LeaveSiteSearch();
    // The tab keeps its own address in the field.
    fAddress->SetText(DisplayURL(tab->ShownURL()).c_str());
    int32 index = 0;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == tab->id) index = int32(i) + 1;
    fNewTabVisit = tab->offTheRecord;
    fNewTabWaits = true;
    CreateTab("about:blank", true, nullptr, index, 0, 0, 0, tab->container);
}
#endif

void BrowserWindow::Navigate(const std::string& text, bool resolved)
{
    const auto keyword = resolved ? std::optional<BookmarkNavigation>() : fShared->Read([&](const Profile& profile) { return profile.bookmarks.ResolveKeyword(text); });
    const auto query = keyword ? keyword->url : Trim(text);
    if (IsBookmarkQueryURL(query) && (!keyword || keyword->error.empty())) {
        const auto id = fShared->Read([&](const Profile& profile) {
            const auto* node = keyword ? profile.bookmarks.Find(keyword->bookmarkID) : profile.bookmarks.FindURL(query);
            return node && node->url == query ? node->id : int64_t(0);
        });
        if (id) ShowBookmarkQuery(id);
        else ShowError("Save this smart folder in Bookmarks before opening it.");
        return;
    }
    auto address = keyword ? Address{keyword->url, keyword->error, false} : ResolveAddress(text, BookmarkKeywordOwns());
    if (!address.error.empty()) { ShowError(address.error); return; }
#if SUMMIT_MODERN_WEBKIT
    // Tor windows search DuckDuckGo's onion service (#330).
    if (fTor && address.search) address.url = TorSearchURL(address.terms.empty() ? text : address.terms);
    else
#endif
    // Private windows may search with an engine of their own (#624), which a
    // tab off the record uses too (#778).
    if (Unrecorded(ActiveTab()) && address.search) address.url = SearchURL(address.terms.empty() ? Trim(text) : address.terms, true);
    if (keyword && IsBookmarkletURL(address.url)) { RunBookmarklet(address.url); return; }
#if SUMMIT_MODERN_WEBKIT
    if (fSpaceCover && !fSelected) {
        BMessage open(kNewTab);
        open.AddString("url", address.url.c_str());
        PostMessage(&open);
        return;
    }
    std::string httpOffer;
    address.url = TypedAddressToLoad(address, httpOffer);
#endif
    if (IsExternalScheme(URLScheme(address.url))) {
        if (auto* tab = ActiveTab()) fProtocolHandlers->Open(address.url, tab->id, tab->url);
        return;
    }
#if SUMMIT_MODERN_WEBKIT
    if (!PrepareNavigation()) return;
#endif
    if (auto* tab = ActiveTab()) {
#if SUMMIT_MODERN_WEBKIT
        tab->httpOffer = httpOffer;
        WatchTypedAddress(*tab, address.url, fNavigatingTyped && !keyword && !address.search && address.bang.empty());
        LeaveSiteSearch();
        // Browser-initiated navigation (including Home and protocol handlers)
        // uses a view configured for the destination extension.
        if ((!keyword || !keyword->post) && tab->RequiresNewView(address.url)) {
            ReplaceTabView(*tab, address.url);
            return;
        }
        // An address the user entered is theirs: a download it starts is not
        // the page's automatic one (#436), as Chrome counts only page-started ones.
        tab->downloadsSinceInput = 0;
#endif
        fAddress->SetText(DisplayURL(address.url).c_str());
        if (NavigationTraceEnabled()) {
            // Navigations that did not come from the key (a suggestion, the
            // MCP's navigate) are traced from here.
            if (!NavigationTraceStart() || system_time() - NavigationTraceStart() > 2000000)
                NavigationTraceBegin(0, "navigation");
            NavigationTrace("LoadURL %s", LoadableURL(address.url).c_str());
        }
#if SUMMIT_MODERN_WEBKIT
        if (!LeaveMissingContainer(*tab, address.url)) return;
#endif
        if (keyword && keyword->post) {
#if SUMMIT_MODERN_WEBKIT
            if (AskBeforeContact(*tab, address.url)) return;
            if (tab->view->LoadForm(address.url.c_str(), keyword->postData.c_str()) != B_OK) {
                ShowError("The bookmark's search request could not be opened.");
                return;
            }
#else
            ShowError("POST bookmark searches require Summit's modern engine.");
            return;
#endif
        } else {
#if SUMMIT_MODERN_WEBKIT
            if (!AskBeforeContact(*tab, address.url)) {
                tab->view->LoadURL(LoadableURL(address.url).c_str());
                tab->askedURL = address.url;
                tab->askedGeneration = tab->loadGeneration;
            }
#else
            tab->view->LoadURL(LoadableURL(address.url).c_str());
#endif
        }
        NavigationTrace("LoadURL returned");
        tab->pageRevision = fPagesRevision;
    }
}
void BrowserWindow::FrameMoved(BPoint where)
{
    BrowserWindowBase::FrameMoved(where);
    HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
    HideSearchButton();
    PlaceDockedDeveloperTools();
    CloseAutoFill();
    fWebKitContext->SetBrowserWindowFrame(BMessenger(this), Frame());
    ReportExtensionAnchors();
    ReportExtensionTabProperties();
#endif
}

void BrowserWindow::FrameResized(float width, float height)
{
    BrowserWindowBase::FrameResized(width, height);
    HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
    HideSearchButton();
#endif
    // A Tor window's page area keeps a rounded size (#462): after the user
    // resizes or zooms it, the window is fitted again once it stops changing.
    if (fTor && fTorSized) {
        BMessage resized(kTorResized);
        fTorResizeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &resized, 400000, 1);
    }
    if (fMobile) LayoutMobileChrome();
#if SUMMIT_MODERN_WEBKIT
    PlaceDockedDeveloperTools();
    if (fLiveFolders) fLiveFolders->FitHeight();
    CloseAutoFill();
    fWebKitContext->SetBrowserWindowFrame(BMessenger(this), Frame());
    ReportExtensionAnchors();
    ReportExtensionTabProperties();
#endif
}

void BrowserWindow::Minimize(bool minimize)
{
    BrowserWindowBase::Minimize(minimize);
#if SUMMIT_MODERN_WEBKIT
    // Extensions' Window.state.
    ReportExtensionTabProperties();
#endif
}

void BrowserWindow::AddressModified()
{
    auto* textView = fAddress->TextView();
    if (!textView->IsFocus()) {
        // The page or a tab set the field.
        HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
        LeaveSiteSearch();
#endif
        fAddressTyped.clear();
        fAddressShown.clear();
        fAutofill = { };
        return;
    }
    const std::string text = fAddress->Text();
    // Changes made here (a completion, a suggestion chosen with the arrow
    // keys) come back as modifications too.
    if (text == fAddressShown) return;
    if (const int32 selected = fSuggestions->Selected(); selected >= 0 && text == fSuggestions->Rows()[selected].fill) return;
#if SUMMIT_MODERN_WEBKIT
    // An address being typed is a navigation soon, most often to another
    // site, which runs in a web process of its own: have one started while
    // the user types rather than after Enter (0.15 s on the laptop).
    if (auto* tab = ActiveTab(); tab && tab->view && system_time() - fProcessPrewarmedAt > 1000000) {
        fProcessPrewarmedAt = system_time();
        tab->view->PrewarmProcess();
    }
#endif
    int32 start = 0, end = 0;
    textView->GetSelection(&start, &end);
    // Only typing forward at the end completes; deleting (Backspace, which
    // leaves a prefix of what was there) keeps what was typed, as in Firefox.
    // Typing over a selected address is typing forward too.
    const bool deleted = text.size() <= fAddressTyped.size() && fAddressTyped.compare(0, text.size(), text) == 0;
    const bool forward = start == end && end == static_cast<int32>(text.size()) && !deleted
        && !static_cast<AddressControl*>(fAddress)->Pasted();
    fAddressTyped = text;
    fAddressShown = text;
    fAutofill = { };
    fAddressUndo.Changed(text);
    ShowSuggestions(text, forward);
}

void BrowserWindow::StepAddress(bool redo)
{
#if SUMMIT_MODERN_WEBKIT
    if (fSiteSearch.Active() || !fOmniboxExtension.empty()) return;
    // All tabs were just closed: the empty tab's address has the focus, and
    // nothing to take back but that (#920).
    if (!redo && !AddressCanUndo() && fTabChanges.CanUndo() && fSelected && UnusedStandInTab() == fSelected) {
        StepTabChange(false);
        return;
    }
#endif
    const auto text = redo ? fAddressUndo.Redo() : fAddressUndo.Undo();
    if (!text) return;
    HideSuggestions();
    fAutofill = { };
    fAddressTyped = fAddressShown = *text;
    fAddress->SetText(text->c_str());
    fAddress->TextView()->Select(text->size(), text->size());
    fAddress->TextView()->ScrollToSelection();
}

std::function<bool(std::string_view)> BrowserWindow::BookmarkKeywordOwns() const
{
    // A "!word" a bookmark keyword has is the keyword's, not a bang (#624).
    return [this](std::string_view word) {
        return fShared->Read([&](const Profile& profile) { return profile.bookmarks.ResolveKeyword(word).has_value(); });
    };
}

std::vector<OpenTab> BrowserWindow::SuggestibleTabs()
{
    std::vector<OpenTab> tabs;
    const auto* current = ActiveTab();
    if (!current) return tabs;
    size_t position = 0;
    for (const auto* listed : ListedTabs(false)) {
        const auto& tab = *listed;
#if SUMMIT_MODERN_WEBKIT
        if (tab.hidden) continue;
#endif
        ++position;
        if (tab.id == fSelected) continue;
        std::string label = "Tab " + std::to_string(position);
#if SUMMIT_MODERN_WEBKIT
        if (tab.offTheRecord != current->offTheRecord || tab.closeQueued || tab.closeRequested) continue;
        if (tab.container)
            if (auto container = Containers::Shared().Find(tab.container)) label += " · " + container->name;
        if (const auto group = groups::FullTitle(CoreGroups(), tab.group); !group.empty()) label += " · " + group;
        // Its own name (#712), findable by the page's title too.
        if (!tab.name.empty() && !tab.ShownTitle().empty() && tab.name != tab.ShownTitle()) label += " · " + tab.ShownTitle();
        tabs.push_back({tab.id, tab.ShownURL(), TabListTitle(tab), std::move(label), {}, tab.container != current->container});
#else
        tabs.push_back({tab.id, tab.url, tab.title, std::move(label)});
#endif
    }
    return tabs;
}

bool BrowserWindow::ChooseAddressAction(int32 index)
{
    if (index < 0 || !fSuggestions->IsShowing() || size_t(index) >= fSuggestions->Rows().size()) return false;
    const auto& row = fSuggestions->Rows()[index];
    if (const int64 id = row.tabID) {
        HideSuggestions();
        if (HasOpenTab(SuggestibleTabs(), id)) {
#if SUMMIT_MODERN_WEBKIT
            ExpandGroupsOf(*FindTabByID(id));
#endif
            SelectTab(id);
        }
        return true;
    }
#if SUMMIT_MODERN_WEBKIT
    if (row.kind == SuggestionRow::Kind::Space || row.kind == SuggestionRow::Kind::PinFolder) {
        const std::string id = row.command;
        const bool folder = row.kind == SuggestionRow::Kind::PinFolder;
        RevertAddress();
        GoToPlace(id, folder);
        return true;
    }
    // The command palette (#631): a command runs; the calculator's result
    // goes to the clipboard.
    if (row.kind == SuggestionRow::Kind::Command) {
        const std::string id = row.command, typed = row.fill;
        if (!RunCommand(id, typed)) fStatus->SetText("That command is not available here");
        return true;
    }
    if (row.kind == SuggestionRow::Kind::Calculator) {
        const std::string result = row.url;
        HideSuggestions();
        CopyToClipboard(result);
        fStatus->SetText(("Copied " + result).c_str());
        return true;
    }
#endif
    if (row.engineID.empty()) return false;
    const auto url = fTor ? std::string() : SearchOnce(row.engineID, row.fill, Unrecorded(ActiveTab()));
    HideSuggestions();
    if (!url.empty()) {
#if SUMMIT_MODERN_WEBKIT
        if (std::exchange(fEntryInNewTab, false)) MakeTabForEntry(url);
#endif
        Navigate(url, true);
        if (auto* tab = ActiveTab()) FocusShown(*tab);
    } else fStatus->SetText("Search engine no longer available");
    return true;
}

namespace {
// The name of a page's site, as "Never suggest" keeps it.
std::string SuggestionSite(const std::string& url)
{
    const auto host = AddressHost(url);
    return host.starts_with("www.") ? host.substr(4) : host;
}
}

// A page that the list offers goes from the history, or its site from the
// list and the completion for good (#1365).
void BrowserWindow::RemoveSuggestion(const std::string& url, bool never)
{
    if (never) {
        fShared->Change([&](Profile& profile) -> uint32 { return profile.NeverSuggest(url) ? SharedProfile::kSettingsChanged : 0; });
        fStatus->SetText((SuggestionSite(url) + " is no longer suggested. Settings › Privacy has the list.").c_str());
    } else {
        fShared->RemovePage(HistoryContainer(), url, BMessenger());
        fStatus->SetText("Removed from the history.");
    }
    if (!fAddress->TextView()->IsFocus()) return;
    auto* textView = fAddress->TextView();
    const std::string typed = fAddressTyped;
    textView->SetText(typed.c_str());
    textView->Select(typed.size(), typed.size());
    ShowSuggestions(typed, false);
}

void BrowserWindow::ShowSuggestions(const std::string& typed, bool complete)
{
#if SUMMIT_MODERN_WEBKIT
    fSearchSuggestions.Stop();
    // An extension's keyword (omnibox, #391): its suggestions instead.
    if (fAddress->TextView()->IsFocus() && fSiteSearch.Active()) {
        ShowSiteSuggestions(typed);
        return;
    }
    if (fAddress->TextView()->IsFocus() && ShowOmniboxSuggestions(typed)) return;
#endif
    if (Trim(typed).empty() || !fAddress->TextView()->IsFocus()) {
        HideSuggestions();
        return;
    }
    std::optional<BookmarkNavigation> keyword;
    bool openTabFirst = false;
    const bool recorded = !fPrivate && !fTor && ActiveTab() && !Unrecorded(*ActiveTab());
    auto matches = fShared->ReadFor(HistoryContainer(), [&](const Profile& profile, const Profile& records) {
        keyword = profile.bookmarks.ResolveKeyword(typed);
        if (keyword && !keyword->error.empty()) return AddressMatches{};
        openTabFirst = profile.openTabFirst;
        const std::vector<PageRecord> empty;
        auto found = MatchAddress(fPrivate || fTor ? empty : records.history, profile.bookmarks.Pages(), typed, std::time(nullptr), 8, complete && !keyword,
            profile.neverSuggest);
        // Where typed addresses led (#722).
        if (!keyword && recorded) AddTypedRedirects(found, records.typedRedirects, typed, 8, complete, profile.neverSuggest);
        return found;
    });
    if (keyword && !keyword->error.empty()) { HideSuggestions(); return; }
    if (!keyword) {
        AddEmailSite(matches, typed, 8);
        const auto tabs = SuggestibleTabs();
        AddOpenTabs(matches, tabs, typed, 8);
#if SUMMIT_MODERN_WEBKIT
        if (SpacesOn() && !fMobile && !Unrecorded(ActiveTab()))
            fShared->Read([&](const Profile& profile) { AddPlaces(matches, profile, typed, 8, ActiveSpace().id); });
#endif
        if (openTabFirst) PreferOpenTab(matches, tabs, typed, 8);
    }
    if (!matches.fill.Empty()) {
        fAutofill = matches.fill;
        fAddressShown = fAutofill.text;
        auto* textView = fAddress->TextView();
        textView->Insert(typed.size(), fAutofill.text.c_str() + typed.size(), fAutofill.text.size() - typed.size());
        textView->Select(typed.size(), fAutofill.text.size());
    }
    const auto provider = SuggestionSearchEngine(fTor, Unrecorded(ActiveTab()));
    AddressListParts parts;
    parts.typed = typed;
    parts.provider = provider;
    parts.matches = matches;
    parts.limit = AddressSuggestions::kMaximumRows;
    if (keyword)
        parts.keyword = Suggestion { keyword->url, keyword->title, Suggestion::Kind::Bookmark };
    else {
        parts.address = ResolveAddress(typed, BookmarkKeywordOwns());
        for (const auto& bang : bangs::Suggest(typed, 8))
            if (bang.fill != Trim(typed))
                parts.bangs.push_back({ bang.fill, "!" + bang.trigger, Suggestion::Kind::Search, 0, 0, bang.name + " · " + bang.host });
        if (!fTor) parts.engines = SearchChoices(typed, Unrecorded(ActiveTab()));
#if SUMMIT_MODERN_WEBKIT
        if (parts.address.bang.empty()) parts.commands = CommandRows(typed);
#endif
    }
    const auto ordered = AddressRows(std::move(parts));
    std::vector<SuggestionRow> rows;
    using What = AddressRow::What;
    for (const auto& entry : ordered) {
        const auto& page = entry.item;
        SuggestionRow row;
        row.fill = typed;
        switch (entry.what) {
        case What::Go:
            row.kind = SuggestionRow::Kind::Visit;
            row.title = "Go to " + ShortAddress(page.url);
            row.detail = page.title;
            row.url = page.url;
            if (!fAutofill.Empty()) row.fill = fAutofill.text;
            break;
        case What::Keyword:
            row.kind = SuggestionRow::Kind::Bookmark;
            row.title = page.title.empty() ? ShortAddress(page.url) : page.title;
            row.detail = "Bookmark shortcut · " + ShortAddress(page.url);
            row.url = typed; // Keep the shortcut so a click submits its POST data.
            break;
        case What::Bang:
            row.kind = SuggestionRow::Kind::Search;
            row.title = page.title;
            row.detail = "Bang · " + ShortAddress(page.url);
            row.url = typed;
            break;
        case What::BangHint:
        case What::Suggested:
            row.kind = SuggestionRow::Kind::Search;
            row.title = page.title;
            row.detail = page.label;
            row.url = row.fill = page.url;
            break;
        case What::Search:
            row.kind = SuggestionRow::Kind::Search;
            row.title = page.title;
            row.detail = "Search with " + entry.engine.name;
            row.url = entry.engine.URL(page.title);
            break;
        case What::Page:
            if (page.kind == Suggestion::Kind::Space || page.kind == Suggestion::Kind::PinFolder) {
                const bool folder = page.kind == Suggestion::Kind::PinFolder;
                row.kind = folder ? SuggestionRow::Kind::PinFolder : SuggestionRow::Kind::Space;
                row.title = "Go to " + page.title;
                row.detail = !folder ? "Space" : "Folder of pinned tabs · " + (page.label.empty() ? "Favorites" : page.label);
                row.command = page.command;
                break;
            }
            row.kind = page.kind == Suggestion::Kind::Bookmark ? SuggestionRow::Kind::Bookmark : SuggestionRow::Kind::History;
            row.title = page.title.empty() ? ShortAddress(page.url) : page.title;
            row.detail = ShortAddress(page.url);
            row.url = page.url;
            row.fill = DisplayURL(page.url);
            row.removable = recorded && !page.tabID && page.kind == Suggestion::Kind::History;
            row.avoidable = recorded && !page.tabID;
            if (page.tabID) {
                row.tabID = page.tabID;
                row.title = "Switch to " + page.label + " · " + row.title;
                row.url.clear(); // Selection uses the tab ID. Never preconnect.
            }
            if (page.kind == Suggestion::Kind::Site) {
                row.kind = SuggestionRow::Kind::Site;
                row.detail = "Visit";
            }
            row.icon = fFavicons->Icon(page.url);
#if SUMMIT_MODERN_WEBKIT
            // An unloaded tab faded (#632).
            if (const auto* tab = page.tabID ? FindTabByID(page.tabID) : nullptr) row.icon = TabListIcon(*tab);
#endif
            if (entry.enter && page.tabID) {
                row.fill = fAddressShown;
                row.preferred = true;
            }
            break;
        case What::Command:
            if (page.kind == Suggestion::Kind::Calculator) {
                row.kind = SuggestionRow::Kind::Calculator;
                row.title = page.title;
                row.detail = "Enter copies " + page.url;
                row.url = page.url;
            } else if (page.kind == Suggestion::Kind::QuickCreate) {
                row.kind = SuggestionRow::Kind::Visit;
                row.title = page.title;
                row.detail = ShortAddress(page.url);
                row.url = row.fill = page.url;
            } else {
                const auto* command = commands::Find(page.command);
                row.kind = SuggestionRow::Kind::Command;
                row.title = page.title;
                row.detail = command && (commands::IsSettings(*command) || commands::IsSetting(*command)) ? "Settings" : "";
                row.command = page.command;
                row.shortcut = page.label;
            }
            break;
        case What::Engine:
            row.kind = SuggestionRow::Kind::Search;
            row.title = "Search with " + entry.engine.name;
            row.detail = typed;
            row.engineID = entry.engine.id;
            break;
        case What::SiteSearch:
            continue; // Tab is a hint on the first row on air/OS.
        }
        rows.push_back(std::move(row));
    }
#if SUMMIT_MODERN_WEBKIT
    fLateSearchPlace = LateSearchPlace(ordered, -1);
    if (!keyword && !rows.empty() && rows.front().shortcut.empty())
        rows.front().shortcut = SiteSearchHint(fAddressShown);
#endif
    // Completing a page can warm its connection. Leave search providers
    // alone until the user has chosen one.
    if (!rows.empty() && !fAutofill.Empty()) PreconnectTo(rows.front().url);
    // Only a guess at what Enter does, and nothing else: not worth a list.
    if (rows.size() == 1 && rows.front().kind == SuggestionRow::Kind::Visit && fAutofill.Empty() && rows.front().shortcut.empty()) {
        HideSuggestions();
        return;
    }
    fSuggestions->Show(fAddress->ConvertToScreen(fAddress->Bounds()), std::move(rows));
#if SUMMIT_MODERN_WEBKIT
    SearchSuggestionsFor(typed, provider, std::move(matches));
#endif
}

void BrowserWindow::HideSuggestions()
{
#if SUMMIT_MODERN_WEBKIT
    fSearchSuggestions.Stop();
#endif
    if (fSuggestions) fSuggestions->Hide();
}

void BrowserWindow::PreconnectTo(const std::string& url)
{
#if SUMMIT_MODERN_WEBKIT
    // Private windows tell no server what is being typed, nor does the
    // profile that preloads nothing (#416).
    if (fPrivate || !fAids.preloadPages || url.rfind("https://", 0) != 0) return;
    auto* tab = ActiveTab();
    if (!tab || !tab->view || Unrecorded(*tab)) return;
    const std::string origin = url.substr(0, url.find_first_of("/?#", 8));
    // An idle connection stays open for about two minutes; asking again
    // while typing on costs a message for nothing.
    const bigtime_t now = system_time();
    if (fPreconnected.size() > 64) fPreconnected.clear();
    bigtime_t& last = fPreconnected[origin];
    if (last && now - last < 10000000) return;
    // Not where a question comes first.
    if (QuestionFor(*tab, url) != ContactQuestion::None || QuestionFor(*tab, origin + "/") != ContactQuestion::None) return;
    last = now;
    tab->view->Preconnect((origin + "/").c_str());
#else
    (void)url;
#endif
}

std::string BrowserWindow::AddressTarget() const
{
    const std::string text = fAddress->Text();
    if (const int32 selected = fSuggestions->Selected(); fSuggestions->IsShowing() && selected >= 0
        && text == fSuggestions->Rows()[selected].fill)
        return fSuggestions->Rows()[selected].url;
    if (!fAutofill.Empty() && text == fAutofill.text) return fAutofill.url;
    return text;
}

#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::ShowSiteSearchChip()
{
    static_cast<AddressControl*>(fAddress)->SetSiteSearch(fSiteSearch.Label());
}
#endif

bool BrowserWindow::AddressKey(char key)
{
    auto* textView = fAddress->TextView();
    // Shows text in the field without it counting as typed.
    auto show = [&](const std::string& text, int32 selectFrom) {
        textView->SetText(text.c_str());
        textView->Select(std::min<int32>(selectFrom, text.size()), text.size());
        textView->ScrollToSelection();
    };
    switch (key) {
    case B_DOWN_ARROW:
    case B_UP_ARROW: {
        if (!fSuggestions->IsShowing()) {
            if (key != B_DOWN_ARROW || fAddressTyped.empty()) return false;
            ShowSuggestions(fAddressTyped);
            return fSuggestions->IsShowing();
        }
        // The typed text and the rows form a cycle.
        const int32 count = fSuggestions->Rows().size();
        int32 position = fSuggestions->Selected() + 1;
        position = key == B_DOWN_ARROW ? (position + 1) % (count + 1) : (position + count) % (count + 1);
        fSuggestions->Select(position - 1);
        if (position == 0) show(fAddressShown, fAddressTyped.size());
        else {
            show(fSuggestions->Rows()[position - 1].fill, INT32_MAX);
            const auto& row = fSuggestions->Rows()[position - 1];
            if (row.kind != SuggestionRow::Kind::Search) PreconnectTo(row.url);
        }
        return true;
    }
    case B_ESCAPE:
#if SUMMIT_MODERN_WEBKIT
        // Escape leaves an extension's keyword mode (onInputCancelled).
        EndOmnibox(true);
        if (fSiteSearch.Active()) {
            LeaveSiteSearch(true);
            return true;
        }
#endif
        if (fSuggestions->IsShowing()) {
            const bool rowSelected = fSuggestions->Selected() >= 0;
            HideSuggestions();
            if (rowSelected) show(fAddressShown, fAddressTyped.size());
            return true;
        }
        // A second Escape puts the page's address back.
        if (auto* tab = ActiveTab()) {
            fAutofill = { };
#if SUMMIT_MODERN_WEBKIT
            // With nothing typed to give up, Escape stops the page (#813).
            if (tab->loading && textView->Text() == DisplayURL(tab->url)) PostMessage(kStopLoading);
            fAddressOfPage = DisplayURL(tab->ShownURL());
            fAddressTyped = fAddressShown = fAddressOfPage;
#else
            fAddressTyped = fAddressShown = DisplayURL(tab->url);
#endif
            show(fAddressShown, 0);
            fAddressUndo.Changed(fAddressShown);
#if SUMMIT_MODERN_WEBKIT
            // With the chrome hidden (#630) the page has the keys again,
            // and the toolbar goes.
            if (ChromeHides()) FocusShown(*tab);
#endif
            return true;
        }
        return false;
    case B_TAB:
#if SUMMIT_MODERN_WEBKIT
        if (EnterSiteSearch()) return true;
#endif
        HideSuggestions();
        return false;
#if SUMMIT_MODERN_WEBKIT
    case B_BACKSPACE:
        // Only in the empty field.
        if (!fSiteSearch.Active()) return false;
        LeaveSiteSearch(true);
        return true;
    case B_DELETE: {
        // Shift+Delete on a page of the history (#1365), or on an extension's
        // deletable suggestion (onDeleteSuggestion).
        const int32 selected = fSuggestions->Selected();
        if (!fSuggestions->IsShowing() || selected < 0) return false;
        const auto& row = fSuggestions->Rows()[selected];
        if (row.removable) {
            RemoveSuggestion(row.url, false);
            return true;
        }
        if (fOmniboxExtension.empty()) return false;
        if (row.kind != SuggestionRow::Kind::Extension || !row.deletable) return false;
        const std::string event = nlohmann::json{{"text", row.content}}.dump();
        fWebKitContext->NotifyExtensionUIEvent(fOmniboxExtension.c_str(), "omnibox.deleteSuggestion", event.c_str());
        std::erase_if(fOmniboxSuggestions, [&](const OmniboxSuggestion& suggestion) { return suggestion.content == row.content; });
        show(fAddressShown, fAddressTyped.size());
        ShowSuggestions(fAddressTyped);
        return true;
    }
#endif
    }
    return false;
}
#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::SyncBrowserWindow(const std::vector<int64>& moved)
{
    if (fManyTabs) return;
    NormalizeTabGroups();
    // Tabs on their way to another window: extensions know a tab by the same
    // identifier only when that window has it before it is gone from here.
    if (fTabsLeaving && !fClosingWindow && !fTabs.empty()) {
        fMovedWhileLeaving.insert(fMovedWhileLeaving.end(), moved.begin(), moved.end());
        ReportTabGroups();
        return;
    }
    std::vector<BWebKitView*> views;
    std::vector<BWebKitView*> highlightedViews;
    views.reserve(fTabs.size());
    for (auto& tab : fTabs) {
        // An off-the-record visit's page (#345) is in a session of its own,
        // which extensions are not told of.
        if (tab.offTheRecord || tab.mirror) continue;
        views.push_back(tab.view);
        if (tab.highlighted)
            highlightedViews.push_back(tab.view);
    }
    auto* active = FindTabByID(SelectedTabID());
    if (active && (active->mirror || active->offTheRecord)) active = nullptr;
    // The window's type and state, and its tabs' hidden and split view
    // state, before the tabs: windows.onCreated and tabs.onCreated see them.
    ReportExtensionTabProperties();
    std::vector<BWebKitView*> movedViews;
    for (auto id : moved) {
        if (auto* tab = FindTabByID(id); tab && !tab->offTheRecord)
            movedViews.push_back(tab->view);
    }
    fWebKitContext->SetBrowserWindowTabSelection(BMessenger(this), views, active ? active->view : nullptr, IsActive(), movedViews, highlightedViews);
    // Its tab groups, after its tabs (extensions' tabGroups).
    if (!views.empty()) ReportTabGroups();
    // Extensions' Window.left/top/width/height.
    if (!views.empty()) fWebKitContext->SetBrowserWindowFrame(BMessenger(this), Frame());
    // Registration is dispatched to the application looper. A queued window
    // invalidation also works during construction on the application thread.
    if (fExtensionsEnabled) PostMessage(B_WEBKIT_EXTENSION_ACTIONS_CHANGED);
}

void BrowserWindow::RespondToCommand(uint64 identifier, status_t status, const std::vector<BWebKitView*>& views, const char* error)
{
    fWebKitContext->RespondToBrowserCommand(identifier, status, views, error);
}

void BrowserWindow::LoadForPage(Tab& tab, const std::string& url)
{
    if (!LeaveMissingContainer(tab, url)) return;
    if (AskBeforeContact(tab, url)) return;
    if (!tab.deferredURL.empty()) {
        // Instead of the page that waited in the tab.
        tab.deferredURL.clear();
        RemoveUnloadedPage(tab);
        fWebKitContext->SetBrowserTabDiscarded(tab.view, false);
    }
#ifdef B_WEBKIT_HAS_LOAD_FOR_PAGE
    tab.view->LoadURLForPage(url.c_str());
#else
    tab.view->LoadURL(url.c_str());
#endif
}

bool BrowserWindow::PrepareTabNavigation(const Tab& tab)
{
    // A tab whose close is being committed no longer accepts navigation.
    if (fCloseCommitPending && (fCommitWholeWindow
        || std::find(fCommitTabs.begin(), fCommitTabs.end(), tab.id) != fCommitTabs.end()))
        return false;
    if (tab.id == fSelected) ++fSelectionGeneration;
    InvalidateWindowClose();
    return true;
}

void BrowserWindow::TabOpenedForCommand(uint64 command, Tab* tab, const std::string& error)
{
    auto found = std::find_if(fOpenCommands.begin(), fOpenCommands.end(),
        [command](const OpenCommand& pending) { return pending.identifier == command; });
    if (found == fOpenCommands.end()) return; // The engine stopped waiting.
    if (tab) {
        found->views.push_back(tab->view);
        tab->openInReader = found->reader;
        if (found->window && found->restoredSession.empty()) fExtensionWindowTabs[found->extension].push_back(tab->id);
    } else if (found->error.empty()) found->error = error;
    if (found->pending && --found->pending) return;
    auto finished = std::move(*found);
    fOpenCommands.erase(found);
    if (finished.views.empty()) RespondToCommand(finished.identifier, B_ERROR, { }, finished.error.c_str());
    else if (!finished.restoredSession.empty())
        fWebKitContext->RespondToBrowserCommandWithViewsAndData(finished.identifier, B_OK, finished.views, finished.restoredSession.c_str());
    else RespondToCommand(finished.identifier, B_OK, finished.views);
}

void BrowserWindow::TabCloseSettled(int64 id, bool closed)
{
    BulkCloseSettled(id);
    for (auto& entry : fExtensionWindowTabs)
        if (closed) std::erase(entry.second, id);
    for (auto command = fCloseCommands.begin(); command != fCloseCommands.end();) {
        if (!command->tabs.contains(id)) { ++command; continue; }
        if (!closed) {
            // One kept tab fails the whole request, like a rejected tabs.remove().
            const auto identifier = command->identifier;
            command = fCloseCommands.erase(command);
            RespondToCommand(identifier, B_CANCELED, { }, "The tab was kept open.");
            continue;
        }
        command->tabs.erase(id);
        if (!command->tabs.empty()) { ++command; continue; }
        const auto identifier = command->identifier;
        command = fCloseCommands.erase(command);
        RespondToCommand(identifier, B_OK);
    }
}

void BrowserWindow::CloseTabsForCommand(uint64 identifier, const std::vector<int64>& tabs, bool clearHighlightsOnActiveClose)
{
    if (fClosingWindow) { RespondToCommand(identifier, B_BUSY, { }, "The window is closing."); return; }
    CloseCommand command;
    command.clearHighlightsOnActiveClose = clearHighlightsOnActiveClose;
    command.identifier = identifier;
    for (auto id : tabs)
        if (std::any_of(fTabs.begin(), fTabs.end(), [id](const Tab& tab) { return tab.id == id; })) command.tabs.insert(id);
    // Tabs that are already gone count as closed.
    if (command.tabs.empty()) { RespondToCommand(identifier, B_OK); return; }
    const auto pending = command.tabs;
    fCloseCommands.push_back(std::move(command));
    if (pending.size() > 1) {
        const auto together = std::make_shared<uint64_t>(0);
        for (auto id : pending) fCommandCloses[id] = together;
    }
    // The usual asynchronous handshake runs beforeunload one tab at a time and
    // never blocks this looper; its outcome arrives through TabCloseSettled.
    for (auto id : pending) CloseTab(id);
}

void BrowserWindow::ApplyCommandFrame(const BMessage& message)
{
    // left, top, width, height in screen pixels; NaN or absent keeps a member.
    BRect frame = Frame();
    const double left = message.GetDouble("left", NAN), top = message.GetDouble("top", NAN);
    const double width = message.GetDouble("width", NAN), height = message.GetDouble("height", NAN);
    if (!std::isnan(left) || !std::isnan(top))
        MoveTo(std::isnan(left) ? frame.left : static_cast<float>(left), std::isnan(top) ? frame.top : static_cast<float>(top));
    if (!std::isnan(width) || !std::isnan(height)) {
        float minWidth, maxWidth, minHeight, maxHeight;
        GetSizeLimits(&minWidth, &maxWidth, &minHeight, &maxHeight);
        const float w = std::isnan(width) ? frame.Width() : std::clamp(static_cast<float>(width) - 1, minWidth, maxWidth);
        const float h = std::isnan(height) ? frame.Height() : std::clamp(static_cast<float>(height) - 1, minHeight, maxHeight);
        ResizeTo(w, h);
    }
    fWebKitContext->SetBrowserWindowFrame(BMessenger(this), Frame());
}

void BrowserWindow::OpenTabsForCommand(const BMessage& message, uint64 identifier, bool window)
{
    // WebDriver's browsing contexts (BWebKitContext::EnableRemoteAutomation).
    if (message.GetBool("automation", false)) MarkAutomated();
    OpenCommand command;
    command.identifier = identifier;
    command.window = window;
    command.extension = message.GetString("extension_identifier", "");
    command.reader = !window && message.GetBool("reader", false);
    command.restoredSession = message.GetString("restored_session", "");
    std::vector<std::string> urls;
    const char* url = nullptr;
    for (int32 i = 0; message.FindString("url", i, &url) == B_OK; ++i) urls.push_back(url);
    bool select = window || message.GetBool("active", true);
    if (window) {
        // windows.create({left, top, width, height}).
        ApplyCommandFrame(message);
        // Firefox's titlePreface, and the focus it may take from now on
        // (windows.create({focused: false}) opened it behind).
        fTitlePreface = message.GetString("title_preface", "");
        if (Flags() & B_AVOID_FOCUS) SetFlags(Flags() & ~B_AVOID_FOCUS);
        // The application made this window for windows.create() (empty): its
        // pages open as tabs here, and the existing tabs it names are ours.
        BMessenger view;
        for (int32 i = 0; message.FindMessenger("view", i, &view) == B_OK; ++i) {
            auto* tab = FindTab(view);
            if (!tab) continue;
            command.views.push_back(tab->view);
            fExtensionWindowTabs[command.extension].push_back(tab->id);
            if (select) { SelectTab(tab->id); select = false; }
        }
        if (urls.empty() && command.views.empty()) urls.push_back(NewTabAddress());
        if (urls.empty()) { RespondToCommand(identifier, B_OK, command.views); return; }
    } else if (urls.empty()) urls.push_back(NewTabAddress());
    const int32 index = window ? -1 : message.GetInt32("index", -1);
    command.pending = urls.size();
    fOpenCommands.push_back(std::move(command));
    // tabs.create({discarded: true, title}): unloaded until it is selected.
    fOpenDiscarded = !window && message.GetBool("discarded", false);
    fDiscardedTitle = fOpenDiscarded ? message.GetString("title", "") : "";
    for (const auto& address : urls) {
        // Only the first page of a new "window" takes the selection.
        CreateTab(address, select, nullptr, index, identifier, 0, 0, message.GetUInt32("container", 0), window && message.GetBool("with_opener", false));
        select = false;
    }
    fOpenDiscarded = false;
    fDiscardedTitle.clear();
    // windows.create({state}), once its first tab is there.
    if (window)
        if (const char* state = message.GetString("state", nullptr); state && std::strcmp(state, "normal") != 0) SetWindowState(state);
}

void BrowserWindow::ShowRemoteControl()
{
    if (!fStopAgent) return;
    std::string description = RemoteControlDescription(!fPrivate || McpPrivateWindowsAllowed());
    if (description.empty() && fAutomated) description = "WebDriver automation";
    const std::string control = fAgentClient.empty() ? std::string()
        : "“" + fAgentClient + "” controls this tab. Stop ends its session and closes its tabs.";
    std::string tip;
    if (!description.empty())
        tip = (control.empty() ? control : control + "\n") + description
            + "\nPrograms with access can read and control pages. See Settings › Developer.";
    static_cast<AddressControl*>(fAddress)->SetRemoteControl(tip);
    // Stop stays with a client's own tab between its actions.
    if (fAgentSession.empty()) {
        if (!fStopAgent->IsHidden(fStopAgent)) fStopAgent->Hide();
        return;
    }
    auto* stop = new BMessage(kStopMcpClient);
    stop->AddString("session", fAgentSession.c_str());
    fStopAgent->SetMessage(stop);
    fStopAgent->SetToolTip(control.c_str());
    if (fStopAgent->IsHidden(fStopAgent)) fStopAgent->Show();
}

void BrowserWindow::MarkAutomated()
{
    if (fAutomated) return;
    fAutomated = true;
    ShowRemoteControl();
    RefreshChrome();
}

void BrowserWindow::BrowserCommand(const BMessage& message)
{
    uint64 identifier = 0;
    uint32 command = 0;
    if (message.FindUInt64("identifier", &identifier) != B_OK || !identifier) return;
    if (message.what == B_WEBKIT_BROWSER_COMMAND_CANCELLED) {
        std::erase_if(fOpenCommands, [identifier](const OpenCommand& pending) { return pending.identifier == identifier; });
        std::erase_if(fCloseCommands, [identifier](const CloseCommand& pending) { return pending.identifier == identifier; });
        return;
    }
    if (message.FindUInt32("command", &command) != B_OK) { RespondToCommand(identifier, B_BAD_VALUE); return; }
    BMessenger view;
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    switch (command) {
        case B_WEBKIT_BROWSER_OPEN_TAB: OpenTabsForCommand(message, identifier, false); return;
        case B_WEBKIT_BROWSER_OPEN_WINDOW: OpenTabsForCommand(message, identifier, true); return;
        case B_WEBKIT_BROWSER_CLOSE_TABS: {
            std::vector<int64> tabs;
            for (int32 i = 0; message.FindMessenger("view", i, &view) == B_OK; ++i)
                if (auto* closing = FindTab(view)) tabs.push_back(closing->id);
            CloseTabsForCommand(identifier, tabs, message.GetBool("clear_highlights_on_active_close", false));
            return;
        }
        case B_WEBKIT_BROWSER_CLOSE_WINDOW: {
            if (CountOpenWindows() > 1) {
                // Answered once the window has closed, or kept open by a page.
                if (fClosingWindow || fCloseWindowCommand) { RespondToCommand(identifier, B_BUSY, { }, "The window is closing."); return; }
                fCloseWindowCommand = identifier;
                PostMessage(B_QUIT_REQUESTED);
                return;
            }
            // Never let an extension close the last browser window. It may
            // close the tabs this window opened for its windows.create() calls.
            const auto tabs = fExtensionWindowTabs[message.GetString("extension_identifier", "")];
            if (tabs.empty()) RespondToCommand(identifier, B_NOT_ALLOWED, { }, "Extensions cannot close the last browser window.");
            else CloseTabsForCommand(identifier, tabs);
            return;
        }
        case B_WEBKIT_BROWSER_FOCUS_WINDOW:
            if (IsMinimized()) Minimize(false);
            Activate(true);
            RespondToCommand(identifier, B_OK);
            return;
        case B_WEBKIT_BROWSER_SET_WINDOW_FRAME:
            // windows.update({left, top, width, height}).
            if (IsMinimized()) Minimize(false);
            ApplyCommandFrame(message);
            RespondToCommand(identifier, B_OK);
            return;
        case B_WEBKIT_BROWSER_HISTORY: HistoryCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_BOOKMARKS: BookmarksCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_SEARCH: SearchCommand(message, identifier, tab); return;
        case B_WEBKIT_BROWSER_BROWSING_DATA: BrowsingDataCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_SESSIONS: SessionsCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_SIDEBAR: SidebarCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_TAB_GROUPS: TabGroupsCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_TABS: ExtensionTabsCommand(message, identifier); return;
        case B_WEBKIT_BROWSER_FAVICON: {
            // Chrome's favicon permission (chrome-extension://ID/_favicon/?pageUrl=): the icon tabs show.
            const std::string dataURL = fFavicons ? fFavicons->DataURL(message.GetString("page_url", "")) : std::string();
            fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, nlohmann::json{{"dataURL", dataURL}}.dump().c_str());
            return;
        }
        case B_WEBKIT_BROWSER_DEVTOOLS:
            // An extension's devtools page: its tab's tools answer.
            if (BMessage forward(message); tab && tab->devTools.IsValid() && tab->devTools.SendMessage(&forward) == B_OK) return;
            RespondToCommand(identifier, B_NOT_ALLOWED, { }, "The developer tools are not open for this tab.");
            return;
        case B_WEBKIT_BROWSER_DETECT_LANGUAGE: {
            // i18n.detectLanguage, with the detector page translation uses.
            const auto answer = ExtensionDetectLanguageAnswer(message.GetString("text", ""));
            fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, answer.c_str());
            return;
        }
        case B_WEBKIT_BROWSER_SET_READER: {
            // tabs.toggleReaderMode: Reader view starts from the shown tab.
            const bool active = message.GetBool("active", true);
            if (!tab || tab->id != fSelected) { RespondToCommand(identifier, B_NOT_ALLOWED, { }, "Reader view can only be switched for the shown tab."); return; }
            if (active != tab->readerActive) {
                if (active && !tab->readerAvailable) { RespondToCommand(identifier, B_NOT_ALLOWED, { }, "The page has no article for Reader view."); return; }
                ToggleReader();
            }
            RespondToCommand(identifier, B_OK);
            return;
        }
        case B_WEBKIT_BROWSER_DISCARD_TAB: {
            // tabs.discard: the named tab, else the least recently used one.
            Tab* target = message.HasMessenger("view") ? tab : LeastRecentlyUsedTab();
            if (!target) { RespondToCommand(identifier, B_NOT_ALLOWED, { }, "There is no tab to discard."); return; }
            const int64 id = target->id;
            if (const auto error = DiscardTab(id); !error.empty()) { RespondToCommand(identifier, B_NOT_ALLOWED, { }, error.c_str()); return; }
            target = FindTabByID(id);
            RespondToCommand(identifier, B_OK, {target->view});
            return;
        }
        case B_WEBKIT_BROWSER_SET_WINDOW_STATE: {
            const auto error = SetWindowState(message.GetString("state", ""));
            if (!error.empty()) { RespondToCommand(identifier, B_NOT_SUPPORTED, { }, error.c_str()); return; }
            RespondToCommand(identifier, B_OK);
            return;
        }
        default: break;
    }
    if (!tab) { RespondToCommand(identifier, B_ENTRY_NOT_FOUND, { }, "The tab is not open in this window."); return; }
    switch (command) {
        case B_WEBKIT_BROWSER_SET_PINNED:
            // tabs.update({pinned}): as the tab menu's Pin Tab.
            SetTabPinned(tab->id, message.GetBool("pinned", false));
            RespondToCommand(identifier, B_OK);
            return;
        case B_WEBKIT_BROWSER_SET_ZOOM: {
            // tabs.setZoom(): 0 is the default zoom.
            const double zoom = message.GetDouble("zoom", -1);
            if (!(zoom == 0 || (zoom >= 0.25 && zoom <= 5))) { RespondToCommand(identifier, B_BAD_VALUE, { }, "The zoom is out of range."); return; }
            if (tab->zoomDisabled && zoom != 0 && !IsDefaultZoom(zoom)) { RespondToCommand(identifier, B_NOT_ALLOWED, { }, "Zooming is disabled for this tab."); return; }
            SetTabZoom(*tab, zoom ? zoom : 1.0);
            RespondToCommand(identifier, B_OK);
            return;
        }
        case B_WEBKIT_BROWSER_ACTIVATE_TAB: {
            if (fClosingWindow) { RespondToCommand(identifier, B_BUSY, { }, "The window is closing."); return; }
            std::set<int64> highlighted;
            BMessenger target;
            for (int32 i = 0; message.FindMessenger("highlighted_view", i, &target) == B_OK; ++i) {
                const auto* member = FindTab(target);
                if (!member) { RespondToCommand(identifier, B_ENTRY_NOT_FOUND, { }, "A tab left the window."); return; }
                highlighted.insert(member->id);
            }
            int64 active = tab->id;
            bool highlight;
            if (message.FindBool("highlight_tab", &highlight) == B_OK) {
                std::vector<int64> members;
                for (const auto& candidate : fTabs) {
                    if (candidate.highlighted || candidate.id == fSelected)
                        members.push_back(candidate.id);
                }
                auto selection = summit::UpdateTabHighlight(std::move(members), fSelected, tab->id, highlight,
                    message.GetBool("activate_highlight", true), message.GetBool("keep_last_highlight", false));
                if (selection.empty()) { RespondToCommand(identifier, B_BAD_VALUE, { }, "Cannot unhighlight all tabs."); return; }
                active = selection.front();
                highlighted.insert(selection.begin(), selection.end());
            }
            SelectTab(active, false, highlighted);
            RespondToCommand(identifier, B_OK);
            return;
        }
        case B_WEBKIT_BROWSER_MOVE_TAB: {
            if (fClosingWindow) { RespondToCommand(identifier, B_BUSY, { }, "The window is closing."); return; }
            const int32 index = message.GetInt32("index", -1);
            // Into another window: its page view goes there (as dragging does).
            if (BMessenger target; message.FindMessenger("target_window", &target) == B_OK && target != BMessenger(this)) {
                DetachTab(tab->id, target, index, identifier);
                return;
            }
            // Only the tab list changes order; each page view stays in its card.
            auto moving = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& candidate) { return candidate.id == tab->id; });
            Tab moved = std::move(*moving);
            fTabs.erase(moving);
            const size_t position = index < 0 ? fTabs.size() : std::min(static_cast<size_t>(index), fTabs.size());
            const int64 movedID = moved.id;
            fTabs.insert(fTabs.begin() + position, std::move(moved));
            GroupMovedTab(movedID);
            SyncBrowserWindow({ fTabs[position].id });
            RefreshChrome();
            SaveSession();
            RespondToCommand(identifier, B_OK);
            return;
        }
        case B_WEBKIT_BROWSER_NAVIGATE_TAB: {
            const auto address = ResolveAddress(message.GetString("url", ""));
            if (!address.error.empty()) { RespondToCommand(identifier, B_BAD_VALUE, { }, address.error.c_str()); return; }
            // Extension pages need the privileged view that CreateTab makes;
            // an ordinary web view cannot become one.
            if (tab->RequiresNewView(address.url)) {
                // The page needs the other kind of view: replace the tab's view in place.
                ReplaceTabView(*tab, address.url);
                RespondToCommand(identifier, B_OK);
                return;
            }
            if (!PrepareTabNavigation(*tab)) { RespondToCommand(identifier, B_BUSY, { }, "The tab is closing."); return; }
            if (tab->id == fSelected) fAddress->SetText(DisplayURL(address.url).c_str());
            LoadIn(*tab, address.url);
            tab->pageRevision = fPagesRevision;
            RespondToCommand(identifier, B_OK);
            return;
        }
        case B_WEBKIT_BROWSER_RELOAD_TAB:
            if (!PrepareTabNavigation(*tab)) { RespondToCommand(identifier, B_BUSY, { }, "The tab is closing."); return; }
            ReloadPage(*tab, LoadStart::Page, message.GetBool("bypass_cache", false));
            RespondToCommand(identifier, B_OK);
            return;
        case B_WEBKIT_BROWSER_GO_BACK: case B_WEBKIT_BROWSER_GO_FORWARD: {
            const bool back = command == B_WEBKIT_BROWSER_GO_BACK;
            if (!(back ? tab->back : tab->forward)) {
                RespondToCommand(identifier, B_ERROR, { }, back ? "There is no page to go back to." : "There is no page to go forward to.");
                return;
            }
            if (!PrepareTabNavigation(*tab)) { RespondToCommand(identifier, B_BUSY, { }, "The tab is closing."); return; }
            LoadStarts(*tab, LoadStart::Page);
            if (back) tab->view->GoBack(); else tab->view->GoForward();
            RespondToCommand(identifier, B_OK);
            return;
        }
        default:
            RespondToCommand(identifier, B_NOT_SUPPORTED);
    }
}

void BrowserWindow::RefreshExtensionActions()
{
    if (!fExtensionsEnabled) return;
    fExtensionActionSnapshot = 0;
    for (auto* button : fExtensionActionButtons) button->SetEnabled(false);
    if (fExtensionActionsOverflow) fExtensionActionsOverflow->SetEnabled(false);
    const auto status = fWebKitContext->GetExtensionActions(BMessenger(this), BMessenger(this), ++fExtensionActionRequest);
    if (status != B_OK) {
        BMessage reply(B_WEBKIT_EXTENSION_ACTIONS);
        reply.AddUInt64("identifier", fExtensionActionRequest);
        reply.AddInt32("error", status);
        ExtensionActionsReceived(reply);
    }
}

void BrowserWindow::ExtensionActionsReceived(const BMessage& message)
{
    uint64 request = 0;
    if (!fExtensionsEnabled || message.FindUInt64("identifier", &request) != B_OK || request != fExtensionActionRequest) return;
    std::vector<BMessage> actions, pageActions;
    if (message.GetInt32("error", B_ERROR) == B_OK) {
        BMessage action;
        for (int32 index = 0; message.FindMessage("action", index, &action) == B_OK; ++index) {
            const char* identity = nullptr;
            if (action.FindString("extension_identifier", &identity) != B_OK || !*identity
                || !action.GetUInt64("load_identifier", 0) || !action.GetUInt64("page_identifier", 0)) continue;
            if (action.GetBool("page_action", false)) pageActions.push_back(action);
            else actions.push_back(action);
        }
    }
    // Keep direct buttons first for activation and popup anchoring. The
    // navigation bar has four slots; the other bars have their own space.
    fShared->Read([&](const Profile& profile) {
        size_t navigationButtons = 0;
        for (auto& action : actions) {
            auto area = profile.ExtensionActionArea(action.GetString("extension_identifier", ""));
            if (area == "navbar" && navigationButtons++ >= 4) area = "menupanel";
            action.AddString("action_area", area.c_str());
        }
    });
    auto directEnd = std::stable_partition(actions.begin(), actions.end(), [](const BMessage& action) {
        return std::strcmp(action.GetString("action_area", ""), "menupanel") != 0;
    });
    const auto visible = static_cast<size_t>(directEnd - actions.begin());
    auto container = [this](const BMessage& action) {
        const std::string area = action.GetString("action_area", "");
        if (area == "tabstrip") return fTabActions;
        if (area == "personaltoolbar") return fTabSidebar ? fTabActions : fBookmarkActions;
        return fExtensionActions;
    };
    // Shown page actions that are not pinned are in the overflow menu too.
    std::vector<BMessage> pageOverflow;
    for (const auto& action : pageActions)
        if (action.GetBool("shown", false) && !action.GetBool("pinned", true)) pageOverflow.push_back(action);
    bool sameState = actions.size() == fExtensionActionState.size() && pageActions.size() == fPageActionState.size();
    for (size_t i = 0; sameState && i < actions.size(); ++i)
        sameState = actions[i].HasSameData(fExtensionActionState[i]);
    for (size_t i = 0; sameState && i < pageActions.size(); ++i)
        sameState = pageActions[i].HasSameData(fPageActionState[i]);
    if (!sameState || !fExtensionActionRevision) {
        ++fExtensionActionRevision;
        if (fExtensionMenuCancelled) *fExtensionMenuCancelled = true;
    }
    const bool overflow = actions.size() > visible || !pageOverflow.empty();
    bool sameButtons = visible == fExtensionActionButtons.size() && bool(fExtensionActionsOverflow) == overflow;
    for (size_t i = 0; sameButtons && i < visible; ++i) {
        const char* identity = "";
        actions[i].FindString("extension_identifier", &identity);
        sameButtons = fExtensionActionButtons[i]->Parent() == container(actions[i])
            && std::string(fExtensionActionButtons[i]->Name()) == std::string("extension-action-") + identity;
    }
    if (!sameButtons) {
        for (auto* group : { fExtensionActions, fTabActions, fBookmarkActions })
            while (auto* child = group->ChildAt(0)) { child->RemoveSelf(); delete child; }
        fExtensionActionButtons.clear();
        fExtensionActionsOverflow = nullptr;
        for (size_t i = 0; i < visible; ++i) {
            const char* identity = "";
            actions[i].FindString("extension_identifier", &identity);
            auto* button = new ExtensionActionButton(identity);
            BLayoutBuilder::Group<>(container(actions[i])).Add(button);
            button->SetTarget(this);
            fExtensionActionButtons.push_back(button);
        }
        if (overflow) {
            fExtensionActionsOverflow = new ToolButton("extension-actions-more", "More extension actions", Icon::More, kShowExtensionActions);
            BLayoutBuilder::Group<>(fExtensionActions).Add(fExtensionActionsOverflow);
            fExtensionActionsOverflow->SetTarget(this);
        }
    }
    fExtensionActionState = std::move(actions);
    fPageActionOverflow = std::move(pageOverflow);
    fExtensionActionSnapshot = fExtensionActionRevision;
    for (size_t i = 0; i < visible; ++i) fExtensionActionButtons[i]->SetAction(fExtensionActionState[i], fExtensionActionSnapshot);
    if (fExtensionActionsOverflow) fExtensionActionsOverflow->SetEnabled(true);
    PageActionsReceived(std::move(pageActions));
    for (auto* group : { fExtensionActions, fTabActions, fBookmarkActions }) {
        if (group->CountChildren() && group->IsHidden(group)) group->Show();
        else if (!group->CountChildren() && !group->IsHidden(group)) group->Hide();
    }
    // A popup the extension opens itself (openPopup) opens under its button too.
    ReportExtensionAnchors();
}

void BrowserWindow::ActivateExtensionAction(const BMessage& message)
{
    if (!fExtensionsEnabled || !fExtensionActionSnapshot || message.GetUInt64("snapshot", 0) != fExtensionActionSnapshot
        || fClosingWindow || fCloseCommitPending || !IsActive()) return;
    const char* identity = nullptr;
    if (message.FindString("extension_identifier", &identity) != B_OK) return;
    const auto load = message.GetUInt64("load_identifier", 0);
    const auto page = message.GetUInt64("page_identifier", 0);
    SUMMIT_EXTENSION_TIMING("action button of %s clicked", identity);
    ReportExtensionAnchors();
    // A page action's popup opens under its own button.
    const bool pageAction = message.GetBool("page_action", false);
    if (pageAction)
        for (auto* button : fPageActionButtons)
            if (button->Identifier() == identity && !button->IsHidden())
                fWebKitContext->SetExtensionActionAnchor(BMessenger(this), identity, button->ConvertToScreen(button->Bounds()));
    // OnClickData: the click's modifiers and button (#389, #373).
    const auto status = fWebKitContext->ActivateExtensionAction(identity, BMessenger(this), load, page,
        BMessenger(this), ++fExtensionActionInvocation, pageAction,
        static_cast<uint32>(message.GetInt32("modifiers", static_cast<int32>(modifiers()))), message.GetInt32("button", 0));
    if (status != B_OK) {
        fStatus->SetText(("Could not activate extension: " + std::string(std::strerror(status))).c_str());
        RefreshExtensionActions();
    }
}

bool BrowserWindow::RunExtensionShortcut(const BMessage& message)
{
    if (!fExtensionsEnabled || fClosingWindow || fCloseCommitPending) return false;
    const auto binding = ExtensionShortcuts::Default().Find(message);
    if (!binding) return false;
    // A menu shortcut of Summit's own goes first (only Command ones exist).
    const uint32 modifiers = message.GetInt32("modifiers", 0);
    const char* bytes = message.GetString("bytes", "");
    if ((modifiers & B_COMMAND_KEY) && bytes[0] && HasShortcut(static_cast<unsigned char>(bytes[0]), modifiers)) return false;
    // Held keys run it once.
    if (message.GetInt32("be:key_repeat", 0) > 0) return true;
    SUMMIT_EXTENSION_TIMING("shortcut %s of %s pressed", binding->command.c_str(), binding->extension.c_str());
    const auto status = fWebKitContext->PerformExtensionCommand(binding->extension.c_str(), binding->command.c_str(), BMessenger(this));
    if (status != B_OK) fStatus->SetText(("Could not run the extension's shortcut: " + std::string(std::strerror(status))).c_str());
    return true;
}

void BrowserWindow::ShowFullScreenNotice(const std::string& text)
{
    auto* active = ActiveTab();
    if (!active || !fFullScreenTab) return;
    // The origin (scheme, host and port), never the whole address.
    const auto& url = active->url;
    const size_t scheme = url.find("://");
    std::string origin = scheme == std::string::npos ? url.substr(0, url.find_first_of("?#"))
        : url.substr(0, url.find_first_of("/?#", scheme + 3));
    // A user name in the address is not the site.
    if (const size_t at = origin.rfind('@'); scheme != std::string::npos && at != std::string::npos && at > scheme)
        origin = origin.substr(0, scheme + 3) + origin.substr(at + 1);
    fFullScreenNotice->SetText((DisplayText(origin, 120) + text).c_str());
    if (fFullScreenNotice->IsHidden(fFullScreenNotice)) fFullScreenNotice->Show();
    BMessage hide('fsnh');
    hide.AddInt32("serial", ++fFullScreenNoticeSerial);
    fFullScreenNoticeTimer = std::make_unique<BMessageRunner>(BMessenger(this), &hide, 4000000, 1);
}

#if SUMMIT_MODERN_WEBKIT
std::vector<int64> BrowserWindow::RecentTabIDs()
{
    const auto* current = ActiveTab();
    if (!current) return {};
    std::vector<const Tab*> tabs;
    // A pin without a tab was never used: with the others of that kind, last.
    for (const auto* tab : ListedTabs(false))
        if (!tab->hidden && !tab->closeQueued && !tab->closeRequested && tab->offTheRecord == current->offTheRecord)
            tabs.push_back(tab);
    std::stable_sort(tabs.begin(), tabs.end(), [](auto* a, auto* b) { return a->selectionOrder > b->selectionOrder; });
    std::vector<int64> ids;
    for (auto* tab : tabs) ids.push_back(tab->id);
    return ids;
}

bool BrowserWindow::CycleTabKey(const BMessage& message)
{
    const auto mods = message.GetInt32("modifiers", 0);
    const auto key = message.what == B_KEY_DOWN ? message.GetString("bytes", "")[0] : 0;
    if (fTabCycle.Active()) {
        if (key == B_ESCAPE || message.what == B_MOUSE_DOWN || fLocked) {
            fTabCycle.Cancel();
            HideTabSwitcher();
            fStatus->SetText("");
            return key == B_ESCAPE;
        }
        if ((message.what == B_MODIFIERS_CHANGED || message.what == B_UNMAPPED_KEY_UP || message.what == B_KEY_UP)
            && !(mods & B_CONTROL_KEY)) {
            fStatus->SetText("");
            HideTabSwitcher();
            if (auto id = fTabCycle.Finish(CycleTabIDs()); id && id != fSelected) SelectTab(id);
            return false;
        }
    }
    if (key != B_TAB || !(mods & B_CONTROL_KEY) || (mods & (B_COMMAND_KEY | B_OPTION_KEY)) || fLocked
        || (!fTabPrefs.switcherCards && !fShared->Read([](const Profile& profile) { return profile.recentTabOrder; }))) return false;
    const auto id = fTabCycle.Step(CycleTabIDs(), mods & B_SHIFT_KEY);
    if (id) TabCycleStepped();
    else HideTabSwitcher();
    if (const auto* tab = FindTabByID(id)) {
        const auto shown = TabListTitle(*tab);
        const auto name = shown.empty() ? DisplayURL(tab->ShownURL()) : shown;
        fStatus->SetText(("Switch to " + name + "  (Esc to cancel)").c_str());
    }
    return true;
}
#endif

// With Control a letter's character is a control character, and BWindow finds
// no shortcut for that: Control+Command+K would do nothing, in a menu or
// recorded in Preferences (#1099). The letter again, as on other systems.
static void RestoreControlledLetter(BMessage& keyDown)
{
    constexpr int32 both = B_COMMAND_KEY | B_CONTROL_KEY;
    if ((keyDown.GetInt32("modifiers", 0) & both) != both) return;
    const char* bytes = keyDown.GetString("bytes", "");
    const int32 raw = keyDown.GetInt32("raw_char", 0);
    if (static_cast<unsigned char>(bytes[0]) >= 0x20 || (bytes[0] && bytes[1]) || raw <= 0x20 || raw >= 0x7f) return;
    const char letter[] = { static_cast<char>(raw), 0 };
    keyDown.SetString("bytes", letter);
    keyDown.SetInt8("byte", letter[0]);
}

void BrowserWindow::DispatchMessage(BMessage* message, BHandler* handler)
{
    summit::StallScope scope("window", message ? message->what : 0);
    if (message && message->what == B_KEY_DOWN) RestoreControlledLetter(*message);
    // After the message, however it is handled: the session is saved soon,
    // and the caret's pulse follows the focus (#621).
    struct AfterDispatch {
        BrowserWindow& window;
        uint32 what;
        ~AfterDispatch()
        {
            window.ScheduleSessionSave(what);
            window.UpdatePulse();
        }
    } afterDispatch { *this, message ? message->what : 0 };
#if SUMMIT_MODERN_WEBKIT
    if (message && (message->what == B_KEY_DOWN || fTabCycle.Active()) && CycleTabKey(*message)) return;
    // Shift+Esc: the task manager (#640), as in Chrome.
    if (message && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_ESCAPE
        && (message->GetInt32("modifiers", 0) & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY)) == B_SHIFT_KEY) {
        be_app->PostMessage(kShowTaskManager);
        return;
    }
    if (message && GestureMouse(*message, handler)) return;
    if (message && fSearchButtonShown && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_ESCAPE) HideSearchButton();
    // Escape in the page stops its loading, as in other browsers; the page gets
    // the key too.
    if (message && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_ESCAPE && !fFullScreenTab
        && !(message->GetInt32("modifiers", 0) & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY)))
        if (auto* tab = ActiveTab(); tab && tab->loading && handler == tab->view) PostMessage(kStopLoading);
    // The user clicked or typed: the page's next download is theirs (#436).
    if (message && (message->what == B_MOUSE_DOWN || message->what == B_KEY_DOWN) && dynamic_cast<BWebKitView*>(handler))
        if (auto* tab = ActiveTab(); tab && handler == tab->view) tab->downloadsSinceInput = 0;
    if (message && message->what == B_KEY_DOWN && RunExtensionShortcut(*message)) return;
    // Command+1 to Command+9 where a digit needs Shift, as on a French keyboard:
    // the key's place decides (#1012). The row's keys are 0x12 (1) to 0x1a (9).
    if (message && message->what == B_KEY_DOWN
        && (message->GetInt32("modifiers", 0) & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY)) == B_COMMAND_KEY) {
        const int32 place = message->GetInt32("key", 0) - 0x12;
        const auto typed = static_cast<unsigned char>(message->GetString("bytes", "")[0]);
        const auto command = summit::ExtensionShortcutKeys::Command;
        if (const auto digit = place >= 0 && place < 9 ? summit::ShortcutKeyByPlace(place + 10, typed, command) : 0;
            digit && CommandForKey(*message).empty()) {
            BMessage select(kSelectTabNumber);
            select.AddInt32("number", summit::TabOfShortcut({ digit, command }));
            PostMessage(&select);
            return;
        }
    }
    // The first key typed in full screen: the notice again, so that a page
    // asking for a password in full screen is seen to be the page (#439).
    if (message && message->what == B_KEY_DOWN && fFullScreenTab && !fFullScreenKeySeen) {
        fFullScreenKeySeen = true;
        ShowFullScreenNotice(" is full screen. Press Esc to exit.");
    }
    // The AutoFill list's keys (#149), while the page's field has the focus.
    if (message && message->what == B_KEY_DOWN && fAutoFill && !dynamic_cast<BTextView*>(handler) && AutoFillKey(*message)) return;
#ifdef B_WEBKIT_HAS_KEY_NOT_HANDLED
    // Command keys go to the page first, as other browsers give sites their
    // shortcuts (Docs, Slack, Figma: Command+B, K, C, V...; #465): BWindow
    // would run its shortcut, or eat the key when it has none. What the page
    // does not use comes back (B_WEBKIT_KEY_NOT_HANDLED) and runs Summit's
    // shortcut then. New window, tab, closing, quitting and tab switching
    // stay Summit's, as in Chrome and Firefox.
    if (message && message->what == B_KEY_DOWN && !message->GetBool("summit:page-passed", false)
        && (message->GetInt32("modifiers", 0) & B_COMMAND_KEY)) {
        auto* tab = ActiveTab();
        const char* bytes = message->GetString("bytes", "");
        const unsigned char key = static_cast<unsigned char>(bytes[0]);
        // A command's keys follow its policy in Preferences › Shortcuts
        // (#642); other keys Summit keeps as before.
        const std::string command = CommandForKey(*message);
        const bool reserved = command.empty()
            ? !key || std::strchr("nNtTwWqQ", key) || (key >= '1' && key <= '9') || key == B_TAB
            : ShortcutReserved(*message, command);
        if (tab && tab->view && handler == tab->view && !reserved && !fFullScreenTab) {
            GaveKeyToPage(*message, command);
            tab->view->KeyDown(bytes, static_cast<int32>(std::strlen(bytes)));
            return;
        }
    }
    // Back from the page: Summit's shortcut only. With no shortcut BWindow
    // would give it to the focused page again; the window ignores it.
    if (message && message->what == B_KEY_DOWN && message->GetBool("summit:page-passed", false)
        && dynamic_cast<BWebKitView*>(handler))
        handler = this;
#endif
    if (message && message->what == B_MOUSE_DOWN) {
        // A click in a tile focuses it before the page has the click (#336).
        FocusTileUnder(handler);
        fLastMouseDown = system_time();
        fMouseButtons = message->GetInt32("buttons", 0);
    } else if (message && message->what == B_MOUSE_UP) fMouseButtons = message->GetInt32("buttons", 0);
    else if (message && message->what == B_MOUSE_MOVED && fMouseButtons && !message->GetInt32("buttons", 0)
        && system_time() - fLastMouseDown < 1000000) {
        // A window that a click activates hears of it with a mouse-moved
        // message that says no button is down, before the click's mouse-up:
        // the page took the mouse-up for another button's and fired no click
        // (a link, or a full-screen button, needed a second click, #95). The
        // button is down until its mouse-up.
        message->ReplaceInt32("buttons", fMouseButtons);
    }
    if (message && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_FUNCTION_KEY
        && message->GetInt32("key", 0) == B_F7_KEY
        && !(message->GetInt32("modifiers", 0) & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY))) {
        PostMessage(kToggleCaretBrowsing);
        return;
    }
#if SUMMIT_MODERN_WEBKIT
    // F6 and Shift+F6: the next part of the window, as in other browsers.
    if (message && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_FUNCTION_KEY
        && message->GetInt32("key", 0) == B_F6_KEY
        && !(message->GetInt32("modifiers", 0) & (B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY))
        && FocusNextPane(message->GetInt32("modifiers", 0) & B_SHIFT_KEY)) return;
#endif
    // Media keys (#144): input_server sends a keyboard's consumer-page keys
    // as unmapped keys, (page 0x0c << 16) | usage. They go to the tab that is
    // playing sound (the selected one first), else to the selected tab: its
    // Media Session action handlers or its media element (play/pause, next,
    // previous, stop). Only while a Summit window is active: system-wide
    // media keys need the OS (airos-works/haiku#55).
    if (message && (message->what == B_UNMAPPED_KEY_DOWN || message->what == B_KEY_DOWN)
        && message->GetInt32("be:key_repeat", 0) == 0) {
        const char* command = nullptr;
        switch (message->GetInt32("key", 0)) {
        case 0x0c00cd: command = "toggle"; break; // Play/Pause
        case 0x0c00b0: command = "play"; break;
        case 0x0c00b1: command = "pause"; break;
        case 0x0c00b5: command = "next"; break; // Scan Next Track
        case 0x0c00b6: command = "previous"; break; // Scan Previous Track
        case 0x0c00b7: command = "stop"; break;
        case 0x0c00b3: command = "forward"; break; // Fast Forward
        case 0x0c00b4: command = "backward"; break; // Rewind
        }
        if (command) {
            Tab* target = nullptr;
            if (Tab* selected = FindTabByID(fSelected); selected && selected->playingAudio) target = selected;
            for (auto& tab : fTabs) {
                if (!target && tab.playingAudio && tab.view) target = &tab;
            }
            if (!target) target = FindTabByID(fSelected);
            if (target && target->view) target->view->SendMediaCommand(command);
            if (const char* trace = std::getenv("SUMMIT_MEDIA_KEY_TRACE"); trace && !std::strcmp(trace, "1"))
                std::fprintf(stderr, "Summit media key: %s to tab %lld\n", command, target ? (long long)target->id : -1LL);
            return;
        }
    }
    if (fFullScreenTab && message && message->what == B_KEY_DOWN
        && message->GetString("bytes", "")[0] == B_ESCAPE) {
        ExitPageFullScreen();
        return;
    }
    // An area is chosen in the page, which has its own Escape.
    if (fCapture.progress && message && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_ESCAPE) {
        StopCapture("Capture cancelled");
        return;
    }
    if (fPreviewPage && message && message->what == B_KEY_DOWN && message->GetString("bytes", "")[0] == B_ESCAPE) {
        PostMessage(fDismissPreview->Message());
        return;
    }
#endif
    // SUMMIT_INPUT_LAG_TRACE=1: once a second, how late pointer events reach
    // this window after input_server stamped them, which is the time they
    // spent in input_server and app_server (whose event thread also moves
    // the cursor). Summit cannot make them earlier; it can only report them.
    static const bool traceLag = [] {
        const char* value = std::getenv("SUMMIT_INPUT_LAG_TRACE");
        return value && !std::strcmp(value, "1");
    }();
    if (traceLag && message && message->what == B_MOUSE_MOVED) {
        // Also the gaps between consecutive moves as input_server stamped
        // them. A moving mouse reports every 8-16 ms; a gap of 40-400 ms is
        // either the hand pausing or the device's link stalling. They are
        // told apart by the motion around the gap: a hand that pauses slows
        // down first and starts again slowly, a stalled link loses the
        // reports of a pointer in full motion, so the pointer was moving
        // fast before the gap and jumps across it ("in motion"), and reports
        // the link held back arrive together right after it ("bunched").
        static bigtime_t bucketStart = 0, sum = 0, worst = 0, lastWhen = 0, worstGap = 0, worstMotionGap = 0;
        static int count = 0, over30 = 0, over100 = 0, stalls = 0, motionStalls = 0, bunched = 0;
        static float lastX = 0, lastY = 0, lastStep = 0, stepBefore = 0, worstJump = 0;
        static bool afterGap = false;
        const bigtime_t now = system_time();
        bigtime_t when = 0;
        BPoint where;
        if (message->FindInt64("when", &when) == B_OK && when > 0 && when <= now
            && message->FindPoint("screen_where", &where) == B_OK) {
            const bigtime_t lag = now - when;
            if (!bucketStart) bucketStart = now;
            ++count; sum += lag; worst = std::max(worst, lag);
            if (lag > 30000) ++over30;
            if (lag > 100000) ++over100;
            const float step = lastWhen ? std::hypot(where.x - lastX, where.y - lastY) : 0;
            if (lastWhen) {
                const bigtime_t gap = when - lastWhen;
                if (gap > 40000 && gap <= 400000) {
                    ++stalls; worstGap = std::max(worstGap, gap);
                    // Two reports of at least 4 px each before the gap and
                    // at least 12 px across it: the pointer did not stop.
                    if (lastStep >= 4 && stepBefore >= 4 && step >= 12) {
                        ++motionStalls;
                        worstMotionGap = std::max(worstMotionGap, gap);
                        worstJump = std::max(worstJump, step);
                    }
                    afterGap = true;
                } else if (afterGap && gap < 3000)
                    ++bunched;
                else
                    afterGap = false;
            }
            stepBefore = lastStep; lastStep = step;
            lastX = where.x; lastY = where.y;
            lastWhen = when;
            if (now - bucketStart >= 1000000) {
                char clock[16] = "";
                const time_t wall = time(nullptr);
                struct tm local {};
                if (localtime_r(&wall, &local)) std::strftime(clock, sizeof(clock), "%H:%M:%S", &local);
                std::fprintf(stderr, "Summit input lag: %s %d moves, mean %.1f ms, max %.1f ms, over 30 ms %d, over 100 ms %d; source gaps 40-400 ms: %d, worst %.0f ms; in motion %d, worst %.0f ms, jump %.0f px, bunched after %d\n",
                    clock, count, sum / 1000.0 / count, worst / 1000.0, over30, over100, stalls, worstGap / 1000.0,
                    motionStalls, worstMotionGap / 1000.0, worstJump, bunched);
                bucketStart = now; sum = worst = worstGap = worstMotionGap = 0; worstJump = 0;
                count = over30 = over100 = stalls = motionStalls = bunched = 0;
            }
        }
    }
    BrowserWindowBase::DispatchMessage(message, handler);
}

// The window's state (its tabs, their addresses, its frame...) changes only
// while it handles a message. The session was compared with the saved one
// every 5 s in each window, also while nothing happened; it is now compared
// once, about 2 s after a message (#621), and an idle window does nothing.
// Pointer movement, pulses and the check's own message change nothing.
void BrowserWindow::ScheduleSessionSave(uint32 what)
{
    if (fSaveTimer || what == kSaveSession || what == B_MOUSE_MOVED || what == B_PULSE
#if SUMMIT_MODERN_WEBKIT
        || what == kCheckMemory || what == kCheckFreezing || what == B_WEBKIT_FREEZE_CHANGED || what == kCheckCoverage || what == kCoverageSettled || fClosingWindow
#if SUMMIT_AIROS
        || what == kLookForCover
#endif
#endif
        )
        return;
    BMessage save(kSaveSession);
    fSaveTimer = std::make_unique<BMessageRunner>(BMessenger(this), &save, 2000000, 1);
}

// Every text view asks for the window's pulse, twice a second for as long as
// the window is open, to blink a caret that only the focused one in the
// active window shows: two wake-ups a second for each window, also in the
// background (#621). The pulse runs only while there is a caret to blink.
void BrowserWindow::UpdatePulse()
{
    bool needed = IsActive() && dynamic_cast<BTextView*>(CurrentFocus());
#if SUMMIT_MODERN_WEBKIT
    // The mobile view's Sync page follows Sync with it, also while the window
    // that asks for the keyring is the active one (#768).
    needed |= fMobileUI.syncBody != nullptr;
#endif
    const bigtime_t wanted = needed ? 500000 : 0;
    if (PulseRate() != wanted) SetPulseRate(wanted);
}

void BrowserWindow::PreloadExtensionAction(const BMessage& message)
{
    if (!fExtensionsEnabled || !fExtensionActionSnapshot || message.GetUInt64("snapshot", 0) != fExtensionActionSnapshot
        || fClosingWindow || fCloseCommitPending || !IsActive()) return;
    const char* identity = nullptr;
    if (message.FindString("extension_identifier", &identity) != B_OK || !message.GetBool("has_popup", false)) return;
    SUMMIT_EXTENSION_TIMING("action button of %s hovered", identity);
    ReportExtensionAnchors();
    fWebKitContext->PreloadExtensionAction(identity, BMessenger(this), message.GetUInt64("load_identifier", 0),
        message.GetUInt64("page_identifier", 0));
}

void BrowserWindow::ReportExtensionAnchors()
{
    if (!fExtensionsEnabled || !fExtensionActions) return;
    // Where the buttons are now, laid out.
    Layout(false);
    for (size_t i = 0; i < fExtensionActionState.size(); ++i) {
        const char* identity = fExtensionActionState[i].GetString("extension_identifier", "");
        if (!*identity) continue;
        // An action in the overflow menu opens under the overflow button.
        BView* button = i < fExtensionActionButtons.size() ? static_cast<BView*>(fExtensionActionButtons[i]) : fExtensionActionsOverflow;
        const bool shown = button && !button->IsHidden();
        fWebKitContext->SetExtensionActionAnchor(BMessenger(this), identity, shown ? button->ConvertToScreen(button->Bounds()) : BRect());
    }
    // An extension with only a page action: under its page action button.
    for (auto* button : fPageActionButtons) {
        const auto& identity = button->Identifier();
        if (std::any_of(fExtensionActionState.begin(), fExtensionActionState.end(), [&](const BMessage& action) {
                return identity == action.GetString("extension_identifier", ""); }))
            continue;
        const bool shown = !button->IsHidden() && !fPageActions->IsHidden();
        fWebKitContext->SetExtensionActionAnchor(BMessenger(this), identity.c_str(), shown ? button->ConvertToScreen(button->Bounds()) : BRect());
    }
}

void BrowserWindow::ShowExtensionActionMenu(const BMessage& message, const BMessage* items)
{
    const char* identity = nullptr;
    BPoint where;
    if (message.FindString("extension_identifier", &identity) != B_OK || !*identity
        || message.FindPoint("where", &where) != B_OK) return;
    const bool pageAction = message.GetBool("page_action", false);
    if (fExtensionMenuCancelled) *fExtensionMenuCancelled = true;
    fExtensionMenuCancelled = std::make_shared<std::atomic<bool>>(false);
    auto* menu = new ExtensionActionsMenu(fExtensionMenuCancelled);
    // The extension's own items first (menus contexts "action",
    // "browser_action" or "page_action", #374), as in Firefox.
    if (items) {
        AddBrowserExtensionMenuItems(menu, *items, this, true);
        if (menu->CountItems()) {
            menu->AddSeparatorItem();
            BMessage closed(kExtensionBrowserMenuClosed);
            closed.AddUInt64("request", fExtensionMenuRequest);
            menu->SetClosedNotice(BMessenger(this), closed);
        }
    }
    // Options (#359), when the extension has an options page.
    std::string optionsURL;
    bool optionsInTab = true;
    std::vector<std::string> origins;
    for (const auto& info : fShared->ExtensionUI())
        if (info.identifier == identity) {
            optionsURL = info.optionsURL;
            optionsInTab = info.optionsInTab;
            origins = info.origins;
        }
    // Site access for this page's site (#446), as Chrome's and Safari's menus.
    if (auto* tab = ActiveTab()) {
        const auto& url = tab->ShownURL();
        std::string host;
        if (url.rfind("https://", 0) == 0 || url.rfind("http://", 0) == 0) {
            host = url.substr(url.find("://") + 3);
            host = host.substr(0, host.find_first_of("/:?#"));
            if (auto at = host.rfind('@'); at != std::string::npos) host = host.substr(at + 1);
        }
        const auto patterns = ExtensionSiteGrantPatterns(origins, host);
        if (!patterns.empty()) {
            auto* access = new BMenu("Site access");
            auto add = [&](const std::string& label, nlohmann::json changes) {
                auto* change = new BMessage(kExtensionSiteAccess);
                change->AddString("extension_identifier", identity);
                change->AddString("changes", changes.dump().c_str());
                auto* item = new BMenuItem(label.c_str(), change);
                item->SetTarget(be_app_messenger);
                access->AddItem(item);
            };
            auto grant = [&](double expires) {
                nlohmann::json changes;
                for (const auto& pattern : patterns) changes["grant"].push_back({ { "origin", pattern }, { "expires", expires } });
                return changes;
            };
            const auto shownHost = ExtensionDisplayText(host);
            add("Allow on " + shownHost, grant(0));
            add("Allow on " + shownHost + " for one day", grant((static_cast<double>(std::time(nullptr)) + 86400) * 1000));
            access->AddSeparatorItem();
            nlohmann::json all;
            for (const auto& origin : origins)
                if (origin.rfind("file:", 0) != 0) all["grant"].push_back({ { "origin", origin } });
            add("Allow on all sites it asks for", all);
            add("Only when clicked, on every site", { { "revokeAll", true } });
            menu->AddItem(access);
        }
    }
    if (!optionsURL.empty()) {
        auto* open = new BMessage(kOpenExtensionOptions);
        open->AddString("extension_identifier", identity);
        auto* options = new ExtensionActionMenuItem("Options", open);
        options->SetTarget(optionsInTab ? BMessenger(this) : BMessenger(be_app));
        menu->AddItem(options);
    }
    if (!pageAction) {
        auto* unpin = new BMessage(kExtensionSetPinned);
        unpin->AddString("extension_identifier", identity);
        unpin->AddBool("pinned", false);
        auto* item = new ExtensionActionMenuItem("Unpin from toolbar", unpin);
        item->SetTarget(be_app_messenger);
        menu->AddItem(item);
    }
    menu->AddSeparatorItem();
    auto* manage = new ExtensionActionMenuItem("Manage extensions…", new BMessage(kShowExtensions));
    manage->SetTarget(BMessenger(this));
    menu->AddItem(manage);
    menu->Go(where, true, true, true);
}

void BrowserWindow::ShowExtensionActions()
{
    if (!fExtensionActionSnapshot || !fExtensionActionsOverflow) return;
    if (fExtensionMenuCancelled) *fExtensionMenuCancelled = true;
    fExtensionMenuCancelled = std::make_shared<std::atomic<bool>>(false);
    auto* menu = new ExtensionActionsMenu(fExtensionMenuCancelled);
    for (size_t i = fExtensionActionButtons.size(); i < fExtensionActionState.size(); ++i) {
        const auto& action = fExtensionActionState[i];
        const char* title = "";
        action.FindString("title", &title);
        if (!*title) action.FindString("name", &title);
        auto label = ExtensionDisplayText(title);
        const char* badge = "";
        action.FindString("badge", &badge);
        if (*badge) label += " (" + ExtensionDisplayText(badge) + ")";
        BString menuLabel(label.c_str());
        menu->TruncateString(&menuLabel, B_TRUNCATE_END, 360);
        auto* invocation = new BMessage(action);
        invocation->what = kActivateExtensionAction;
        invocation->AddUInt64("snapshot", fExtensionActionSnapshot);
        auto* item = new ExtensionActionMenuItem(menuLabel.String(), invocation);
        item->SetTarget(BMessenger(this));
        item->SetEnabled(action.GetBool("enabled", false));
        menu->AddItem(item);
    }
    // Page actions that are shown but not pinned to the address field.
    for (const auto& action : fPageActionOverflow) {
        const char* title = "";
        action.FindString("title", &title);
        if (!*title) action.FindString("name", &title);
        BString menuLabel(ExtensionDisplayText(title).c_str());
        menu->TruncateString(&menuLabel, B_TRUNCATE_END, 360);
        auto* invocation = new BMessage(action);
        invocation->what = kActivateExtensionAction;
        invocation->AddUInt64("snapshot", fExtensionActionSnapshot);
        auto* item = new ExtensionActionMenuItem(menuLabel.String(), invocation);
        item->SetTarget(BMessenger(this));
        menu->AddItem(item);
    }
    menu->AddSeparatorItem();
    auto* manage = new ExtensionActionMenuItem("Manage extensions…", new BMessage(kShowExtensions));
    manage->SetTarget(BMessenger(this));
    menu->AddItem(manage);
    menu->Go(fExtensionActionsOverflow->ConvertToScreen(fExtensionActionsOverflow->Bounds().LeftBottom()), true, true, true);
}

#if SUMMIT_MODERN_WEBKIT
// The direct daemon thread, without the window lock: app_server waits here
// (half a second at most) while it moves or covers the window.
void BrowserWindow::DirectConnected(direct_buffer_info* info)
{
    // SUMMIT_DIRECT_PRESENT=flag connects the window but leaves the pages
    // presenting through app_server (for finding faults).
    static const bool forward = [] {
        const char* value = std::getenv("SUMMIT_DIRECT_PRESENT");
        return !value || std::strcmp(value, "flag");
    }();
    fDirectDaemon = find_thread(nullptr);
    // An older libgame does not know kNoDirectConnection and still connects.
    if (CompositedDesktop()) return;
    if (forward)
        BWebKitView::WindowDirectConnected(this, info);
    // An empty clip list: other windows cover this one entirely (#619).
    // B_DIRECT_STOP (hidden, minimized, another workspace, a scaled screen)
    // says nothing of that; the pages know the rest themselves.
    const bool covered = info && (info->buffer_state & B_DIRECT_MODE_MASK) != B_DIRECT_STOP && info->clip_list_count == 0;
    if (fCoveredByOthers.exchange(covered) != covered) {
        // Not waiting for the window: app_server waits for this thread.
        BMessage check(kCheckCoverage);
        BMessenger(this).SendMessage(&check, static_cast<BHandler*>(nullptr), 0);
    }
    fDirectConnections.fetch_add(1);
}

bool BrowserWindow::WaitForDirectConnection(bigtime_t timeout) const
{
    if (CompositedDesktop())
        return false;
    const bigtime_t end = system_time() + timeout;
    while (!fDirectConnections.load() && system_time() < end)
        snooze(2000);
    return fDirectConnections.load() > 0;
}

bool BrowserWindow::DirectDaemonLost() const
{
    thread_id daemon = fDirectDaemon;
    thread_info info;
    return daemon >= 0 && get_thread_info(daemon, &info) != B_OK;
}
#endif

#if SUMMIT_MODERN_WEBKIT
rgb_color BrowserWindow::ExtensionColor(const char* key, rgb_color fallback) const
{
    // The page's colour (#643) comes first, where it is shown.
    if (rgb_color website; WebsiteColor(key, website)) return website;
    return ThemeColor(key, fallback);
}

rgb_color BrowserWindow::ThemeColor(const char* key, rgb_color fallback) const
{
    uint32 rgba;
    if (fExtensionColors.FindUInt32(key, &rgba) != B_OK)
        return fallback;
    const auto blend = [alpha = rgba & 255](uint8 value, uint8 background) {
        return uint8((value * alpha + background * (255 - alpha) + 127) / 255);
    };
    return {blend(rgba >> 24, fallback.red), blend(rgba >> 16, fallback.green),
        blend(rgba >> 8, fallback.blue), 255};
}

void BrowserWindow::ApplyExtensionColors()
{
    const auto panel = ChromeColorsFor(fPrivate, fTor).panel;
    auto tint = [&](BView* view, const char* key) {
        if (!view) return;
        if (rgb_color website; fPrivate || fExtensionColors.HasUInt32(key) || WebsiteColor(key, website)) {
            const auto color = ExtensionColor(key, panel);
            view->SetViewColor(color);
            view->SetLowColor(color);
        } else {
            view->SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
            view->SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
        }
        view->Invalidate();
        for (int32 i = 0; i < view->CountChildren(); ++i) view->ChildAt(i)->Invalidate();
    };
    // In the sidebar the toolbar's parts are on the tabs' ground (#1036).
    const char* bar = AddressInSidebar() ? "frame" : "toolbar";
    for (BView* view : std::initializer_list<BView*>{fToolbar, fAddress, fPageActions, fExtensionActions})
        tint(view, bar);
    for (BView* view : std::initializer_list<BView*>{fBookmarksRow, fBookmarksBar, fBookmarkActions})
        tint(view, "toolbar");
    for (BView* view : std::initializer_list<BView*>{fTabRow, fAddressRow, fAddressExtras, fExtensionRow, fTabActions, fTabStrip})
        tint(view, "frame");
    for (int32 i = 0; i < fToolbar->CountChildren(); ++i) {
        auto* child = fToolbar->ChildAt(i);
        if (child->Name() && !std::strcmp(child->Name(), "toolbar-glue")) tint(child, bar);
    }
    static_cast<AddressControl*>(fAddress)->ApplyMobileColors();
    ThemeAddressRow();
}

// The space's theme is behind what is in the row over the tabs (#1035).
void BrowserWindow::ThemeAddressRow()
{
    const bool themed = AddressInSidebar() && fTabStrip->ThemeShown();
    if (!themed && !fAddressRowThemed) return;
    if (themed) {
        const std::function<void(BView*)> clear = [&](BView* view) {
            if (view->ViewColor() != B_TRANSPARENT_COLOR) {
                view->SetViewColor(B_TRANSPARENT_COLOR);
                view->Invalidate();
            }
            // The field's own buttons are on the field.
            if (view == fAddress) return;
            for (int32 i = 0; i < view->CountChildren(); ++i) clear(view->ChildAt(i));
        };
        for (int32 i = 0; i < fAddressRow->CountChildren(); ++i) clear(fAddressRow->ChildAt(i));
        // Called for every change of a title: drawn again when it looks different.
        if (std::exchange(fAddressRowTheme, fTabStrip->ThemeSerial()) != fTabStrip->ThemeSerial()) fAddressRow->Invalidate();
    } else {
        fAddressRowTheme = 0;
        // Every other view has its colour by ApplyExtensionColors.
        fAddressRowThemed = false;
        ApplyExtensionColors();
    }
    fAddressRowThemed = themed;
}
#endif

void BrowserWindow::WindowActivated(bool active)
{
    BrowserWindowBase::WindowActivated(active);
    UpdatePulse();
#if SUMMIT_MODERN_WEBKIT
    if (fSmall) LookAtSmallWindow();
    if (fShareJoined) {
        if (auto* tab = FindTabByID(fSelected)) {
            if (active && tab->mirror) fTakeShared = tab->sharedID;
            if (!active && !tab->mirror) RequestTabPicture(fSelected);
        }
        PublishSharedTabs();
    }
    if (!active && fTabCycle.Active()) { fTabCycle.Cancel(); HideTabSwitcher(); fStatus->SetText(""); }
    if (!active && fCardTab && !fCardFocused) CloseTabCard();
    if (!active) {
        CancelGesture();
        FinishSwipe(false);
        HideSearchButton();
    }
    if (fTabStrip && fExtensionColors.HasUInt32("frame_inactive")) fTabStrip->Invalidate();
#if SUMMIT_AIROS
    LookForCover();
    KeptAboveWindowsLook();
#endif
#endif
    SyncBrowserWindow();
    if (!active) HideSuggestions();
    if (active) {
        if (fWindowAttention) {
            fWindowAttention = false;
            RefreshChrome();
        }
        fActivatedAt = system_time();
        AnnouncePointer();
        // The application sends new tabs and extension requests to the front window.
        BMessage activated(kWindowActivated);
        activated.AddMessenger("window", BMessenger(this));
        be_app->PostMessage(&activated);
    }
}
#endif

#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::SetTranslateButton(bool visible, bool active, const std::string& tip)
{
    static_cast<AddressControl*>(fAddress)->SetTranslate(visible, active, tip);
}
void BrowserWindow::SetFeedButton(bool visible, const std::string& tip)
{
    static_cast<AddressControl*>(fAddress)->SetFeed(visible, tip);
}
BRect BrowserWindow::FeedButtonFrame()
{
    auto* button = static_cast<AddressControl*>(fAddress)->FeedButton();
    if (!button || button->IsHidden(button)) return BRect();
    return button->ConvertToScreen(button->Bounds());
}
BRect BrowserWindow::TranslateButtonFrame()
{
    auto* button = static_cast<AddressControl*>(fAddress)->TranslateButton();
    if (!button || button->IsHidden(button)) return BRect();
    return button->ConvertToScreen(button->Bounds());
}
#endif

void BrowserWindow::SetLocked(bool locked)
{
    if ((!fPrivate && !fTor && !fOwnerSpace) || fLocked == locked) return;
    fLocked = locked;
    if (locked) {
        if (fMediaPanel.IsValid()) fMediaPanel.SendMessage(B_QUIT_REQUESTED);
        // Nothing plays on while nobody can see the window (#430).
        for (auto& tab : fTabs)
            if (tab.view) tab.view->SendMediaCommand("pause");
        EndPictureInPicture();
    }
    RefreshChrome();
    if (locked && !IsHidden()) Hide();
    else if (!locked && IsHidden()) {
        Show();
        Activate();
    }
}

void BrowserWindow::RefreshChrome()
{
#if SUMMIT_MODERN_WEBKIT
    if (fManyTabs) return;
    PublishSharedTabs();
    PublishOpenTabs();
    PublishHiddenViews();
    PlaceLiveFolders();
    if (fPreviewPage) {
        const auto& url = fPreviewPage->ShownURL();
        const auto host = AddressHost(url);
        fPreviewSite->SetText(("Preview · " + DisplayAddress(host.empty() ? url : host)).c_str());
        fPreviewSite->SetToolTip(DisplayAddress(url).c_str());
    }
    // Extensions' Tab.isArticle and isInReaderMode, when they change.
    for (auto& tab : fTabs) {
        // A page in Reader view is still an article.
        const std::pair reader { (tab.readerAvailable || tab.readerActive) && !tab.processExited && tab.loadError.empty(), tab.readerActive };
        if (tab.reportedReader != reader) {
            tab.reportedReader = reader;
            fWebKitContext->SetBrowserTabReader(tab.view, reader.first, reader.second);
        }
    }
    const auto* active = ActiveTab();
    static_cast<AddressControl*>(fAddress)->SetReader(active && !active->processExited
        && active->loadError.empty() && (active->readerActive || active->readerAvailable),
        active && active->readerActive, active && !active->loading && !active->readerExtracting && !active->processExited);
    // An off-the-record visit (#345): the mask, whatever the page shows.
    static_cast<AddressControl*>(fAddress)->SetOffTheRecord(active && active->offTheRecord,
        active && active->offTheRecord ? "Off the record: this tab keeps no history of " + active->offTheRecord->site
            + ", and its cookies and site data are forgotten when it leaves the site or closes" : std::string());
    ShowSearchEngine();
    static_cast<AddressControl*>(fAddress)->SetCapture({ std::pair { active && active->capturingCamera, active && active->cameraMuted },
        std::pair { active && active->capturingMicrophone, active && active->microphoneMuted },
        std::pair { active && active->capturingScreen, active && active->screenMuted } });
    const bool hasCertificate = active && !active->loading && !active->processExited && active->loadError.empty()
        && active->url == active->connectionCertificate.GetString("url", "")
        && active->connectionCertificate.HasString("sha256");
    RefreshTranslateButton();
    RefreshFeedButton();
    // A plain http page is marked "Not secure" (#415), as in Chrome and Firefox.
    const bool insecure = active && !active->processExited && active->loadError.empty() && InsecurePage(active->url);
    static_cast<AddressControl*>(fAddress)->SetCertificate(hasCertificate || insecure, hasCertificate
        && active->connectionCertificate.GetBool("verified", false)
        && !active->connectionCertificate.GetBool("mixedContent", false), insecure);
    // Onion sites in Tor windows, and sites that have one (#331).
    static_cast<AddressControl*>(fAddress)->SetOnionSite(fTor && active && !active->loading && !active->processExited
        && active->loadError.empty() && tor::IsOnionURL(active->url));
    static_cast<AddressControl*>(fAddress)->SetOnionLocation(active && !active->onionAddress.empty() && active->url == active->onionPage
            && !tor::IsOnionURL(active->url),
        fTor ? "This site has a .onion address: open it" : "This site has a .onion address: open it in a Tor window");
    RefreshShield();
    if (fCertificateWindow.IsValid() && (!hasCertificate || fCertificateTab != active->id
        || fCertificateGeneration != active->loadGeneration
        || fCertificateVerified != active->connectionCertificate.GetBool("verified", false)
        || fCertificateMixedContent != active->connectionCertificate.GetBool("mixedContent", false))) {
        fCertificateWindow.SendMessage(B_QUIT_REQUESTED);
        fCertificateWindow = {};
    }
#endif
    std::vector<StripTab> labels;
    std::vector<TabGroupLabel> groupLabels;
#if SUMMIT_MODERN_WEBKIT
    if (NormalizeTabGroups()) {
        SyncBrowserWindow();
        SaveSession();
    }
    // Across the top each group is one of its own, "Outer / Inner" (#736).
    for (const auto& group : fTabGroups)
        groupLabels.push_back({group.id, group.parent ? groups::FullTitle(CoreGroups(), group.id) : group.title, TabGroupColor(group.color),
            group.collapsed, group.parent, group.title});
    if (!PinsOn()) {
        std::vector<PinFolderLabel> folderLabels;
        for (const auto& folder : fPinFolders) folderLabels.push_back({folder.id, PinFolderTitle(folder.id), ""});
        fTabStrip->SetPinFolders(std::move(folderLabels));
    }
#endif
    ListUnusedPins();
    // Without Firefox's tabs.hide() and other spaces' tabs (#629): they are
    // not in the strip (the shown tab always is).
    for (const auto* listed : ListedTabs(true)) {
        const auto& tab = *listed;
        labels.push_back({tab.id, tab.ShownTitle(), tab.loading, tab.errorView ? nullptr : fFavicons->Icon(tab.url),
            tab.capturingCamera || tab.capturingMicrophone || tab.capturingScreen});
#if SUMMIT_MODERN_WEBKIT
        // Faded when unloaded, a pin's name and unread count (#632).
        DecorateTabLabel(labels.back(), tab);
#endif
        labels.back().url = tab.url;
        labels.back().highlighted = tab.highlighted;
#if SUMMIT_MODERN_WEBKIT
        labels.back().agent = fAgentTabs.contains(tab.id);
#endif
        labels.back().dialog = tab.dialogWaiting && tab.id != fSelected;
#if SUMMIT_MODERN_WEBKIT
        labels.back().pinned = tab.pinned;
        labels.back().visit = tab.offTheRecord != nullptr;
        labels.back().group = tab.group;
        labels.back().pinFolder = tab.pinned ? tab.pinFolder : 0;
        labels.back().audio = tab.audioMuted ? TabAudio::Muted : tab.playingAudio ? TabAudio::Playing : TabAudio::None;
        if (tab.container) {
            if (auto container = summit::Containers::Shared().Find(tab.container)) {
                labels.back().container = true;
                labels.back().containerColor = {uint8(container->rgb >> 16), uint8(container->rgb >> 8), uint8(container->rgb), 255};
                labels.back().containerName = container->name;
                labels.back().containerTemporary = container->temporary;
            }
        }
#endif
    }
#if SUMMIT_MODERN_WEBKIT
    // Tiled tabs (#336): a line along their tops.
    PruneTilings();
    for (auto& label : labels)
        if (const auto* tiling = TilingOf(label.id)) {
            label.tiling = tiling->id;
            label.tileShown = TabOnScreen(label.id);
            // Its cell in the tiling's entry of a vertical strip (Split View).
            const auto cells = StripCells(*tiling);
            for (const auto& cell : cells.cells)
                if (cell.tab == label.id) {
                    label.cellLeft = float(cell.left);
                    label.cellRight = float(cell.right);
                    label.cellTop = cell.top;
                    label.cellBottom = cell.bottom;
                    label.cellRows = cells.rows;
                }
        }
    RefreshTilingMenu();
    if (PinsOn()) LabelPins(labels);
#endif
    fTabStrip->SetTabs(std::move(labels), SelectedTabID(), std::move(groupLabels));
    // Website colours (#643) and media cards (#646) follow the tabs.
    RefreshLook();
#if SUMMIT_MODERN_WEBKIT
    UpdateSpaceFoot();
    // The containers its tabs hold (temporary ones go without, #634).
    ReportHeldContainers();
    // The preview page's own Shift+click navigates in it (#645).
    if (fPreviewPage && fPreviewPage->view) fPreviewPage->view->SetLinkOpenRules(0, false);
    // Close tabs not used for… (#633): the timer follows the tabs.
    ScheduleTabCleanUp();
    // An extension's pop-up window has no tab strip while it has one tab.
    if ((fExtensionPopup || fSmall) && fWebApp.empty()) {
        const bool strip = fTabs.size() > 1 && !fFullScreenTab;
        if (strip && fTabRow->IsHidden(fTabRow)) fTabRow->Show();
        else if (!strip && !fTabRow->IsHidden(fTabRow)) fTabRow->Hide();
    }
    ReportExtensionTabProperties();
    // Closed, moved and renamed tabs, for the Deskbar capture indicator (#439).
    ReportCaptureTabs();
#endif
    NoteWindowIcon();
    if (auto* tab = ActiveTab()) {
        fBookmarkButton->SetEnabled(Bookmarkable(tab->url));
        const bool bookmarked = fShared->Read([&](const Profile& profile) { return profile.bookmarks.Contains(tab->url); });
        fBookmarkButton->SetIcon(bookmarked ? Icon::BookmarkFilled : Icon::Bookmark);
#if SUMMIT_MODERN_WEBKIT
        const std::string shown = tab->name.empty() ? tab->ShownTitle() : tab->name;
#else
        const std::string& shown = tab->ShownTitle();
#endif
        const std::string title = fLocked ? std::string(fTor ? "Summit private browsing with Tor (locked)" : fPrivate ? "Summit private browsing (locked)" : "Locked space — Summit") :
#if SUMMIT_MODERN_WEBKIT
            (fWindowAttention ? "● " : "") + fTitlePreface + // Firefox's windows.update({titlePreface}).
#endif
            (!fWebApp.empty() ? (shown.empty() || shown == fWebAppName ? fWebAppName
            : shown + " — " + fWebAppName) : shown + (fTor ? " — Summit private browsing with Tor" : fPrivate ? " — Summit private browsing" : fAutomated ? " — Summit (automated)" : " — Summit")
#if SUMMIT_MODERN_WEBKIT
            + fProfileTitle // Browser profiles (#157).
#endif
            );
        if (title != Title()) {
            SetTitle(title.c_str());
            std::lock_guard lock(sWindowListLock);
            for (auto& entry : sWindowList) if (entry.key == fKey) entry.title = fLocked ? std::string("(locked)")
                : fTor ? shown + " (Tor)" : fPrivate ? shown + " (Private)" : shown;
        }
        fBack->SetEnabled(tab->back || (tab->errorView && tab->errorBack) || tab->safetyView); fForward->SetEnabled(tab->forward);
        fReload->SetEnabled(true);
        fReload->SetIcon(tab->loading ? Icon::Stop : Icon::Reload);
        fProgress->SetProgress(tab->loading ? std::max(0.03f, tab->progress) : 0);
        if (fMobile) RefreshMobileChrome();
        // The Haiku look shows progress in the status bar, like WebPositive.
        const bool showProgress = fInterfaceStyle == "haiku" && tab->loading;
        if (showProgress) {
            fStatusProgress->SetTo(std::max(0.03f, tab->progress));
            if (fStatusProgress->IsHidden(fStatusProgress)) fStatusProgress->Show();
        } else if (!fStatusProgress->IsHidden(fStatusProgress)) fStatusProgress->Hide();
    }
#if SUMMIT_MODERN_WEBKIT
    else if (fSpaceCover) {
        const std::string space = SpaceLabelText(ActiveSpace()), title = space + " — Summit" + fProfileTitle;
        if (title != Title()) {
            SetTitle(title.c_str());
            std::lock_guard lock(sWindowListLock);
            for (auto& entry : sWindowList) if (entry.key == fKey) entry.title = space;
        }
        fBookmarkButton->SetEnabled(false);
        fBookmarkButton->SetIcon(Icon::Bookmark);
        fBack->SetEnabled(false);
        fForward->SetEnabled(false);
        fReload->SetIcon(Icon::Reload);
        fReload->SetEnabled(false);
        fProgress->SetProgress(0);
        if (!fStatusProgress->IsHidden(fStatusProgress)) fStatusProgress->Hide();
        if (fMobile) RefreshMobileChrome();
    }
#endif
    ShowZoom();
}

std::string BrowserWindow::ClearHistoryQuestion() const
{
    std::string text = "Remove every page from your history, what you typed in forms and the privacy statistics?";
    // Preferences can clear one of them (#1318).
    if (const auto all = fShared->ClearsHistoriesText(); !all.empty()) text += "\n\n" + all + " To clear only one, use Settings › History and data.";
    text += "\n\nBookmarks and open tabs are kept. Back and Forward lists in open tabs are cleared.";
    if (const auto synced = fShared->FormsSyncedText(); !synced.empty()) text += "\n\n" + synced;
    return text;
}

BrowserWindow::Tab* BrowserWindow::FindTabByID(int64 id)
{
#if SUMMIT_MODERN_WEBKIT
    if (fPreviewPage && fPreview.page == id) return &*fPreviewPage;
#endif
    for (auto& tab : fTabs) if (tab.id == id) return &tab;
    return nullptr;
}

void BrowserWindow::ProfileChanged(const BMessage& message)
{
#if SUMMIT_MODERN_WEBKIT
    if (message.GetUInt32("changes", 0) & SharedProfile::kSettingsChanged)
        for (auto& tab : fTabs) ApplySiteMute(tab, true);
    if (message.GetUInt32("changes", 0) & (SharedProfile::kDarkPagesChanged | SharedProfile::kHistoryCleared)) RefreshDarkPages();
#endif
    const uint32 changes = message.GetUInt32("changes", 0);
    BMessenger sender;
    message.FindMessenger("sender", &sender);
    if (changes & SharedProfile::kIconChanged) {
        // Another window stored a new icon; this window's copy is out of date.
        const char* url = nullptr;
        if (sender != BMessenger(this) && message.FindString("icon_url", &url) == B_OK) fFavicons->Forget(url);
        fWindowIconStale = true;
        PagesChanged();
        RefreshChrome();
        RefreshBookmarks();
    }
    if (changes & SharedProfile::kIconsCleared) {
        fFavicons = std::make_unique<FaviconCache>(fShared->Path().parent_path() / "Favicons", !fPrivate);
        fWindowIconStale = true;
        PagesChanged();
        RefreshChrome();
        RefreshBookmarks();
    }
    if (changes & (SharedProfile::kHistoryChanged | SharedProfile::kHistoryCleared)) {
        PagesChanged();
        RefreshBookmarks();
        if (auto* tab = ActiveTab(); tab && tab->url == kBookmarksPage && tab->bookmarkQuery) RefreshInternalPage(*tab);
    }
    if (changes & SharedProfile::kHistoryCleared) {
        // Recently closed tabs are history too.
        fClosedTabs.clear();
#if SUMMIT_MODERN_WEBKIT
        ForgetWaysBack();
        ClearTabChanges();
        ForgetTabPictures();
        ReportHeldContainers();
        fSearchSuggestions.Clear();
#endif
    }
    // So are the privacy statistics of the time cleared (#342).
    if (changes & (SharedProfile::kHistoryCleared | SharedProfile::kOwnHistoryCleared))
        if (auto* tab = ActiveTab(); tab && (tab->url == kHistoryPage || tab->url == kPrivacyReportPage)) RefreshInternalPage(*tab);
    if (changes & SharedProfile::kZoomChanged && message.GetBool("private", false) == fPrivate) {
        // The same site in other tabs and windows follows, as in Firefox.
        const std::string key = message.GetString("zoom_key", "");
        const double zoom = fShared->SiteZoom(key, fPrivate);
        for (auto& tab : fTabs) {
            if (key.empty() || tab.zoomKey != key || tab.zoomPerTab || tab.zoomDisabled || std::fabs(tab.pageZoom - zoom) < 0.001) continue;
            tab.view->SetZoomFactor(zoom);
            tab.pageZoom = zoom;
        }
        ShowZoom();
    }
#if SUMMIT_MODERN_WEBKIT
    if (changes & SharedProfile::kExtensionsPinnedChanged) RefreshExtensionActions();
    if (changes & SharedProfile::kExtensionsInstalledChanged) {
        for (auto& tab : fTabs) UpdateStoreOffer(tab);
        if (fSidebarView) {
            const auto sidebars = fShared->ExtensionSidebars();
            if (std::none_of(sidebars.begin(), sidebars.end(), [&](const auto& panel) { return panel.identifier == fSidebarExtension; }))
                CloseSidebar();
        }
        RestoreSidebar();
    }
#endif
    if (changes & SharedProfile::kBookmarksChanged) {
#if SUMMIT_MODERN_WEBKIT
        ReportBookmarkChanges();
#endif
        PagesChanged();
        RefreshBookmarks();
        RefreshChrome();
        if (auto* tab = ActiveTab(); tab && tab->url == kBookmarksPage) RefreshInternalPage(*tab);
    }
    if (changes & SharedProfile::kReadingListChanged) {
        // Reading List (#156): its page shows the change (the menu is made when opened).
        PagesChanged();
        // Not while it is going to an item: writing it again would stop that.
        if (auto* tab = ActiveTab(); tab && tab->url == kReadingListPage && !tab->loading && !ReadingListPageLeaving(*tab))
            RefreshInternalPage(*tab);
    }
#if SUMMIT_MODERN_WEBKIT
    if (changes & (SharedProfile::kClosedSessionsChanged | SharedProfile::kHistoryCleared)) RefreshArchivePage();
#endif
    if (changes & SharedProfile::kSettingsChanged) {
        ShowSearchEngine();
#if SUMMIT_MODERN_WEBKIT
        ApplyShortcutSettings();
#endif
#if SUMMIT_MODERN_WEBKIT
        // Tab preferences (#632, #633, #645): badges, the clean-up timer, link clicks.
        if (const auto before = fTabPrefs; (ReadTabPreferences(), fTabPrefs != before)) RefreshChrome();
        if (fSmall) {
            RefreshSmallWindowSpaces();
            LookAtSmallWindow();
        }
        // Website colours (#643) and Page Tweaks (#637).
        ReadLookPreferences();
        ReadReaderLook();
        ApplyPageTweaks(nullptr);
#endif
#if SUMMIT_MODERN_WEBKIT
        if (const auto aids = ReadAccessibilityAids(*fShared, fPrivate); aids != fAids) {
            fAids = aids;
            for (auto& tab : fTabs) {
                ApplyAccessibilityAids(tab.view, fAids);
                if (tab.captivePortal) {
                    BMessage plain;
                    plain.AddBool("httpsFirst", false);
                    tab.view->SetPageSettings(plain);
                }
            }
            if (fCaretBrowsingItem) fCaretBrowsingItem->SetMarked(fAids.caretBrowsing);
            if (fReducedMotionItem) fReducedMotionItem->SetMarked(fAids.reduceMotion);
            if (fIncreasedContrastItem) fIncreasedContrastItem->SetMarked(fAids.increaseContrast);
            if (fOverrideColorsItem) fOverrideColorsItem->SetMarked(fAids.overrideColors);
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        // Tabs in Responsive Design Mode keep their device's agent.
        for (auto& tab : fTabs)
            if (!ResponsiveUserAgent(tab.responsive)) tab.view->SetCustomUserAgent(NormalUserAgent(tab));
#endif
        const auto [bar, style, vertical, collapsed] = fShared->Read([](const Profile& profile) {
            return std::make_tuple(profile.showBookmarksBar, profile.interfaceStyle, profile.verticalTabs, profile.verticalTabsCollapsed);
        });
        const int width = fShared->Read([](const Profile& profile) { return profile.verticalTabsWidth; });
        if (bar != fBookmarksBarVisible) {
            fBookmarksBarVisible = bar;
            UpdateBookmarksRow();
            fBookmarksBarItem->SetLabel(bar ? "Hide bookmarks bar" : "Show bookmarks bar");
        }
        const bool right = fShared->Read([](const Profile& profile) { return profile.sidebarSide == "right"; });
        if (style != fInterfaceStyle || vertical != fVerticalTabs || right != fSidebarRight) {
            fVerticalTabs = vertical;
            fSidebarRight = right;
            fVerticalTabsCollapsed = collapsed;
            fVerticalTabsWidth = width;
            fInterfaceStyle = style;
            ApplyInterfaceStyle();
            RefreshChrome();
        } else if (collapsed != fVerticalTabsCollapsed || width != fVerticalTabsWidth) {
            // Only the sidebar's width: it stays where it is (its edge may
            // be held: the strip must not leave the window mid-drag).
            fVerticalTabsCollapsed = collapsed;
            fVerticalTabsWidth = width;
#if SUMMIT_MODERN_WEBKIT
            if (!fMobile) UpdateTabSidebar();
#endif
        }
#if SUMMIT_MODERN_WEBKIT
        if (const bool wanted = fShared->Read([](const Profile& profile) { return profile.addressInSidebar; }); wanted != fAddressInSidebar) {
            fAddressInSidebar = wanted;
            PlaceAddress();
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        SetUpVpnButton();
        // Spaces added, renamed, deleted here, in another window or by Sync
        // (#629), and pins (#1030), which are in them.
        const bool spaces = RefreshSpaces();
        if (RefreshPins() || spaces) {
            if (auto* active = ActiveTab()) FollowTabToSpace(*active);
            RefreshChrome();
            SaveSession();
        }
        SpaceLocksChanged();
#endif
    }
    // The mobile lists show bookmarks, the Reading List and history as they are now.
    if (fMobile && fMobileUI.panel == 2
        && (changes & (SharedProfile::kBookmarksChanged | SharedProfile::kReadingListChanged | SharedProfile::kHistoryChanged)))
        RefreshMobileList();
}

void BrowserWindow::RequestNewWindow(const std::vector<std::string>& urls, bool privateWindow, bool tor)
{
    BMessage request(kNewWindow);
    for (const auto& url : urls) request.AddString("url", url.c_str());
    request.AddBool("private", privateWindow || tor);
    request.AddBool("tor", tor);
    // Cascade from this window.
    request.AddRect("frame", Frame().OffsetByCopy(24, 24));
    be_app->PostMessage(&request);
}

void BrowserWindow::ShowTabMenu(const BMessage& message, const BMessage* items)
{
    int64 id = 0;
    BPoint where;
#if SUMMIT_MODERN_WEBKIT
    // The strip's empty part (#633).
    if (message.FindInt64("id", &id) == B_OK && !id && message.FindPoint("where", &where) == B_OK) {
        ShowStripMenu(where);
        return;
    }
#endif
    if (message.FindInt64("id", &id) != B_OK || message.FindPoint("where", &where) != B_OK || !FindTabByID(id)) return;
    auto item = [id](const char* label, uint32 what) {
        auto* invocation = new BMessage(what);
        invocation->AddInt64("id", id);
        return new BMenuItem(label, invocation);
    };
    if (IsClosing()) return;
    // What belongs together is in a submenu, so that the menu fits a small
    // screen (#1030). One without a command that can be used now is disabled.
    auto addSubmenu = [this](BMenu* into, BMenu* submenu) {
        if (!submenu->CountItems()) { delete submenu; return; }
        bool enabled = false;
        for (int32 i = 0; i < submenu->CountItems(); ++i)
            if (auto* each = submenu->ItemAt(i); !dynamic_cast<BSeparatorItem*>(each)) enabled |= each->IsEnabled();
        submenu->SetTargetForItems(this);
        auto* entry = new BMenuItem(submenu);
        entry->SetEnabled(enabled);
        into->AddItem(entry);
    };
    auto* menu = new CancellableMenu("tab", fMenusCancelled);
    menu->AddItem(new BMenuItem("New tab", new BMessage(kNewTab)));
    menu->AddSeparatorItem();
    menu->AddItem(item("Reload tab", kReloadTab));
    menu->AddItem(item("Duplicate tab", kDuplicateTab));
#if SUMMIT_MODERN_WEBKIT
    const auto* clicked = FindTabByID(id);
    auto hygiene = [id](const char* label, const char* action) {
        auto* invocation = new BMessage(kTabHygiene);
        invocation->AddString("action", action);
        invocation->AddInt64("id", id);
        return new BMenuItem(label, invocation);
    };
    // Copy Address (#633): with several tabs selected, all of theirs.
    {
        size_t selected = 0;
        for (const auto& tab : fTabs) if (tab.highlighted || tab.id == fSelected) ++selected;
        const bool several = clicked && (clicked->highlighted || id == fSelected) && selected > 1;
        menu->AddItem(hygiene(several ? "Copy addresses" : "Copy address", "copy-addresses"));
    }
    if (clicked && !Unrecorded(*clicked))
        if (auto* send = SendToDeviceMenu("Send tab to device", clicked->url, clicked->title)) menu->AddItem(send);
    menu->AddSeparatorItem();
    auto* pin = item(clicked && clicked->pinned ? "Unpin tab" : "Pin tab", kPinTab);
    pin->Message()->AddBool("pinned", !(clicked && clicked->pinned));
    if (PinsOn() && clicked && clicked->offTheRecord && !clicked->pinned) pin->SetEnabled(false);
    menu->AddItem(pin);
    // Of a pin that is off the record too: they are about the pin.
    const bool pins = PinsOn() && clicked && (!clicked->offTheRecord || !clicked->pinID.empty());
    if (pins) AddFavoriteItem(menu, id);
    if (clicked && clicked->pinned && !clicked->offTheRecord) {
        if (!clicked->pinTarget.empty() && clicked->pinTarget != clicked->url) {
            const auto label = "Back to pinned page · " + AddressHost(clicked->pinTarget);
            menu->AddItem(item(label.c_str(), kBackToPin));
        }
        auto* page = new BMenu("Pinned page");
        if (clicked->pinTarget != clicked->url && !WebActionURL(clicked->url).empty())
            page->AddItem(item("Use current page as pin", kUpdatePin));
        // Edit Pin…, Separate from Pin, Show Unread Count (#632).
        AddTabHygieneItems(page, id);
        addSubmenu(menu, page);
    }
    menu->AddItem(item("Rename tab…", kRenameTab));
    menu->AddItem(item("Change tab icon…", kChangeTabIcon));
    menu->AddItem(item("Show tab details", kShowTabCard));
    menu->AddSeparatorItem();
    // Tor windows (#330): new circuits for the tab's site.
    if (fTor) {
        auto* circuit = item("New Tor connection for this site", kNewTorCircuit);
        circuit->SetEnabled(clicked && (clicked->url.rfind("http://", 0) == 0 || clicked->url.rfind("https://", 0) == 0));
        menu->AddItem(circuit);
    }
    // Off-the-record visits (#345): the tab's site in a session of its own.
    if (!fPrivate) {
        if (clicked && clicked->offTheRecord) menu->AddItem(item("End off-the-record visit", kEndOffTheRecord));
        else {
            auto* otr = item("Reload off the record", kReloadOffTheRecord);
            otr->SetEnabled(clicked && !requestotr::VisitSite(clicked->url).empty());
            menu->AddItem(otr);
        }
    }
    // What is about its site, not this tab alone.
    auto* site = new BMenu("This site");
    // Containers (#634, #635): the page again in another container, and
    // the site always in one.
    if (!fPrivate && fWebApp.empty() && clicked && !clicked->offTheRecord) {
        const auto list = Containers::Shared().List();
        auto* reopenIn = new BMenu("Reopen in");
        if (clicked->container) {
            auto* none = new BMessage(kReopenInContainer);
            none->AddInt64("id", id);
            none->AddUInt32("container", 0);
            reopenIn->AddItem(new BMenuItem("No container", none));
        }
        BMessage then(kReopenInContainer);
        then.AddInt64("id", id);
        reopenIn->AddItem(new BMenuItem("New temporary container", NewTemporaryContainerMessage(then)));
        const auto ruleSite = ContainerRuleSite(clicked->url);
        uint32 ruled = 0;
        if (!ruleSite.empty()) {
            const auto rules = Containers::Shared().Rules();
            for (const auto& rule : rules) if (rule.host == ruleSite) ruled = rule.container;
        }
        auto* always = new BMenu("Always open in");
        bool separated = false;
        for (const auto& container : list) {
            const rgb_color color = {uint8(container.rgb >> 16), uint8(container.rgb >> 8), uint8(container.rgb), 255};
            if (container.id != clicked->container) {
                if (!separated) { reopenIn->AddSeparatorItem(); separated = true; }
                auto* into = new BMessage(kReopenInContainer);
                into->AddInt64("id", id);
                into->AddUInt32("container", container.id);
                reopenIn->AddItem(NewColorMenuItem(container.name.c_str(), into, color));
            }
            // Temporary containers go: a rule naming one would not last.
            if (container.temporary) continue;
            auto* rule = new BMessage(kAlwaysOpenSiteIn);
            rule->AddInt64("id", id);
            rule->AddUInt32("container", container.id);
            auto* choice = NewColorMenuItem(container.name.c_str(), rule, color);
            choice->SetMarked(container.id == ruled);
            always->AddItem(choice);
        }
        if (ruled) {
            always->AddSeparatorItem();
            auto* forget = new BMessage(kAlwaysOpenSiteIn);
            forget->AddInt64("id", id);
            forget->AddUInt32("container", 0);
            always->AddItem(new BMenuItem("Any container", forget));
        }
        reopenIn->SetTargetForItems(this);
        always->SetTargetForItems(this);
        menu->AddItem(new BMenuItem(reopenIn));
        auto* alwaysItem = new BMenuItem(always);
        alwaysItem->SetEnabled(!ruleSite.empty() && always->CountItems() > 0);
        site->AddItem(alwaysItem);
    }
    {
        const bool muted = clicked && fShared->Read([&](const Profile& profile) { return SiteMuted(profile.mutedSites, clicked->url); });
        auto* mute = item(muted ? "Unmute site" : "Mute site", kToggleSiteMute);
        // It is remembered, so not for what must leave no trace.
        mute->SetEnabled(clicked && !Unrecorded(*clicked) && !MuteSiteName(clicked->url).empty());
        site->AddItem(mute);
    }
    // Forget This Site… (#328): the tab's site, after asking.
    if (!fPrivate) {
        auto* forget = item("Forget this site…", kForgetSiteFromTab);
        forget->SetEnabled(clicked && !ShieldSite(*clicked).empty());
        site->AddItem(forget);
    }
    addSubmenu(menu, site);
    menu->AddSeparatorItem();
    // Tab groups: a new one, or one of the window's; pinned tabs are in none.
    auto* groups = new BMenu("Add tab to group");
    groups->AddItem(item("New group", kAddTabToGroup));
    if (clicked && clicked->group && summit::groups::Path(CoreGroups(), clicked->group).size() < size_t(summit::groups::kMaxDepth)) {
        auto* inside = item("New group inside this one", kAddTabToGroup);
        inside->Message()->AddInt64("inside", clicked->group);
        groups->AddItem(inside);
    }
    bool separated = false;
    for (const auto& group : fTabGroups) {
        if (clicked && clicked->group == group.id) continue;
        if (!separated) { groups->AddSeparatorItem(); separated = true; }
        auto* add = new BMessage(kAddTabToGroup);
        add->AddInt64("id", id);
        add->AddInt64("group", group.id);
        groups->AddItem(NewColorMenuItem(TabGroupTitle(group.id).c_str(), add, TabGroupColor(group.color)));
    }
    groups->SetTargetForItems(this);
    auto* addToGroup = new BMenuItem(groups);
    addToGroup->SetEnabled(clicked && !clicked->pinned);
    menu->AddItem(addToGroup);
    if (clicked && clicked->group) {
        menu->AddItem(item("Remove from group", kRemoveTabFromGroup));
        // What its label's menu has, for the keyboard.
        auto* group = new BMenu("Tab group");
        FillTabGroupMenu(group, clicked->group);
        menu->AddItem(group);
    }
    // Another place: in its strip, a space, a window.
    auto* moves = new BMenu("Move");
    if (pins) AddPinPlaceItems(moves, id);
    else if (clicked && clicked->pinned) AddPinFolderItems(moves, *clicked);
    // Spaces (#629): the other spaces, or a new one; pinned tabs show by
    // their container instead.
    if (SpacesOn()) {
        auto* spaces = new BMenu("To space");
        FillMoveToSpaceMenu(spaces, id);
        auto* moveToSpace = new BMenuItem(spaces);
        moveToSpace->SetEnabled(clicked && (!clicked->pinned || pins));
        moves->AddItem(moveToSpace);
    }
    auto* move = item("To new window", kMoveTabToNewWindow);
    move->SetEnabled(fTabs.size() > 1);
    if (moves->CountItems()) moves->AddSeparatorItem();
    moves->AddItem(move);
    if (clicked) AddMoveTabItems(moves, *clicked);
    addSubmenu(menu, moves);
    if (!pins && clicked) AddPinFolderMenu(menu, *clicked);
    AddTilingItems(menu, id);
    menu->AddSeparatorItem();
    menu->AddItem(item(clicked && clicked->audioMuted ? "Unmute tab" : "Mute tab", kToggleTabMute));
    // Media controls for a tab playing sound (#144), through the page's Media
    // Session action handlers, as the media keys do.
    if (clicked && (clicked->playingAudio || !clicked->nowPlaying.empty())) {
        menu->AddSeparatorItem();
        if (!clicked->nowPlaying.empty()) {
            auto* playing = new BMenuItem(ShortLabel(clicked->nowPlaying, 60).c_str(), nullptr);
            playing->SetEnabled(false);
            menu->AddItem(playing);
        }
        auto media = [&](const char* label, const char* command) {
            auto* invocation = item(label, kTabMediaCommand);
            invocation->Message()->AddString("command", command);
            menu->AddItem(invocation);
        };
        media(clicked->playingAudio ? "Pause" : "Play", clicked->playingAudio ? "pause" : "play");
        media("Previous track", "previous");
        media("Next track", "next");
        menu->AddSeparatorItem();
    }
    // Frees what the page holds; it loads again when selected (#116).
    auto* unloads = new BMenu("Unload");
    auto* unload = item("This tab", kDiscardTab);
    unload->SetEnabled(clicked && !TabOnScreen(id) && clicked->deferredURL.empty());
    unloads->AddItem(unload);
    // #633: the others (not those on screen, playing or capturing).
    auto* unloadOthers = hygiene("Other tabs", "unload-others");
    unloadOthers->SetEnabled(fTabs.size() > 1);
    unloads->AddItem(unloadOthers);
    addSubmenu(menu, unloads);
#else
    auto* move = item("Move tab to new window", kMoveTabToNewWindow);
    move->SetEnabled(fTabs.size() > 1);
    menu->AddItem(move);
#endif
    menu->AddSeparatorItem();
    menu->AddItem(item("Close tab", kCloseTab));
#if SUMMIT_MODERN_WEBKIT
    auto* closing = new BMenu("Close tabs");
    auto* others = item("Other tabs", kCloseOtherTabs);
    // Tabs of other spaces and hidden ones are not on show, and stay.
    const auto closes = [&](const Tab& tab) { return tab.id != id && InStrip(tab); };
    others->SetEnabled(std::any_of(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return !tab.pinned && closes(tab); }));
#else
    auto* others = item("Close other tabs", kCloseOtherTabs);
    others->SetEnabled(fTabs.size() > 1);
    menu->AddItem(others);
#endif
#if SUMMIT_MODERN_WEBKIT
    closing->AddItem(others);
    // #633: pinned tabs stay.
    auto* left = hygiene("Tabs to the left", "close-left");
    const auto place = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& tab) { return tab.id == id; });
    left->SetEnabled(std::any_of(fTabs.begin(), place, [&](const Tab& tab) { return !tab.pinned && closes(tab); })
        && !(clicked && clicked->pinned));
    closing->AddItem(left);
    auto* right = item("Tabs to the right", kCloseTabsToRight);
    right->SetEnabled(std::any_of(place, fTabs.end(), closes));
    closing->AddItem(right);
    auto* duplicates = hygiene("Duplicate tabs", "close-duplicates");
    duplicates->SetEnabled(!DuplicateTabs(HygieneTabs()).empty());
    closing->AddItem(duplicates);
    addSubmenu(menu, closing);
    auto* reopen = new BMenuItem("Reopen closed tab", new BMessage(kReopenTab));
    reopen->SetEnabled(HasClosedTab());
    menu->AddItem(reopen);
    menu->AddSeparatorItem();
    menu->AddItem(new BMenuItem("Bookmark all tabs", new BMessage(kBookmarkAllTabs)));
    auto* sort = new BMenu("Sort and tidy");
    sort->AddItem(hygiene("Sort by site", "sort-site"));
    sort->AddItem(hygiene("Sort by title", "sort-title"));
    sort->AddSeparatorItem();
    AddTidyItem(sort);
    addSubmenu(menu, sort);
    AddTabChangeItems(menu, false);
    // The extensions' items for the tab (menus context "tab", #374).
    if (items) {
        const int32 before = menu->CountItems();
        menu->AddSeparatorItem();
        AddBrowserExtensionMenuItems(menu, *items, this, false);
        if (menu->CountItems() == before + 1) delete menu->RemoveItem(before);
        else {
            BMessage closed(kExtensionBrowserMenuClosed);
            closed.AddUInt64("request", fExtensionMenuRequest);
            menu->SetNotices(BMessenger(this), BMessage(uint32(0)), closed);
        }
    }
#else
    (void)items;
#endif
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(where, true, false, true);
}

void BrowserWindow::ShowTabListMenu(const BMessage& message)
{
    BPoint where;
    if (message.FindPoint("where", &where) != B_OK || IsClosing()) return;
    // Every tab with its icon and title, the current one marked, as Firefox's
    // List All Tabs: the way to a tab scrolled out of the strip.
    auto* menu = new CancellableMenu("tab-list", fMenusCancelled);
#if SUMMIT_MODERN_WEBKIT
    int64 previousGroup = 0;
    const auto listGroups = CoreGroups();
#endif
    for (const auto* listed : ListedTabs(false)) {
        const auto& tab = *listed;
#if SUMMIT_MODERN_WEBKIT
        // A group's tabs under its name (and colour), indented; a collapsed
        // group's too, so that they can be reached.
        if (tab.group != previousGroup) {
            // An inner group is indented under the one around it (#736).
            const auto before = groups::Path(listGroups, previousGroup), path = groups::Path(listGroups, tab.group);
            size_t depth = 0;
            while (depth < path.size() && depth < before.size() && path[depth] == before[depth]) ++depth;
            if (!depth) menu->AddSeparatorItem();
            for (; depth < path.size(); ++depth) {
                const auto* group = FindTabGroup(path[depth]);
                if (!group) continue;
                std::string name = std::string(4 * depth, ' ') + (group->title.empty() ? "Unnamed group" : group->title);
                if (group->collapsed) name += "  (collapsed)";
                auto* toggle = new BMessage(kToggleTabGroup);
                toggle->AddInt64("group", group->id);
                menu->AddItem(NewColorMenuItem(name.c_str(), toggle, TabGroupColor(group->color)));
            }
            previousGroup = tab.group;
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        std::string label = TabListTitle(tab);
#else
        std::string label = tab.ShownTitle();
#endif
        if (label.empty()) label = tab.url.empty() ? "New tab" : tab.url;
        // BMenu does not truncate; cut long titles at a character boundary.
        if (label.size() > 70) {
            size_t cut = 70;
            while (cut && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
            label = label.substr(0, cut) + "…";
        }
#if SUMMIT_MODERN_WEBKIT
        if (tab.audioMuted) label += "  (muted)";
        else if (tab.playingAudio) label += "  (playing)";
#endif
        auto* select = new BMessage(kSelectTab);
        select->AddInt64("id", tab.id);
#if SUMMIT_MODERN_WEBKIT
        label = std::string(4 * groups::Path(listGroups, tab.group).size(), ' ') + label;
#endif
#if SUMMIT_MODERN_WEBKIT
        // An unloaded tab's icon faded, as in the strip (#632).
        auto* item = NewPageMenuItem(label.c_str(), select, TabListIcon(tab));
#else
        auto* item = NewPageMenuItem(label.c_str(), select, tab.errorView ? nullptr : fFavicons->Icon(tab.url));
#endif
        item->SetMarked(tab.id == fSelected);
        menu->AddItem(item);
    }
    menu->SetTargetForItems(this);
    BRect button;
    if (message.FindRect("button", &button) != B_OK) {
        menu->Go(where, true, false, true);
        return;
    }
    // Right-aligned with the button at the window's right edge; in the tab
    // sidebar, at the window's left, left-aligned with it. Either way it
    // starts inside the window: a menu opens on the screen its corner is
    // on, which next to a window at a screen's edge was another screen.
    float width = 0, height = 0;
    menu->GetPreferredSize(&width, &height);
    if (!fTabStrip->Vertical()) where.x = std::min(where.x, button.right + 1 - width);
    else where.x = button.left;
    const BRect frame = Frame();
    where.x = std::clamp(where.x, frame.left, std::max(frame.left, frame.right - 1));
    menu->Go(where, true, false, button, true);
}

#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::AddBackForwardItems(BMenu* menu, const Tab& tab, bool forward)
{
    // On an error page the page under it, still the tab's current one, is
    // the first step back.
    if (!forward && tab.errorView && tab.errorBack) {
        auto* back = NewPageMenuItem(MenuLabel({DisplayURL(tab.url), tab.title}).c_str(), new BMessage(kBack),
            fFavicons->Icon(tab.url));
        back->SetTarget(this);
        menu->AddItem(back);
    }
    BMessage entry;
    for (int32 index = 0; tab.backForward.FindMessage(forward ? "forward" : "back", index, &entry) == B_OK; ++index) {
        const std::string url = StoredURL(entry.GetString("url", ""));
        auto* go = new BMessage(kGoToHistoryItem);
        go->AddInt64("tab", tab.id);
        go->AddUInt64("item", entry.GetUInt64("item", 0));
        auto* item = NewPageMenuItem(MenuLabel({DisplayURL(url), entry.GetString("title", "")}).c_str(), go,
            fFavicons->Icon(url));
        item->SetTarget(this);
        menu->AddItem(item);
    }
}

// Back, Forward and Reload in a tab beside this one (#1370).
void BrowserWindow::OpenBeside(const Tab& tab, uint32 what, bool front)
{
    std::string url = tab.url;
    // On an error page Back leads to the page under it, which is the tab's.
    if (BMessage entry; what != kReloadOrStop && !(what == kBack && tab.errorView && tab.errorBack)) {
        if (tab.backForward.FindMessage(what == kForward ? "forward" : "back", 0, &entry) != B_OK) return;
        url = StoredURL(entry.GetString("url", ""));
    }
    if (url.empty()) return;
    const auto own = std::find_if(fTabs.begin(), fTabs.end(), [&](const Tab& each) { return each.id == tab.id; });
    // As a duplicate of an off-the-record visit's tab it joins the visit (#345).
    fNewTabVisit = tab.offTheRecord;
    CreateTab(url, front, nullptr, int32(own - fTabs.begin()) + 1, 0, 0, 0, tab.container);
}

void BrowserWindow::ShowBackForwardMenu(const BMessage& message)
{
    auto* tab = ActiveTab();
    BPoint where;
    if (!tab || IsClosing() || message.FindPoint("where", &where) != B_OK) return;
    auto* menu = new CancellableMenu("back-forward", fMenusCancelled);
    AddBackForwardItems(menu, *tab, message.GetBool("forward", false));
    if (!menu->CountItems()) {
        delete menu;
        return;
    }
    menu->SetAsyncAutoDestruct(true);
    // Released over the button, the menu stays open for a click.
    BRect button;
    if (message.FindRect("button", &button) == B_OK) menu->Go(where, true, false, button, true);
    else menu->Go(where, true, false, true);
}
#endif

#if SUMMIT_MODERN_WEBKIT
// RFC 6068: everything but unreserved characters escaped, lines as CRLF.
std::string MailtoEncode(const std::string& text)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (size_t index = 0; index < text.size(); ++index) {
        const unsigned char character = text[index];
        if (character == '\n' && (!index || text[index - 1] != '\r')) { encoded += "%0D%0A"; continue; }
        if (std::isalnum(character) || std::strchr("-._~", character)) encoded += static_cast<char>(character);
        else { encoded += '%'; encoded += hex[character >> 4]; encoded += hex[character & 15]; }
    }
    return encoded;
}
namespace {
// A shared file's name as a name in the Downloads folder.
std::string SharedFileName(std::string name)
{
    for (auto& character : name)
        if (character == '/' || static_cast<unsigned char>(character) < 0x20) character = '-';
    if (name.empty() || name == "." || name == "..") name = "shared file";
    if (name.size() > 200) name.resize(200);
    return name;
}
}

void BrowserWindow::ShareRequested(const BMessage& message)
{
    BMessenger view;
    const uint64 identifier = message.GetUInt64("identifier", 0);
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    if (!tab || tab->id != fSelected || IsClosing()) {
        BWebKitView::AnswerShareRequest(identifier, false);
        return;
    }
    BMessage share(message);
    share.AddInt64("tab", tab->id);
    ShowShareMenu(std::move(share));
}

void BrowserWindow::SharePage()
{
    auto* tab = ActiveTab();
    if (!tab || !(tab->url.starts_with("https://") || tab->url.starts_with("http://"))) return;
    BMessage share;
    share.AddString("title", tab->title.c_str());
    share.AddString("url", SharingAddress(*tab).c_str());
    share.AddInt64("tab", tab->id);
    ShowShareMenu(std::move(share));
}

void BrowserWindow::ShowShareMenu(BMessage share)
{
    const uint64 identifier = share.GetUInt64("identifier", 0);
    const std::string url = share.GetString("url", ""), text = share.GetString("text", "");
    int32 files = 0;
    share.GetInfo("file", nullptr, &files);
    auto* menu = new CancellableMenu("share", fMenusCancelled);
    auto add = [menu](const std::string& label, const char* action) {
        auto* choice = new BMessage(kShareChosen);
        choice->AddString("action", action);
        menu->AddItem(new BMenuItem(label.c_str(), choice));
    };
    if (!url.empty()) add("Copy link", "link");
    if (!text.empty()) add("Copy text", "text");
    if (!url.empty() || !text.empty()) add("E-mail…", "email");
    if (files) add(files == 1 ? std::string("Save file to Downloads") : "Save " + std::to_string(files) + " Files to Downloads", "files");
    if (!menu->CountItems()) {
        delete menu;
        if (identifier) BWebKitView::AnswerShareRequest(identifier, false);
        return;
    }
    const uint64 serial = ++fShareSerial;
    fShares[serial] = std::move(share);
    // At the pointer: the page's Share button was just clicked, or the menu
    // that asked for it was there.
    BPoint where;
    uint32 buttons = 0;
    fPages->GetMouse(&where, &buttons, false);
    where = fPages->ConvertToScreen(where);
    // Go() waits on a thread of its own, so that a menu dismissed without a
    // choice is told apart from a choice (the page is answered either way).
    std::thread([menu, where, serial, identifier, window = BMessenger(this)] {
        BMenuItem* item = menu->Go(where, false, false, false);
        BMessage chosen(kShareChosen);
        chosen.AddUInt64("serial", serial);
        if (item && item->Message()) chosen.AddString("action", item->Message()->GetString("action", ""));
        delete menu;
        if (window.SendMessage(&chosen) != B_OK && identifier) BWebKitView::AnswerShareRequest(identifier, false);
    }).detach();
}

void BrowserWindow::ShareChosen(const BMessage& message)
{
    auto found = fShares.find(message.GetUInt64("serial", 0));
    if (found == fShares.end()) return;
    const BMessage share = std::move(found->second);
    fShares.erase(found);
    const uint64 identifier = share.GetUInt64("identifier", 0);
    const std::string action = message.GetString("action", "");
    const std::string url = share.GetString("url", ""), text = share.GetString("text", ""), title = share.GetString("title", "");
    bool shared = !action.empty();
    if (action == "link") CopyToClipboard(url);
    else if (action == "text") CopyToClipboard(text);
    else if (action == "email") {
        // A new message with the title as its subject: the system's e-mail
        // application, or the site that handles mailto: links.
        std::string body = text;
        if (!url.empty()) body += (body.empty() ? "" : "\n\n") + url;
        const std::string mailto = "mailto:?subject=" + MailtoEncode(title) + "&body=" + MailtoEncode(body);
        if (auto* tab = FindTabByID(share.GetInt64("tab", 0)); tab && tab->id == fSelected)
            fProtocolHandlers->OpenOwn(mailto, tab->id, tab->url);
        else shared = false;
    } else if (action == "files") shared = SaveSharedFiles(share);
    if (identifier) BWebKitView::AnswerShareRequest(identifier, shared);
}

bool BrowserWindow::SaveSharedFiles(const BMessage& share)
{
    BPath downloads;
    std::string error;
    if (!FindDownloads(*fShared, downloads, error)) { ShowError(error); return false; }
    BMessage file;
    int32 saved = 0;
    for (int32 index = 0; share.FindMessage("file", index, &file) == B_OK; ++index) {
        const void* data = nullptr;
        ssize_t size = 0;
        if (file.FindData("data", B_RAW_TYPE, &data, &size) != B_OK) continue;
        // Never over a file that is there: "name 2.ext".
        const std::filesystem::path name = SharedFileName(file.GetString("name", ""));
        std::filesystem::path path = std::filesystem::path(downloads.Path()) / name;
        for (int copy = 2; std::filesystem::exists(path) && copy < 1000; ++copy)
            path = std::filesystem::path(downloads.Path()) / (name.stem().string() + " " + std::to_string(copy) + name.extension().string());
        BFile output(path.c_str(), B_WRITE_ONLY | B_CREATE_FILE | B_FAIL_IF_EXISTS);
        if (output.InitCheck() != B_OK || (size > 0 && output.Write(data, size) != size)) {
            ShowError("Could not write " + path.string() + ".");
            return saved > 0;
        }
        if (const char* type = file.GetString("type", ""); *type) BNodeInfo(&output).SetType(type);
        else update_mime_info(path.c_str(), false, true, false);
        ++saved;
    }
    fStatus->SetText(saved == 1 ? std::string("Saved the shared file to Downloads").c_str()
        : ("Saved " + std::to_string(saved) + " shared files to Downloads").c_str());
    return saved > 0;
}
#endif

void BrowserWindow::ApplyInterfaceStyle()
{
    if (fMobile) return;
#if SUMMIT_MODERN_WEBKIT
    ChromeLift lift(*this);
#endif
#if SUMMIT_MODERN_WEBKIT
    ExitPageFullScreen();
#endif
    const bool haiku = fInterfaceStyle == "haiku";
    SetInterfaceStyle(haiku);
    // Haiku: tabs on top, as in WebPositive, then a toolbar of real buttons with
    // a left-aligned address field and a Go button; progress in the status bar.
    // Safari: toolbar, bookmarks bar, then tabs; a centered address field.
    fTabRow->RemoveSelf();
#if SUMMIT_MODERN_WEBKIT
    const bool vertical = fVerticalTabs && !fPopup && fWebApp.empty();
    fVerticalTabsItem->SetEnabled(!fPopup && fWebApp.empty());
    fVerticalTabsItem->SetMarked(vertical);
    UpdateTabSidebar();
    // Arranged in the toolbar, then moved again.
    PlaceAddress(false);
    static_cast<BGroupView*>(fTabRow)->GroupLayout()->SetOrientation(vertical ? B_VERTICAL : B_HORIZONTAL);
    if (vertical) {
        fTabSplit->AddChild(fSidebarRight ? fTabSplit->CountChildren() : 0, fTabRow, 0.23f);
        fTabSplit->SetCollapsible(false);
    }
    // Docked tools are beside the page on the side that the tabs leave (#1378).
    if (auto* beside = fSideSplit->GetLayout()) {
        const int32 from = beside->IndexOfView(fSideDock), to = vertical && fSidebarRight ? 0 : 1;
        if (from != to) {
            const float weight = fSideSplit->ItemWeight(from);
            fSideDock->RemoveSelf();
            fSideSplit->AddChild(to, fSideDock, weight);
        }
    }
    if (!vertical)
#endif
        // Placed by its neighbours, not by a fixed index: the hidden mobile bars
        // and Compact Mode's reveal strip sit above the menu bar in the layout.
        fLayout->AddView(fLayout->IndexOfView(haiku ? static_cast<BView*>(fDesktopMenu) : fBookmarksRow) + 1, fTabRow);
#if SUMMIT_MODERN_WEBKIT
    UpdateSplitters();
#endif
    auto* toolbar = fToolbar->GroupLayout();
    // IsHidden(view): the window itself is still hidden while it is built.
    auto show = [](BView* view, bool visible) {
        if (visible && view->IsHidden(view)) view->Show();
        else if (!visible && !view->IsHidden(view)) view->Hide();
    };
    // Order: Back, Forward, Reload (Haiku), Home, glue, Address, Reload (Safari), glue, …
    BView* reload = fReload;
    reload->RemoveSelf();
    toolbar->AddView(haiku ? 2 : 5, reload);
    // Tab goes by the views' own order, in which one that was added later is last.
    std::vector<std::pair<BView*, float>> parts;
    bool ordered = true;
    for (int32 i = 0; i < toolbar->CountItems(); ++i)
        if (auto* view = toolbar->ItemAt(i)->View()) {
            ordered = ordered && fToolbar->ChildAt(parts.size()) == view;
            parts.push_back({view, toolbar->ItemWeight(i)});
        }
    if (!ordered) {
        for (const auto& [view, weight] : parts) view->RemoveSelf();
        for (const auto& [view, weight] : parts) toolbar->AddView(view, weight);
    }
    for (int32 i = 0; i < toolbar->CountItems(); ++i) {
        auto* view = toolbar->ItemAt(i)->View();
        if (view && !std::strcmp(view->Name(), "toolbar-glue")) show(view, !haiku);
    }
    fAddress->SetExplicitMaxSize(BSize(haiku ? B_SIZE_UNLIMITED : Scaled(660), B_SIZE_UNSET));
    fAddress->TextView()->SetAlignment(haiku ? B_ALIGN_LEFT : B_ALIGN_CENTER);
    toolbar->SetInsets(Scaled(haiku ? 5 : 8), Scaled(haiku ? 4 : 7), Scaled(haiku ? 5 : 8), Scaled(haiku ? 4 : 7));
    toolbar->SetSpacing(Scaled(haiku ? 3 : 4));
#if SUMMIT_MODERN_WEBKIT
    PlaceAddress();
#endif
    show(fProgress, !haiku);
    for (BView* view : std::initializer_list<BView*>{fToolbar, fTabStrip, fBookmarksBar, fProgress})
        view->Invalidate();
    for (int32 i = 0; i < fToolbar->CountChildren(); ++i) fToolbar->ChildAt(i)->Invalidate();
    fTabStrip->InvalidateLayout();
    if (!fWebApp.empty()) {
        // A web app's window: its pages, a menu and the status line.
        for (BView* view : std::initializer_list<BView*>{fToolbar, fTabRow, fBookmarksRow, fProgress})
            show(view, false);
    }
}
std::string BrowserWindow::DisplayURL(const std::string& url) const
{
    // A feed's preview shows the feed's address (#335).
    if (auto feed = FeedPreviewTarget(url); !feed.empty()) return DisplayAddress(feed);
    // Without user name and password, bidi or invisible characters (#434).
    return url.rfind("summit:", 0) == 0 ? std::string() : DisplayAddress(url);
}
std::string BrowserWindow::HomeAddress() const
{
    // An extension's chrome_settings_overrides.homepage (#379).
    if (!fPrivate) {
        if (auto page = fShared->GetExtensionOverrides().homepage; !page.empty()) return page;
    }
    const auto home = fShared->Read([](const Profile& profile) { return profile.homeURL; });
    return home.empty() ? "summit:home" : home;
}
#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::ShowSidebar(const std::string& extension, const std::string& url, const std::string& title)
{
    if (fClosingWindow || extension.empty() || url.empty()) return;
    CloseSidebar();
    status_t status = B_ERROR;
    auto* view = fWebKitContext->CreateExtensionView(BRect(0, 0, 179, 199), "sidebar-page", extension.c_str(), BMessenger(this), &status);
    if (view && view->InitCheck() != B_OK) {
        status = view->InitCheck();
        delete std::exchange(view, nullptr);
    }
    if (!view) {
        fStatus->SetText(("Could not open the sidebar: " + std::string(std::strerror(status))).c_str());
        return;
    }
    view->SetExplicitMinSize(BSize(160, 100));
    view->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNLIMITED));
    if (fAids != AccessibilityAids { }) ApplyAccessibilityAids(view, fAids);
    ApplyAutoscroll(view);
    TakeDroppedFiles(view);
    fSidebar->GetLayout()->AddView(view);
    fSidebarView = view;
    fSidebarExtension = extension;
    fRestoreSidebar.clear();
    fSidebarTitle->SetText(title.c_str());
    if (fSidebar->IsHidden(fSidebar)) fSidebar->Show();
    UpdateSplitters();
    view->LoadURL(url.c_str());
    // sidePanel.onOpened (#389).
    auto* tab = ActiveTab();
    fWebKitContext->NotifyExtensionUIEvent(extension.c_str(), "sidePanel.opened", nlohmann::json{{"url", url}}.dump().c_str(),
        tab ? tab->view : nullptr);
    SaveSession();
}

void BrowserWindow::RestoreSidebar()
{
    // The sidebar open when Summit quit, when its extension has loaded.
    if (fRestoreSidebar.empty() || !fSidebarExtension.empty() || fPrivate || fPopup || fClosingWindow) return;
    const auto [url, title] = SidebarPage(fRestoreSidebar);
    if (url.empty()) return;
    BMessage open(kOpenSidebarOnApp);
    open.AddMessenger("window", BMessenger(this));
    open.AddString("identifier", fRestoreSidebar.c_str());
    open.AddString("url", url.c_str());
    open.AddString("title", title.c_str());
    be_app->PostMessage(&open);
}

std::pair<std::string, std::string> BrowserWindow::SidebarPage(const std::string& extension, bool withTab) const
{
    std::pair<std::string, std::string> page;
    for (const auto& sidebar : fShared->ExtensionSidebars())
        if (sidebar.identifier == extension) page = {sidebar.url, sidebar.title};
    if (auto found = fSidebarOverrides.find(extension); found != fSidebarOverrides.end()) {
        if (!found->second.first.empty()) page.first = found->second.first;
        if (!found->second.second.empty()) page.second = found->second.second;
    }
    if (auto found = fSidebarTabPanels.find(extension); withTab && !page.first.empty() && found != fSidebarTabPanels.end())
        page.first = found->second;
    return page;
}

void BrowserWindow::SidebarCommand(const BMessage& message, uint64 identifier)
{
    const std::string method = message.GetString("method", ""), extension = message.GetString("extension_identifier", "");
    const auto arguments = nlohmann::json::parse(message.GetString("arguments", "{}"), nullptr, false);
    if (!arguments.is_object() || extension.empty()) { RespondToCommand(identifier, B_BAD_VALUE); return; }
    auto answer = [&](const nlohmann::json& value) { fWebKitContext->RespondToBrowserCommandWithData(identifier, B_OK, value.dump().c_str()); };
    const bool shown = fSidebarExtension == extension;
    if (fPrivate || fPopup) {
        // No sidebar in private windows and pop-ups.
        if (method == "isOpen") answer(false);
        else RespondToCommand(identifier, B_NOT_ALLOWED, { }, "This window has no sidebar.");
        return;
    }
    auto [url, title] = SidebarPage(extension);
    if (method == "open" || (method == "toggle" && !shown)) {
        if (url.empty()) { RespondToCommand(identifier, B_NOT_ALLOWED, { }, "The extension has no sidebar panel."); return; }
        if (!shown) {
            BMessage open(kOpenSidebarOnApp);
            open.AddMessenger("window", BMessenger(this));
            open.AddString("identifier", extension.c_str());
            open.AddString("url", url.c_str());
            open.AddString("title", title.c_str());
            be_app->PostMessage(&open);
        }
        answer(nullptr);
    } else if (method == "close" || method == "toggle") {
        if (shown) CloseSidebar();
        answer(nullptr);
    } else if (method == "isOpen") answer(shown);
    else if (method == "getLayout") answer(nlohmann::json{{"side", "left"}});
    else if (method == "setIcon") {
        // Firefox's sidebarAction.setIcon: View › Sidebar shows it (#389).
        const void* pixels = nullptr;
        ssize_t length = 0;
        if (message.FindData("icon_bgra", B_RAW_TYPE, &pixels, &length) == B_OK && length == 16 * 16 * 4)
            fSidebarIcons[extension].assign(static_cast<const uint8*>(pixels), static_cast<const uint8*>(pixels) + length);
        else fSidebarIcons.erase(extension);
        answer(nullptr);
    }
    else if (method == "getPanel") {
        // The window's panel, or with a tabId the one that tab shows.
        const bool forTab = arguments.contains("tabId") && !arguments["tabId"].is_null();
        answer(forTab ? url : SidebarPage(extension, false).first);
    }
    else if (method == "getTitle") answer(title);
    else if (method == "setPanel" || method == "setTitle") {
        const char* key = method == "setPanel" ? "panel" : "title";
        const auto value = arguments.contains(key) && arguments[key].is_string() ? arguments[key].get<std::string>() : std::string();
        auto& overrides = fSidebarOverrides[extension];
        if (method == "setPanel" && arguments.contains("tabId") && !arguments["tabId"].is_null()) {
            // A tab's panel (the engine sends it while that tab is shown);
            // none: the window's panel again.
            if (value.empty()) fSidebarTabPanels.erase(extension);
            else fSidebarTabPanels[extension] = value;
        } else (method == "setPanel" ? overrides.first : overrides.second) = value;
        const auto [newURL, newTitle] = SidebarPage(extension);
        if (shown && method == "setPanel" && fSidebarView) fSidebarView->LoadURL(newURL.c_str());
        if (shown && method == "setTitle") fSidebarTitle->SetText(newTitle.c_str());
        answer(nullptr);
    } else RespondToCommand(identifier, B_NOT_SUPPORTED);
}

void BrowserWindow::CloseSidebar()
{
    if (!fSidebarView) return;
    const std::string url = SidebarPage(fSidebarExtension).first;
    fSidebarView->RemoveSelf();
    delete std::exchange(fSidebarView, nullptr);
    // sidePanel.onClosed (#389).
    auto* tab = ActiveTab();
    fWebKitContext->NotifyExtensionUIEvent(fSidebarExtension.c_str(), "sidePanel.closed", nlohmann::json{{"url", url}}.dump().c_str(),
        tab ? tab->view : nullptr);
    fSidebarExtension.clear();
    if (!fClosingWindow) SaveSession();
    if (!fSidebar->IsHidden(fSidebar)) fSidebar->Hide();
    UpdateSplitters();
}

void BrowserWindow::UpdateTabSidebar()
{
    ChromeLift lift(*this);
    const bool vertical = fVerticalTabs && !fPopup && fWebApp.empty();
    const bool compact = vertical && fVerticalTabsCollapsed;
    fCollapseTabsItem->SetEnabled(vertical);
    fSidebarRightItem->SetEnabled(vertical);
    fSidebarRightItem->SetMarked(vertical && fSidebarRight);
    fTabStrip->SetRight(vertical && fSidebarRight);
    fCollapseTabsItem->SetLabel(compact ? "Expand sidebar" : "Collapse sidebar");
    if (!fTabStrip->Resizing()) {
        fTabStrip->SetSidebarWidth(fVerticalTabsWidth);
        fTabStrip->SetVertical(vertical, compact);
    }
    fTabActions->GroupLayout()->SetOrientation(compact ? B_VERTICAL : B_HORIZONTAL);
    const bool changed = vertical != fTabSidebar;
    fTabSidebar = vertical;
    fTabStrip->SetSidebarBookmarks(vertical && fBookmarksBarVisible ? fBookmarksBar->Bookmarks() : nullptr);
    UpdateBookmarksRow();
    PlaceLiveFolders();
    PlaceAddress();
    // The bookmarks toolbar's extension buttons move to the sidebar and back.
    if (changed && fExtensionActionRevision) RefreshExtensionActions();
}
#endif
#if SUMMIT_MODERN_WEBKIT
bool BrowserWindow::AddressInSidebar() const
{
    return fAddressRow && fAddress->Parent() == fAddressRow;
}
void BrowserWindow::PlaceAddress(bool allowed)
{
    if (fMobile || !fAddressRow) return;
    const bool sidebar = allowed && fAddressInSidebar && fTabSidebar && !fVerticalTabsCollapsed && !fFocus && !fSmall;
    if (sidebar == AddressInSidebar()) return;
    ChromeLift lift(*this);
    // What is being typed goes along.
    auto* text = fAddress->TextView();
    const bool focused = text->IsFocus();
    int32 from = 0, to = 0;
    text->GetSelection(&from, &to);
    HideSuggestions();
    auto* toolbar = fToolbar->GroupLayout();
    auto* rows = fAddressRow->GroupLayout();
    const bool haiku = fInterfaceStyle == "haiku";
    BView* firstGlue = nullptr;
    BView* lastGlue = nullptr;
    for (int32 i = 0; i < fToolbar->CountChildren(); ++i)
        if (auto* child = fToolbar->ChildAt(i); child->Name() && !std::strcmp(child->Name(), "toolbar-glue"))
            (firstGlue ? lastGlue : firstGlue) = child;
    // IsHidden(view): the window itself is still hidden while it is built.
    auto show = [](BView* view, bool visible) {
        if (view && visible == view->IsHidden(view)) visible ? view->Show() : view->Hide();
    };
    if (sidebar) {
        // The toolbar that went with the scrolling has nowhere to go here.
        fScrollToolbar.Show();
        fToolbarOrder.clear();
        for (int32 i = 0; i < toolbar->CountItems(); ++i)
            if (auto* view = toolbar->ItemAt(i)->View()) fToolbarOrder.push_back({view, toolbar->ItemWeight(i)});
        fToolbar->RemoveSelf();
        fAddress->RemoveSelf();
        // What a page offers, buttons that come and go, and what names the
        // window have a line under the field, extensions' buttons the next
        // one: the sidebar can be too narrow for all of them side by side.
        auto* extras = fAddressExtras->GroupLayout();
        static_cast<AddressControl*>(fAddress)->LendPageButtons(extras);
        for (int32 i = 0; i < fToolbar->CountChildren();) {
            auto* child = fToolbar->ChildAt(i);
            const bool stays = child == fBack || child == fForward || child == fReload || child == firstGlue || child == lastGlue
                || child == fBookmarkButton || child == fDownloadsButton || child == fHomeButton || child == fTweaksButton;
            if (stays) { ++i; continue; }
            child->RemoveSelf();
            // Before the glue at the end.
            if (child == fExtensionActions) fExtensionRow->GroupLayout()->AddView(0, child, 0);
            else extras->AddView(extras->CountItems() - 1, child, 0);
        }
        // Again in the order they are seen in, which is Tab's.
        for (const auto& part : fToolbarOrder) {
            if (part.view->Parent() != fToolbar) continue;
            part.view->RemoveSelf();
            toolbar->AddView(part.view, part.weight);
        }
        fAddressExtras->RemoveSelf();
        fExtensionRow->RemoveSelf();
        for (BView* line : std::initializer_list<BView*>{fToolbar, fAddress, fAddressExtras, fExtensionRow}) rows->AddView(line, 0);
        // The View menu has these two.
        show(fHomeButton, false);
        show(fTweaksButton, false);
        show(firstGlue, false);
        show(lastGlue, true);
        toolbar->SetInsets(0, 0, 0, Scaled(4));
        fAddress->SetExplicitMinSize(BSize(Scaled(80), Scaled(30)));
        fAddress->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
        fAddress->TextView()->SetAlignment(B_ALIGN_LEFT);
    } else {
        fToolbar->RemoveSelf();
        fAddress->RemoveSelf();
        for (const auto& part : fToolbarOrder) part.view->RemoveSelf();
        for (const auto& part : fToolbarOrder) toolbar->AddView(part.view, part.weight);
        fToolbarOrder.clear();
        static_cast<AddressControl*>(fAddress)->TakePageButtons();
        // Above the bookmarks bar, in both looks.
        fLayout->AddView(fLayout->IndexOfView(fBookmarksRow), fToolbar);
        show(fHomeButton, true);
        show(fTweaksButton, true);
        show(firstGlue, !haiku);
        show(lastGlue, !haiku);
        toolbar->SetInsets(Scaled(haiku ? 5 : 8), Scaled(haiku ? 4 : 7), Scaled(haiku ? 5 : 8), Scaled(haiku ? 4 : 7));
        fAddress->SetExplicitMinSize(BSize(fPopup ? 120 : 240, Scaled(30)));
        fAddress->SetExplicitMaxSize(BSize(haiku ? B_SIZE_UNLIMITED : Scaled(660), B_SIZE_UNSET));
        fAddress->TextView()->SetAlignment(haiku ? B_ALIGN_LEFT : B_ALIGN_CENTER);
    }
    show(fAddressRow, sidebar);
    // Its edge stops where the buttons need the room.
    fTabStrip->SetMinimumWidth(sidebar ? fAddressRow->MinSize().Width() + 1 : 0);
    ApplyExtensionColors();
    if (focused) {
        fAddress->MakeFocus();
        text->Select(from, to);
    }
}
#endif
void BrowserWindow::UpdateBookmarksRow()
{
#if SUMMIT_MODERN_WEBKIT
    ChromeLift lift(*this);
#endif
    // In the tab sidebar the bookmarks bar's bookmarks are the sidebar's.
    const bool shown = fBookmarksBarVisible && !fMobile && fWebApp.empty() && !fPopup && !fTabSidebar;
    if (shown && fBookmarksRow->IsHidden(fBookmarksRow)) fBookmarksRow->Show();
    else if (!shown && !fBookmarksRow->IsHidden(fBookmarksRow)) fBookmarksRow->Hide();
#if SUMMIT_MODERN_WEBKIT
    fTabStrip->SetSidebarBookmarks(fTabSidebar && fBookmarksBarVisible ? fBookmarksBar->Bookmarks() : nullptr);
#endif
}
#if SUMMIT_MODERN_WEBKIT
// BSplitLayout lays out the splitter beside a hidden item too, drawn and
// draggable, so each split holds one pane that can be hidden and has no
// splitter while that pane is hidden.
void BrowserWindow::UpdateSplitters()
{
    if (!fContentSplit || !fSideSplit || !fPageSplit) return;
    // The tab sidebar has an edge of its own to drag (TabStripView).
    fTabSplit->SetSplitterSize(0);
    fContentSplit->SetSplitterSize(fSidebar->IsHidden(fSidebar) ? 0 : fSplitterSize);
    fSideSplit->SetSplitterSize(fSideDock->IsHidden(fSideDock) ? 0 : fSplitterSize);
    fPageSplit->SetSplitterSize(fDock->IsHidden(fDock) ? 0 : fSplitterSize);
}
#endif

std::string BrowserWindow::NewTabAddress() const
{
    // Private windows open the private browsing page; extensions do not run there.
#if SUMMIT_MODERN_WEBKIT
    if (fTor) return "summit:tor";
#endif
    if (fPrivate) return "summit:home";
    auto page = fShared->NewTabOverride();
    return page.empty() ? HomeAddress() : page;
}
// What a search from the selected tab goes to.
std::string BrowserWindow::SearchEngineName()
{
    return fTor ? "DuckDuckGo" : CurrentSearchEngine(Unrecorded(ActiveTab())).name;
}
void BrowserWindow::ShowSearchEngine()
{
    // Asked with every change of the tab (RefreshChrome): seldom another one.
    if (auto name = SearchEngineName(); name != fSearchEngineShown) {
        fSearchEngineShown = std::move(name);
        fAddress->SetToolTip(("Search with " + fSearchEngineShown + " or enter a website address").c_str());
    }
}
void BrowserWindow::ApplySiteZoom(Tab& tab)
{
    const auto key = WindowZoomKey(tab.url);
    // Pages without a site (about:blank) keep the zoom they have, and so
    // do tabs whose zoom an extension made the tab's own (setZoomSettings).
    if (key.empty() || key == tab.zoomKey || tab.zoomPerTab || tab.zoomDisabled) return;
    tab.zoomKey = key;
    const double zoom = fShared->SiteZoom(key, fPrivate);
    if (std::fabs(zoom - tab.pageZoom) >= 0.001) {
        tab.view->SetZoomFactor(zoom);
        tab.pageZoom = zoom;
    }
    if (tab.id == fSelected) ShowZoom();
}
void BrowserWindow::ChangeZoom(int direction)
{
    auto* tab = ActiveTab();
    if (!tab || tab->zoomDisabled) return;
#if SUMMIT_MODERN_WEBKIT
    // Text only: the engine's text zoom of the tab, not remembered for the
    // site. Actual Size resets both.
    if (direction && fShared->Read([](const Profile& profile) { return profile.zoomTextOnly; })) {
        if (direction > 0) tab->view->IncreaseZoomFactor(true);
        else tab->view->DecreaseZoomFactor(true);
        return;
    }
    if (!direction) tab->view->ResetZoomFactor();
#endif
    SetTabZoom(*tab, direction ? NextZoomLevel(tab->pageZoom, direction) : 1.0);
}
void BrowserWindow::SetTabZoom(Tab& tab, double zoom)
{
    if (tab.zoomDisabled) zoom = 1.0;
    if (std::fabs(zoom - tab.pageZoom) >= 0.001) {
        if (tab.id == fSelected) HideSearchButton();
        tab.view->SetZoomFactor(zoom);
        tab.pageZoom = zoom;
    }
    // The tab's own zoom (an extension's setZoomSettings): not the site's.
    if (tab.zoomPerTab || tab.zoomDisabled) {
        if (&tab == ActiveTab()) ShowZoom();
        return;
    }
    // Remembered for the site; its other tabs follow (ProfileChanged).
    tab.zoomKey = WindowZoomKey(tab.url);
    fShared->SetSiteZoom(tab.zoomKey, zoom, Unrecorded(tab), BMessenger(this));
    if (&tab == ActiveTab()) ShowZoom();
}
void BrowserWindow::ShowZoom()
{
    auto* tab = ActiveTab();
    const bool show = tab && !IsDefaultZoom(tab->pageZoom);
    if (show) fZoomButton->SetZoom(tab->pageZoom);
    if (show && fZoomButton->IsHidden(fZoomButton)) fZoomButton->Show();
    else if (!show && !fZoomButton->IsHidden(fZoomButton)) fZoomButton->Hide();
}
int64 BrowserWindow::BookmarkQueryForURL(const BString& url, unsigned* section) const
{
    if (section) *section = 0;
#if SUMMIT_MODERN_WEBKIT
    std::string prefix = "summit-page:///";
#else
    auto prefix = FileURL(fShared->PagesDirectory().string()) + "/";
#endif
    const std::string value = url.String();
    if (value.rfind(prefix, 0) != 0 && prefix.rfind("file:///", 0) == 0) prefix = "file:" + prefix.substr(7);
    if (value.rfind(prefix, 0) != 0) return 0;
    const auto location = ParseBookmarkQueryPageName(std::string_view(value).substr(prefix.size()));
    if (!location) return 0;
    if (section) *section = location->section;
    return location->id;
}
void BrowserWindow::UpdateBookmarkQueryLocation(Tab& tab, const BString& url)
{
    unsigned section = 0;
    const auto id = BookmarkQueryForURL(url, &section);
    // The revision belongs to the displayed query, not to every internal page
    // in this tab's back/forward history. Revalidate a newly selected view once
    // it loads, even when another view was refreshed at the current revision.
    if (tab.bookmarkQuery != id || tab.bookmarkQuerySection != section) tab.pageRevision = 0;
    tab.bookmarkQuery = id;
    tab.bookmarkQuerySection = section;
}
std::filesystem::path BrowserWindow::InternalPagePath(const std::string& url, int64 bookmarkQuery, unsigned section) const
{
    return fShared->PagesDirectory() / (url == kHistoryPage ? "history.html"
        : url == kReadingListPage ? "reading-list.html"
        : url == kPrivacyReportPage ? "privacy-report.html"
        : url == kFeedsPage ? "feeds.html"
        : url == kArchivePage ? "archive.html"
        : bookmarkQuery ? BookmarkQueryPageName(bookmarkQuery, section) : "bookmarks.html");
}
std::string BrowserWindow::InternalPageLocation(const std::string& url, int64 bookmarkQuery, unsigned section) const
{
#if SUMMIT_MODERN_WEBKIT
    return "summit-page:///" + InternalPagePath(url, bookmarkQuery, section).filename().string();
#else
    return FileURL(InternalPagePath(url, bookmarkQuery, section).string());
#endif
}
#if SUMMIT_MODERN_WEBKIT
// A built-in page, from memory (#438): only the window's own tabs, main
// frames, GET.
void BrowserWindow::InternalPageResource(const BMessage& message)
{
    const auto identifier = message.GetUInt64("identifier", 0);
    BMessenger view;
    const std::string url = message.GetString("url", "");
    const std::string name = url.rfind("summit-page:///", 0) == 0 ? url.substr(15, url.find_first_of("?#", 15) - 15) : std::string();
    const auto found = fInternalPageHTML.find(name);
    const bool history = url == InternalPageLocation(kHistoryPage);
    if (message.FindMessenger("view", &view) != B_OK || !FindTab(view) || !message.GetBool("main_frame", false)
        || std::strcmp(message.GetString("method", ""), "GET") || (!history && found == fInternalPageHTML.end())) {
        BWebKitView::FailURLSchemeRequest(identifier, "This page is no longer available.");
        return;
    }
    BMessage headers;
    for (auto [name, value] : { std::pair { "Cache-Control", "no-store" }, { "Content-Security-Policy", "frame-ancestors 'none'" },
            { "Referrer-Policy", "no-referrer" }, { "X-Content-Type-Options", "nosniff" } }) {
        headers.AddString("name", name);
        headers.AddString("value", value);
    }
    // Recreate History for every main-frame request, including reload and
    // back/forward. No copy survives in the window when the tab closes.
    std::string generated;
    if (history) {
        const auto page = fShared->ReadHistories([](const auto& sources) { return SelectHistoryOf(sources); });
        generated = RenderHistoryDocument(page, std::time(nullptr),
            [this](const std::string& url) { return fFavicons->DataURL(url); });
    }
    const auto& html = history ? generated : found->second;
    BWebKitView::RespondToURLSchemeRequest(identifier, 200, "text/html; charset=utf-8", &headers, html.data(), html.size());
}
#endif
bool BrowserWindow::WriteInternalPage(const std::string& url, int64 bookmarkQuery, unsigned section)
{
    const auto icons = [this](const std::string& page) { return fFavicons->DataURL(page); };
    std::string html;
    if (url == kHistoryPage) {
#if SUMMIT_MODERN_WEBKIT
        std::error_code ignored;
        std::filesystem::remove(InternalPagePath(url), ignored);
        return true; // InternalPageResource renders the selected visits.
#else
        const auto page = fShared->ReadHistories([](const auto& sources) { return SelectHistoryOf(sources); });
        html = RenderHistoryDocument(page, std::time(nullptr), icons);
#endif
    } else if (url == kPrivacyReportPage) {
        html = PrivacyReportPageHTML();
#if SUMMIT_MODERN_WEBKIT
    } else if (url == kReadingListPage) {
        html = ReadingListPageHTML();
    } else if (url == kFeedsPage) {
        html = FeedsPageHTML();
    } else if (url == kArchivePage) {
        html = ArchivePageHTML();
#endif
    } else {
        const auto snapshot = fShared->Read([](const Profile& profile) { return std::pair{profile.bookmarks, profile.history}; });
        html = bookmarkQuery ? RenderBookmarkQueryPage(snapshot.first, snapshot.second, bookmarkQuery, icons, BookmarkPageSecret(), section)
            : RenderBookmarksPage(snapshot.first, icons, BookmarkPageSecret());
    }
    const auto path = InternalPagePath(url, bookmarkQuery, section);
    std::error_code error;
#if SUMMIT_MODERN_WEBKIT
    // In memory only; a copy an older Summit wrote goes.
    std::filesystem::remove(path, error);
    fInternalPageHTML[path.filename().string()] = std::move(html);
    return true;
#endif
    std::filesystem::create_directories(path.parent_path(), error);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file << html;
        if (!file.flush()) error = std::make_error_code(std::errc::io_error);
    }
    if (error || std::rename(temporary.c_str(), path.c_str()) != 0) {
        std::remove(temporary.c_str());
        fStatus->SetText(url == kHistoryPage ? "Could not write the History page."
            : url == kReadingListPage ? "Could not write the reading list page."
            : url == kPrivacyReportPage ? "Could not write the privacy report."
            : url == kFeedsPage ? "Could not write the Feeds page." : "Could not write the Bookmarks page.");
        return false;
    }
    return true;
}
std::string BrowserWindow::LoadableURL(const std::string& url)
{
#if SUMMIT_MODERN_WEBKIT
    // A Tor window's pages wait for tor on its page (#330); its own home is that page.
    if (fTor && (url == "summit:tor" || url == "summit:home")) return TorPageURL();
    if (fTor && !TorReady() && (url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0)) return TorPageURL(url);
#endif
    if (url == "summit:home" && fPrivate) {
        // Written each time, for the search engine chosen now.
        const auto path = fShared->PagesDirectory() / "private.html";
        const auto engine = CurrentSearchEngine(true);
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        const auto temporary = path.string() + ".tmp";
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file << RenderPrivateStartPage(engine.name, engine.urlTemplate);
            if (!file.flush()) error = std::make_error_code(std::errc::io_error);
        }
        if (!error && std::rename(temporary.c_str(), path.c_str()) == 0) return FileURL(path.string());
        std::remove(temporary.c_str());
    }
    // With the privacy statistics' card (#342), written for each load.
    if (url == "summit:home") return StartPageURL();
    if (url == "summit:privacy-test") return PrivacyTestURL();
    // An offline copy a session saved before the copies moved (#709).
    if (const auto old = FileURL((fShared->Path().parent_path() / "ReadingList").string()) + "/"; url.rfind(old, 0) == 0)
        return FileURL(fShared->ReadingListDirectory().string()) + url.substr(old.size() - 1);
#if SUMMIT_MODERN_WEBKIT
    if (const auto feed = FeedPreviewTarget(url); !feed.empty()) return FeedPreviewFile(feed);
#endif
    if (url == kHistoryPage || url == kBookmarksPage || url == kReadingListPage || url == kPrivacyReportPage || url == kFeedsPage
        || url == kArchivePage) {
        WriteInternalPage(url);
        return InternalPageLocation(url);
    }
    return url;
}
void BrowserWindow::ShowInternalPage(const std::string& url)
{
    // One History tab and one Bookmarks tab: show the open one, brought up to date.
    for (auto& tab : fTabs) {
        if (tab.url != url) continue;
        // The privacy statistics change without the profile changing (#342).
        if (url == kPrivacyReportPage) tab.pageRevision = 0;
        if (tab.id == fSelected) RefreshInternalPage(tab);
        else SelectTab(tab.id);
        return;
    }
    CreateTab(url);
}
void BrowserWindow::ShowBookmarkQuery(int64 id, unsigned section)
{
    ShowInternalPage(kBookmarksPage);
    if (auto* tab = ActiveTab(); tab && tab->url == kBookmarksPage) {
        tab->bookmarkQuery = id;
        tab->bookmarkQuerySection = section;
        RefreshInternalPage(*tab, true, true);
    }
}
void BrowserWindow::RefreshInternalPage(Tab& tab, bool force, bool navigate)
{
    if (tab.url != kHistoryPage && tab.url != kBookmarksPage && tab.url != kReadingListPage && tab.url != kPrivacyReportPage
        && tab.url != kFeedsPage && tab.url != kArchivePage) return;
    if (!force && tab.pageRevision == fPagesRevision) return;
#if SUMMIT_MODERN_WEBKIT
    if (!PrepareTabNavigation(tab)) return;
#endif
    if (!WriteInternalPage(tab.url, tab.bookmarkQuery, tab.bookmarkQuerySection)) return;
    tab.pageRevision = fPagesRevision;
    if (navigate) tab.view->LoadURL(InternalPageLocation(tab.url, tab.bookmarkQuery, tab.bookmarkQuerySection).c_str());
    else tab.view->Reload();
}
void BrowserWindow::PagesChanged()
{
    ++fPagesRevision;
}
void BrowserWindow::BookmarksChanged()
{
    PagesChanged();
    RefreshBookmarks();
    RefreshChrome();
    SaveSession();
    if (auto* tab = ActiveTab(); tab && tab->url == kBookmarksPage) RefreshInternalPage(*tab);
}
void BrowserWindow::RefreshBookmarks()
{
    auto bar = std::make_shared<BookmarkButton>(fShared->Read([](const Profile& profile) {
        return BookmarkButtons(profile.bookmarks, profile.history, profile.bookmarks.Bar());
    }));
    // Icons for the bar's own buttons; its folders' menus show none.
    for (auto& button : bar->children)
        if (!button.folder && !button.separator) button.icon = fFavicons->Icon(button.url);
    fBookmarksBar->SetBookmarks(std::move(bar));
#if SUMMIT_MODERN_WEBKIT
    fTabStrip->SetSidebarBookmarks(fTabSidebar && fBookmarksBarVisible ? fBookmarksBar->Bookmarks() : nullptr);
#endif
}
void BrowserWindow::SetBookmarksBarVisible(bool visible)
{
    // Shown or hidden in every window; ProfileChanged applies it.
    fShared->Change([visible](Profile& profile) -> uint32 {
        if (profile.showBookmarksBar == visible) return 0;
        profile.showBookmarksBar = visible;
        return SharedProfile::kSettingsChanged;
    }, BMessenger(this));
}
std::string BrowserWindow::DynamicMenusKey()
{
    const auto* tab = ActiveTab();
    std::string key = std::to_string(fShared->Revision()) + '|' + std::to_string(fFavicons->Changes()) + '|'
        + std::to_string(fBackForwardReplies) + '|' + std::to_string(fTabs.size()) + '|';
    if (tab) key += std::to_string(tab->id) + '|' + tab->url + '|' + tab->backForwardKey + '|';
#if SUMMIT_MODERN_WEBKIT
    for (const auto& container : summit::Containers::Shared().List())
        key += std::to_string(container.id) + container.name + ';';
    key += SyncTabsKey();
#endif
    std::lock_guard lock(sWindowListLock);
    for (const auto& window : sWindowList) key += '|' + std::to_string(window.key) + window.title;
    return key;
}

void BrowserWindow::MenusBeginning()
{
    BrowserWindowBase::MenusBeginning();
    // Haiku calls this before every Command-key shortcut (Copy, Paste, New
    // Tab…), not only when a menu opens; the history, bookmarks, Back and
    // Forward, reading list, container and window menus are built again
    // (with copies of the bookmarks, history and icons) only when what they
    // show may have changed (#217).
    // SUMMIT_MENU_CACHE=0 builds them every time, as before.
    static const bool caching = [] {
        const char* value = getenv("SUMMIT_MENU_CACHE");
        return !value || strcmp(value, "0");
    }();
    auto key = caching ? DynamicMenusKey() : std::string();
    if (!caching || key != fDynamicMenusKey) {
        RebuildDynamicMenus();
        fDynamicMenusKey = std::move(key);
    }
#if SUMMIT_MODERN_WEBKIT
    for (const uint32 what : { kUndoTabChange, kRedoTabChange })
        if (auto* item = fWindowMenu->FindItem(what)) {
            const std::string change = what == kUndoTabChange ? fTabChanges.UndoName() : fTabChanges.RedoName();
            const std::string label = SentenceCase((what == kUndoTabChange ? "Undo " : "Redo ") + (change.empty() ? "tab change" : change));
            if (label != item->Label()) item->SetLabel(label.c_str());
            item->SetEnabled(!change.empty());
        }
    RefreshPageToolItems();
    if (auto* stop = KeyMenuBar() ? KeyMenuBar()->FindItem(kStopLoading) : nullptr) {
        const auto* tab = ActiveTab();
        stop->SetEnabled(tab && tab->loading);
    }
    if (fSpellingItem) fSpellingItem->SetMarked(fShared->Read([](const Profile& profile) { return profile.spellChecking; }));
    if (fZoomTextOnlyItem) fZoomTextOnlyItem->SetMarked(fShared->Read([](const Profile& profile) { return profile.zoomTextOnly; }));
#endif
}
void BrowserWindow::RebuildDynamicMenus()
{
#if SUMMIT_MODERN_WEBKIT
    FillDeviceTabsMenu(fDeviceTabsMenu);
    FillSendPageMenu();
    if (fContainerMenu) {
        while (fContainerMenu->CountItems() > 0) delete fContainerMenu->RemoveItem(int32(0));
        std::unique_ptr<BMenu> fresh(ContainerMenu("New container tab", kNewTab));
        while (fresh->CountItems() > 0) fContainerMenu->AddItem(fresh->RemoveItem(int32(0)));
        // Preferences › Containers (#635).
        fContainerMenu->AddSeparatorItem();
        auto* manage = new BMessage(kShowPreferences);
        manage->AddString("tab", "containers");
        auto* manageItem = new BMenuItem("Manage containers…", manage);
        manageItem->SetTarget(this);
        fContainerMenu->AddItem(manageItem);
        fContainerMenu->SetEnabled(true);
    }
#endif
    auto* tab = ActiveTab();
    const bool bookmarkable = tab && Bookmarkable(tab->url);
    std::vector<PageRecord> history;
    bool bookmarked = false;
    // Both folders, for submenus that are filled when they open.
    auto roots = std::make_shared<BookmarkButton>();
    // The pages open in this tab: they are those of its container (#1318).
    const uint32 container = HistoryContainer();
    fShared->ReadFor(container, [&](const Profile& profile, const Profile& records) {
        history.assign(records.history.begin(), records.history.begin() + std::min<size_t>(records.history.size(), 15));
        roots->children = {BookmarkButtons(profile.bookmarks, profile.history, profile.bookmarks.Bar()),
            BookmarkButtons(profile.bookmarks, profile.history, profile.bookmarks.Other())};
        bookmarked = tab && profile.bookmarks.Contains(tab->url);
        return 0;
    });
    if (auto* item = fBookmarksMenu->FindItem(kBookmark)) item->SetEnabled(bookmarkable);
    if (auto* item = fBookmarksMenu->FindItem(kAddToBookmarksBar)) item->SetEnabled(bookmarkable);
    fRemoveBookmarkItem->SetEnabled(bookmarkable && bookmarked);
    fEditBookmarkItem->SetEnabled(bookmarkable && bookmarked);
#if SUMMIT_MODERN_WEBKIT
    RefreshReadingListMenu();
    RefreshRecentlyCleanedMenu();
#endif
    auto clear = [](BMenu* menu, int32 fixed) {
        while (menu->CountItems() > fixed) delete menu->RemoveItem(fixed);
    };
    auto add = [this](BMenu* menu, const PageRecord& page) {
        auto* open = new BMessage(kOpenBookmark);
        open->AddString("url", page.url.c_str());
        auto* item = NewPageMenuItem(MenuLabel(page).c_str(), open, fFavicons->Icon(page.url));
        item->SetTarget(this);
        menu->AddItem(item);
    };
    // The bookmarks' icons for the folders' menus (filled when they open,
    // from this copy), as many as the menus show.
    size_t icons = 0;
    std::function<void(BookmarkButton&)> addIcons = [&](BookmarkButton& button) {
        for (auto& child : button.children) {
            if (icons >= 600) return;
            if (child.separator) continue;
            if (child.folder) addIcons(child);
            else {
                child.icon = fFavicons->Icon(child.url);
                if (child.icon) ++icons;
            }
        }
    };
    addIcons(*roots);
#if SUMMIT_MODERN_WEBKIT
    for (auto* list : {fBackMenu, fForwardMenu}) {
        if (!list) continue;
        clear(list, 0);
        if (tab) AddBackForwardItems(list, *tab, list == fForwardMenu);
        list->SetEnabled(list->CountItems() > 0);
    }
#endif
    // Recently visited pages, then every bookmark, as in Safari's menus.
    clear(fHistoryMenu, fHistoryMenuFixed);
    if (!history.empty()) fHistoryMenu->AddSeparatorItem();
#if SUMMIT_MODERN_WEBKIT
    if (const auto info = Containers::Shared().Find(container); info && !history.empty() && fShared->HasOwnHistory(container)) {
        auto* heading = new BMenuItem(("Visited in “" + info->name + "”").c_str(), nullptr);
        heading->SetEnabled(false);
        fHistoryMenu->AddItem(heading);
    }
#endif
    for (const auto& page : history) add(fHistoryMenu, page);
    if (auto* item = fHistoryMenu->FindItem(kClearHistory))
        item->SetEnabled(fShared->ReadHistories([](const auto& sources) {
            return std::any_of(sources.begin(), sources.end(), [](const auto& source) { return !source.history->empty(); });
        }));
    clear(fBookmarksMenu, fBookmarksMenuFixed);
    // The bar's as a submenu, then Other Bookmarks' own, as in Firefox.
    fBookmarksMenu->AddSeparatorItem();
    const std::shared_ptr<const BookmarkButton> snapshot = roots;
    const BMessenger target(this);
    fBookmarksMenu->AddItem(NewBookmarkFolderItem(snapshot, snapshot->children[0], target));
    size_t shown = 0;
    for (const auto& child : snapshot->children[1].children) {
        if (shown++ == 60) {
            auto* more = new BMenuItem("More bookmarks…", new BMessage(kShowBookmarks));
            more->SetTarget(this);
            fBookmarksMenu->AddItem(more);
            break;
        }
        if (child.separator) fBookmarksMenu->AddSeparatorItem();
        else if (child.folder) fBookmarksMenu->AddItem(NewBookmarkFolderItem(snapshot, child, target));
        else add(fBookmarksMenu, {child.url, child.title});
    }
    if (auto* item = fWindowMenu->FindItem(kMoveTabToNewWindow)) item->SetEnabled(fTabs.size() > 1);
#if SUMMIT_MODERN_WEBKIT
    if (fMoveTabMenu) {
        const auto others = PeerWindows();
        clear(fMoveTabMenu, 0);
        FillMoveTabMenu(fMoveTabMenu, 0, others);
        const auto* selected = ActiveTab();
        fMoveTabMenu->Superitem()->SetEnabled(!others.empty() && selected && !selected->offTheRecord);
        if (auto* item = fWindowMenu->FindItem(kMergeWindows)) item->SetEnabled(!others.empty());
    }
#endif
    // Every browser window, the current one marked, as in other Haiku applications.
    clear(fWindowMenu, fWindowMenuFixed);
    std::vector<WindowEntry> windows;
    {
        std::lock_guard lock(sWindowListLock);
        windows = sWindowList;
    }
    std::sort(windows.begin(), windows.end(), [](const WindowEntry& a, const WindowEntry& b) { return a.key < b.key; });
    fWindowMenu->AddSeparatorItem();
    for (const auto& window : windows) {
        auto* activate = new BMessage(kActivateWindow);
        auto* item = new BMenuItem(MenuLabel({"", window.title}).c_str(), activate);
        item->SetTarget(window.window);
        item->SetMarked(window.key == fKey);
        fWindowMenu->AddItem(item);
    }
}
void BrowserWindow::ShowBookmarkMenu()
{
    auto* tab = ActiveTab();
    if (!tab || !Bookmarkable(tab->url)) return;
    struct Bookmarked { bool found = false, onBar = false; std::string folder; };
    const auto bookmark = fShared->Read([&](const Profile& profile) {
        Bookmarked state;
        if (const auto* node = profile.bookmarks.FindURL(tab->url)) {
            state.found = true;
            state.onBar = profile.bookmarks.OnBar(tab->url);
            state.folder = profile.bookmarks.FolderPath(node->id);
        }
        return state;
    });
    if (IsClosing()) return;
    auto* menu = new CancellableMenu("bookmark-page", fMenusCancelled);
    if (!bookmark.found) {
        menu->AddItem(new BMenuItem("Add to bookmarks bar", new BMessage(kAddToBookmarksBar)));
        menu->AddItem(new BMenuItem("Add to bookmarks", new BMessage(kBookmark)));
        menu->AddItem(new BMenuItem("Add to folder…", new BMessage(kAddBookmarkToFolder)));
    } else {
        // Where it is, then what can be done with it.
        auto* where = new BMenuItem(MenuLabel({"", "In " + bookmark.folder}).c_str(), nullptr);
        where->SetEnabled(false);
        menu->AddItem(where);
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Edit bookmark…", new BMessage(kEditBookmark)));
        menu->AddItem(bookmark.onBar ? new BMenuItem("Remove from bookmarks bar", new BMessage(kRemoveFromBookmarksBar))
            : new BMenuItem("Add to bookmarks bar", new BMessage(kAddToBookmarksBar)));
        menu->AddItem(new BMenuItem("Remove bookmark", new BMessage(kRemoveBookmark)));
    }
    menu->AddSeparatorItem();
    menu->AddItem(new BMenuItem("Show all bookmarks", new BMessage(kShowBookmarks)));
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    const BRect frame = fBookmarkButton->ConvertToScreen(fBookmarkButton->Bounds());
    menu->Go(BPoint(frame.left, frame.bottom + 1), true, false, frame, true);
}
void BrowserWindow::OpenBookmarkEditor(int64 id)
{
    BookmarkEditor::Fields fields;
    const bool found = fShared->Read([&](const Profile& profile) {
        const auto* node = profile.bookmarks.Find(id);
        const auto* parent = profile.bookmarks.Parent(id);
        if (!node || !parent || node->separator) return false;
        fields.mode = node->folder ? BookmarkEditor::kEditFolderMode : BookmarkEditor::kEditBookmarkMode;
        fields.id = id;
        fields.title = node->title;
        fields.url = node->url;
        fields.metadata = node->metadata;
        fields.folder = parent->id;
        // A folder cannot go inside itself.
        fields.folders = profile.bookmarks.Folders(node->folder ? id : 0);
        return true;
    });
    if (!found) {
        fStatus->SetText("This page is not bookmarked.");
        return;
    }
    (new BookmarkEditor(fields, BMessenger(this), Frame()))->Show();
}
void BrowserWindow::OpenNewBookmarkEditor(int64 folder, bool newFolder)
{
    BookmarkEditor::Fields fields;
    fields.mode = newFolder ? BookmarkEditor::kNewFolderMode : BookmarkEditor::kNewBookmarkMode;
    fields.folder = folder;
    if (newFolder) fields.title = "New folder";
    else {
        auto* tab = ActiveTab();
        if (!tab || !Bookmarkable(tab->url)) return;
        fields.title = tab->title;
        fields.url = tab->url;
    }
    fields.folders = fShared->Read([](const Profile& profile) { return profile.bookmarks.Folders(); });
    (new BookmarkEditor(fields, BMessenger(this), Frame()))->Show();
}
void BrowserWindow::BookmarkEdited(const BMessage& message)
{
    const int32 mode = message.GetInt32("mode", BookmarkEditor::kEditBookmarkMode);
    const int64 id = message.GetInt64("id", 0);
    const int64 folder = message.GetInt64("folder", kOtherBookmarksFolder);
    const std::string title = message.GetString("title", "");
    const std::string url = BookmarkAddress(message.GetString("url", ""));
    BookmarkMetadata metadata;
    metadata.description = message.GetString("description", "");
    const char* tag = nullptr;
    for (int32 i = 0; message.FindString("tag", i, &tag) == B_OK; ++i) metadata.tags.emplace_back(tag);
    const bool hasMetadata = message.HasString("description");
    const bool hasKeywords = message.HasString("keywords");
    if (hasKeywords) metadata.keywords = EditBookmarkKeywords({}, message.GetString("keywords", ""));
    const char* status = nullptr;
    fShared->Change([&](Profile& profile) -> uint32 {
        auto& bookmarks = profile.bookmarks;
        const int64 now = std::time(nullptr);
        if (mode == BookmarkEditor::kNewFolderMode) {
            const auto added = bookmarks.AddFolder(folder, title, kBookmarkEnd, now);
            if (!added) { status = "The folder could not be made there."; return 0; }
            if (hasMetadata) bookmarks.SetMetadata(added, metadata);
            status = "Folder added";
            return SharedProfile::kBookmarksChanged;
        }
        int64 target = id;
        if (mode == BookmarkEditor::kNewBookmarkMode) {
            // A page bookmarked already keeps one bookmark, changed as asked.
            const auto* existing = bookmarks.FindURL(url);
            if (!existing) {
                const auto added = bookmarks.Add({url, title}, folder, kBookmarkEnd, now);
                if (!added) { status = "You have reached the bookmark limit."; return 0; }
                if (hasMetadata) bookmarks.SetMetadata(added, metadata);
                status = "Bookmark saved";
                return SharedProfile::kBookmarksChanged;
            }
            target = existing->id;
        }
        const auto* node = bookmarks.Find(target);
        if (!node) return 0;
        metadata.keywords = hasKeywords ? EditBookmarkKeywords(node->metadata.keywords, message.GetString("keywords", ""))
            : node->metadata.keywords;
        bool changed = bookmarks.Edit(target, title, url);
        if (hasMetadata) changed = bookmarks.SetMetadata(target, metadata) || changed;
        if (const auto* parent = bookmarks.Parent(target); parent && parent->id != folder)
            changed = bookmarks.Move(target, folder, kBookmarkEnd) || changed;
        if (changed) status = "Bookmark saved";
        return changed ? SharedProfile::kBookmarksChanged : 0;
    }, BMessenger(this));
    if (status) fStatus->SetText(status);
}
void BrowserWindow::DeleteBookmark(int64 id, bool confirm)
{
    struct Node { bool found = false, folder = false; size_t bookmarks = 0; std::string title; bool separator = false; };
    const auto node = fShared->Read([&](const Profile& profile) {
        Node node;
        if (const auto* found = profile.bookmarks.Find(id); found && profile.bookmarks.Parent(id))
            node = {true, found->folder, found->folder ? CountBookmarks(*found) : !found->separator, found->title, found->separator};
        return node;
    });
    if (!node.found) return;
    if (confirm && node.folder && node.bookmarks) {
        const std::string question = "Delete the folder “" + node.title + "” and the "
            + (node.bookmarks == 1 ? std::string("bookmark") : std::to_string(node.bookmarks) + " bookmarks") + " in it?";
        auto* alert = LossAlert("Delete folder", question.c_str(), "Delete");
        auto* reply = new BMessage(kDeleteBookmarkReply);
        reply->AddInt64("id", id);
        alert->Go(new BInvoker(reply, this));
        return;
    }
    fShared->Change([&](Profile& profile) -> uint32 {
        return profile.bookmarks.Remove(id) ? SharedProfile::kBookmarksChanged : 0;
    }, BMessenger(this));
    fStatus->SetText(node.folder ? "Folder deleted" : node.separator ? "Separator deleted" : "Bookmark deleted");
}
bool BrowserWindow::BookmarkPageRequest(Tab& tab, const std::string& source, const std::string& url)
{
    const std::string scheme = std::string(kBookmarksPageScheme) + ":";
    if (url.size() < scheme.size() || strncasecmp(url.c_str(), scheme.c_str(), scheme.size()) != 0) return false;
    // Only the Bookmarks page's own links, which carry this run's secret;
    // anything else asking for summit-bookmarks: is ignored.
    const auto link = ParseBookmarkPageLink(url);
    if (!link || link->token != BookmarkPageSecret() || tab.url != kBookmarksPage
        || StoredURL(BString(source.c_str())) != kBookmarksPage)
        return true;
    const std::string& action = link->action;
    if (action == "import") ShowBookmarkImportWindow(fShared, Frame());
    else if (action == "export") ExportBookmarks();
    else if (action == "edit") OpenBookmarkEditor(link->id);
    else if (action == "query") {
        tab.bookmarkQuery = link->id; tab.bookmarkQuerySection = link->section;
        RefreshInternalPage(tab, true, true);
    }
    else if (action == "delete") DeleteBookmark(link->id, true);
    else if (action == "move") {
        fShared->Change([&](Profile& profile) -> uint32 {
            return profile.bookmarks.Move(link->id, link->folder, link->index) ? SharedProfile::kBookmarksChanged : 0;
        }, BMessenger(this));
    } else if (action == "new-folder") {
        const int64 parent = link->folder ? link->folder : kOtherBookmarksFolder;
        if (!link->hasTitle) OpenNewBookmarkEditor(parent, true);
        else {
            const std::string title = Trim(link->title).empty() ? "New folder" : Trim(link->title);
            fShared->Change([&](Profile& profile) -> uint32 {
                return profile.bookmarks.AddFolder(parent, title, kBookmarkEnd, std::time(nullptr)) ? SharedProfile::kBookmarksChanged : 0;
            }, BMessenger(this));
        }
    } else if (action == "save") {
        // The page's own editor: name, address and folder.
        const std::string title = Trim(link->title);
        const std::string address = BookmarkAddress(link->url);
        const char* status = nullptr;
        bool changed = false;
        fShared->Change([&](Profile& profile) -> uint32 {
            auto& bookmarks = profile.bookmarks;
            const auto* node = bookmarks.Find(link->id);
            if (!node || !bookmarks.Parent(link->id)) return 0;
            if (!node->folder && !IsBookmarkableURL(address)) {
                status = "Not saved: bookmarks keep web addresses (https://…), files (file://…), bookmarklets (javascript:…) and smart folders (place:…).";
                return 0;
            }
            changed = bookmarks.Edit(link->id, title.empty() ? (node->folder ? "Untitled folder" : address) : title, address);
            if (link->hasDescription || link->hasTags || link->hasKeywords) {
                auto metadata = node->metadata;
                if (link->hasDescription) metadata.description = link->description;
                if (link->hasTags) metadata.tags = ParseBookmarkTags(link->tags);
                if (link->hasKeywords) metadata.keywords = EditBookmarkKeywords(metadata.keywords, link->keywords);
                changed = bookmarks.SetMetadata(link->id, std::move(metadata)) || changed;
            }
            if (link->folder && bookmarks.Parent(link->id)->id != link->folder)
                changed = bookmarks.Move(link->id, link->folder, kBookmarkEnd) || changed;
            if (changed) status = "Bookmark saved";
            return changed ? SharedProfile::kBookmarksChanged : 0;
        }, BMessenger(this));
        if (status) fStatus->SetText(status);
        // A change brings the page up to date; with nothing to change it is
        // written again all the same, which closes its editor. An address
        // that cannot be kept leaves the editor open, as typed.
        if (!changed && !status) RefreshInternalPage(tab, true);
    }
    return true;
}
void BrowserWindow::ExportBookmarks()
{
    if (!fExportPanel) {
        BMessenger target(this);
        fExportPanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, new BMessage(kExportBookmarksChosen));
        fExportPanel->Window()->SetTitle("Summit: Export bookmarks");
        BPath home;
        // The name before the folder: the panel looks at it then to enable Save.
        fExportPanel->SetSaveText("bookmarks.html");
        if (find_directory(B_USER_DIRECTORY, &home) == B_OK) fExportPanel->SetPanelDirectory(home.Path());
    }
    fExportPanel->SetSaveText("bookmarks.html");
    fExportPanel->Show();
}
void BrowserWindow::ExportBookmarksTo(const BMessage& message)
{
    entry_ref directory;
    const char* name = nullptr;
    if (message.FindRef("directory", &directory) != B_OK || message.FindString("name", &name) != B_OK || !name) return;
    BPath path(&directory);
    if (path.InitCheck() != B_OK || path.Append(name) != B_OK) return;
    auto [html, count] = BookmarksFile(*fShared);
    fStatus->SetText((std::string("Exporting the bookmarks to ") + name + "…").c_str());
    WorkOnFile(BMessenger(this), [html = std::move(html), count, path = std::string(path.Path()), name = std::string(name)] {
        const auto error = WriteBookmarksFile(path, html);
        BMessage done(kFileWorkDone);
        if (!error.empty()) done.AddString("error", ("Could not export the bookmarks: " + error).c_str());
        else done.AddString("text", ("Exported " + std::to_string(count) + (count == 1 ? " bookmark to " : " bookmarks to ") + name).c_str());
        return done;
    });
}
void BrowserWindow::IconLoaded(const BMessage& message)
{
    BMessenger sender;
    const char* url = nullptr;
    const void* data = nullptr;
    ssize_t size = 0;
    if (message.FindString("url", &url) != B_OK || !url
        || message.FindData("data", B_RAW_TYPE, &data, &size) != B_OK || size <= 0) return;
    std::string page = url;
    bool persist = !fPrivate;
#if SUMMIT_MODERN_WEBKIT
    if (message.FindMessenger("view", &sender) == B_OK)
        if (auto* tab = FindTab(sender)) {
            if (page.empty()) page = tab->url;
            // An off-the-record visit's icon is not written to disk (#345).
            persist = !Unrecorded(*tab) && !tab->byForgetting.Quiet();
        }
#endif
    if (!fFavicons->Store(page, data, static_cast<size_t>(size), persist)) return;
    fWindowIconStale = true;
    if (!persist) {
        // Kept in this window only.
        RefreshChrome();
        RefreshBookmarks();
        return;
    }
    // Every window redraws; the others read the new icon from disk.
    fShared->IconChanged(page, BMessenger(this));
}
#if SUMMIT_MODERN_WEBKIT
void BrowserWindow::FullScreenRequested(const BMessage& message)
{
    BMessenger messenger;
    if (message.FindMessenger("view", &messenger) != B_OK) return;
    auto* tab = FindTab(messenger);
    if (!tab) return;
    const bool enter = message.GetBool("fullscreen", false);
    const bool accepted = SetPageFullScreen(tab->id, enter);
    auto request = message.GetUInt64("request", 0);
    if (!request) return;
    if (enter || !accepted) {
        tab->view->CompleteFullScreenRequest(request, accepted);
        return;
    }
    // Leaving full screen, the page must have its restored viewport before exitFullscreen()
    // resolves (#275: a WebDriver click computed in the full-screen viewport missed). The view
    // hears of its new size from B_VIEW_RESIZED messages that the resize and the layout post
    // to this window: lay out now, and answer behind those messages.
    Layout(false);
    BMessage answer('fsra');
    answer.AddMessenger("view", messenger);
    answer.AddUInt64("request", request);
    PostMessage(&answer);
}

bool BrowserWindow::SetPageFullScreen(int64 tab, bool enter, bool byExtension)
{
    // Compact and Focus Mode's hiding waits (#630).
    ChromeLift lift(*this);
    if (enter) {
        if (tab != fSelected || fClosingWindow) return false;
        // A click on an inactive window reaches its page before the window
        // hears that it is active: a request that comes with the click is
        // the user's, and the window comes to the front for it.
        if (!IsActive()) {
            if (!byExtension && system_time() - fLastMouseDown > 1000000) return false;
            Activate();
        }
        if (fFullScreenTab) return fFullScreenTab == tab;
        // The display the window is on, whatever the desktop's zoom setting
        // says about spanning displays: a full-screen page, like airTime's
        // full-screen video, fills one monitor.
        BRect screen;
        if (!BPrivate::get_display_frame
            || BPrivate::get_display_frame(Frame(), false, screen) != B_OK
            || !screen.IsValid())
            screen = BScreen(this).Frame();
        if (!screen.IsValid()) return false;
        fBeforeFullScreen = Frame();
        fBeforeFullScreenLook = Look();
        fBeforeFullScreenFlags = Flags();
        fFullScreenTab = tab;
        fSuggestions->Hide();
        for (int32 i = 0; i < fLayout->CountItems(); ++i) {
            auto* view = fLayout->ItemAt(i)->View();
            if (view && view != fPages && view != fFullScreenNotice && view != fTabSplit && !view->IsHidden(view)) {
                fFullScreenHidden.push_back(view);
                view->Hide();
            }
        }
        if (fTabRow->Parent() == fTabSplit && !fTabRow->IsHidden(fTabRow)) {
            fFullScreenHidden.push_back(fTabRow);
            fTabRow->Hide();
            UpdateSplitters();
        }
        // The page alone: the sidebar beside it goes too.
        if (fSidebar && !fSidebar->IsHidden(fSidebar)) {
            fFullScreenHidden.push_back(fSidebar);
            fSidebar->Hide();
            UpdateSplitters();
        }
        SetLook(B_NO_BORDER_WINDOW_LOOK);
        SetWindowFlags(this, Flags() | B_NOT_MOVABLE | B_NOT_RESIZABLE);
        MoveTo(screen.LeftTop());
        ResizeTo(screen.Width(), screen.Height());
        // Name the page's site in native chrome briefly so a page cannot enter
        // fullscreen without identifying itself and explaining how to leave:
        // its origin, which a long address cannot push out of sight (#439).
        auto* active = ActiveTab();
        fFullScreenKeySeen = false;
        ShowFullScreenNotice(" is now full screen. Press Esc to exit.");
        if (active) FocusShown(*active);
        // The page alone: the tiles beside it go (#336).
        ApplyTiling();
    } else if (fFullScreenTab == tab) {
        fFullScreenTab = 0;
        fFullScreenNoticeTimer.reset();
        if (!fFullScreenNotice->IsHidden(fFullScreenNotice)) fFullScreenNotice->Hide();
        SetWindowFlags(this, fBeforeFullScreenFlags);
        SetLook(fBeforeFullScreenLook);
        for (auto* view : fFullScreenHidden) view->Show();
        fFullScreenHidden.clear();
        ApplyTiling();
        UpdateSplitters();
        MoveTo(fBeforeFullScreen.LeftTop());
        ResizeTo(fBeforeFullScreen.Width(), fBeforeFullScreen.Height());
    }
    return true;
}

void BrowserWindow::ExitPageFullScreen()
{
    if (!fFullScreenTab) return;
    for (auto& tab : fTabs) {
        if (tab.id != fFullScreenTab) continue;
        tab.view->ExitFullScreen();
        SetPageFullScreen(tab.id, false);
        break;
    }
}
#endif

void BrowserWindow::SaveSession()
{
#if SUMMIT_MODERN_WEBKIT
    if (fClosingWindow || fShareRetired || (fShareJoined && !fSaveShared)) return;
#endif
    // Private windows are not reopened, nor are web apps' (their launchers
    // do), nor extensions' popup windows (a wallet's confirmation), nor small
    // windows (#716).
    if (fPrivate || !fWebApp.empty() || fExtensionPopup || fSmall) return;
    WindowSession session;
    // Behind a locked space's cover: the one that it opens with.
    const int64 selected = SelectedTabID() ? SelectedTabID() : fCoveredTab;
    for (size_t i = 0; i < fTabs.size(); ++i) {
        // An onion address a normal window refused (#331) is not written
        // into the session: its tab reopens on the home page.
        // Nor is an off-the-record visit's site (#345).
        if (tor::IsOnionURL(fTabs[i].url) || Unrecorded(fTabs[i])) session.tabs.push_back({"summit:home", "New tab"});
        else if (LeavesNoRecord(fTabs[i]) && Unanswered(fTabs[i])) {
            // A pin has the address that it was pinned with.
            if (fTabs[i].pinned && !fTabs[i].pinTarget.empty()) session.tabs.push_back({fTabs[i].pinTarget, fTabs[i].pinTitle});
            else session.tabs.push_back({"summit:home", "New tab"});
        }
        else {
            // No title: its site has not answered, and sync keeps it from the
            // other devices (SharedProfile::StartSync).
            const auto page = ListedPage(fTabs[i]);
            session.tabs.push_back(page ? *page : PageRecord { fTabs[i].url, "" });
#if SUMMIT_MODERN_WEBKIT
            if (page) session.tabs.back().sessionState = fTabs[i].sessionState;
            session.tabs.back().tabName = fTabs[i].name;
            session.tabs.back().tabIcon = fTabs[i].icon;
            session.tabs.back().byForgetting = fTabs[i].byForgetting.Quiet();
#endif
        }
        if (fTabs[i].id == selected) session.selected = i;
#if SUMMIT_MODERN_WEBKIT
        if (fTabs[i].pinned && session.pinned == i) {
            ++session.pinned;
            session.pinTargets.push_back(Unrecorded(fTabs[i]) || tor::IsOnionURL(fTabs[i].pinTarget) ? "" : fTabs[i].pinTarget);
            session.pinTitles.push_back(Unrecorded(fTabs[i]) ? "" : fTabs[i].pinTitle);
            session.pinIDs.push_back(Unrecorded(fTabs[i]) ? "" : fTabs[i].pinID);
        }
        session.lastUsed.push_back(fTabs[i].lastUsed);
        session.containers.push_back(fTabs[i].container);
        uint32 group = 0;
        for (size_t g = 0; g < fTabGroups.size(); ++g) if (fTabGroups[g].id == fTabs[i].group) group = uint32(g) + 1;
        session.tabGroups.push_back(group);
        if (fTabs[i].hidden) session.hiddenTabs.push_back(uint32(i));
        session.tabSpaces.push_back(fTabs[i].space);
        session.tabValues.push_back(Unrecorded(fTabs[i]) ? decltype(fTabs[i].sessionValues) { } : fTabs[i].sessionValues);
#endif
    }
#if SUMMIT_MODERN_WEBKIT
    while (!session.tabValues.empty() && session.tabValues.back().empty()) session.tabValues.pop_back();
    while (!session.tabSpaces.empty() && session.tabSpaces.back().empty()) session.tabSpaces.pop_back();
    session.space = fSpace;
    for (const auto& folder : fClosedPins) if (fPins.contains(folder) || !PinsOn()) session.closedPins.push_back(folder);
    session.compact = fCompact;
    session.focus = fFocus;
    session.windowValues = fWindowSessionValues;
#endif
#if SUMMIT_MODERN_WEBKIT
    for (const auto& group : fTabGroups) {
        uint32 parent = 0;
        for (size_t g = 0; g < fTabGroups.size(); ++g) if (group.parent && fTabGroups[g].id == group.parent) parent = uint32(g) + 1;
        session.groups.push_back({group.title, group.color, group.collapsed, parent});
    }
    SavePinFolders(session);
    if (session.groups.empty()) session.tabGroups.clear();
    session.tilings = SessionTilings();
    // An open sidebar opens again with the window (#389).
    session.sidebar = fSidebarExtension.empty() ? fRestoreSidebar : fSidebarExtension;
#endif
#if SUMMIT_MODERN_WEBKIT
    BRect frame = fMobile ? fDesktopFrame : fFullScreenTab ? fBeforeFullScreen : Frame();
    session.maximized = FillsScreen(frame);
    if (session.maximized) frame = fNormalFrame;
#else
    const BRect frame = fMobile ? fDesktopFrame : Frame();
#endif
    session.frame[0] = frame.left; session.frame[1] = frame.top;
    session.frame[2] = frame.right; session.frame[3] = frame.bottom;
    // A changed session is written at once (on the profile's thread); what
    // else changed (visits, zoom) waits a few seconds for more, as it did
    // for the session check every 5 s.
    if (fShared->SetWindowSession(fKey, session)) fShared->SaveSoon();
    else fShared->SaveLater();
}
void BrowserWindow::ShowError(const std::string& error)
{
    (new BAlert("Summit", error.c_str(), "OK", nullptr, nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT))->Go(nullptr);
}
bool BrowserWindow::QuitRequested()
{
#if SUMMIT_MODERN_WEBKIT
    // The application decides: closing the last window quits Summit. It then
    // closes this window and drains queued WebKit destruction.
    BMessage request(kCloseWindowRequest);
    request.AddMessenger("window", BMessenger(this));
    // What to ask about first (#729); an extension's close asks nothing.
    if (!fCloseWindowCommand && !fExtensionPopup) request.AddInt32("tabs", int32(fTabs.size()));
    be_app->PostMessage(&request);
    return false;
#else
    if (!fDownloads.empty()) {
        auto* prompt = new BAlert("Downloads", "Downloads are still in progress. Quit and cancel them?", "Keep browsing", "Quit");
        prompt->SetShortcut(0, B_ESCAPE);
        if (prompt->Go() == 0) return false;
        for (auto* download : fDownloads) download->Cancel();
    }
    SaveSession();
    fSaveTimer.reset();
    SetCurrentWebView(nullptr);
    for (auto& tab : fTabs) { tab.view->RemoveSelf(); tab.view->Shutdown(); }
    fTabs.clear();
    be_app->PostMessage(B_QUIT_REQUESTED);
    return true;
#endif
}
// The window icon protocol of air/OS's Deskbar: the Deskbar asks each window
// for its "Icon" property and watches it for kWindowIconChanged notices, which
// carry the new icon the same way ("result", an archived BBitmap; none when
// the window has no icon of its own).
static const char* const kWindowIconProperty = "Icon";
static constexpr uint32 kWindowIconChanged = 'wicn';

BHandler* BrowserWindow::ResolveSpecifier(BMessage* message, int32 index, BMessage* specifier, int32 what,
    const char* property)
{
    if (what == B_DIRECT_SPECIFIER && property && !std::strcmp(property, kWindowIconProperty))
        return this;
    return BrowserWindowBase::ResolveSpecifier(message, index, specifier, what, property);
}

status_t BrowserWindow::GetSupportedSuites(BMessage* data)
{
    static property_info properties[] = {
        { const_cast<char*>(kWindowIconProperty), { B_GET_PROPERTY, 0 }, { B_DIRECT_SPECIFIER, 0 },
            const_cast<char*>("The site icon of the page shown, as an archived BBitmap."), 0, { }, { }, { } },
        { }
    };
    data->AddString("suites", "suite/vnd.Kunanyi-Summit-browser-window");
    BPropertyInfo info(properties);
    data->AddFlat("messages", &info);
    return BrowserWindowBase::GetSupportedSuites(data);
}

void BrowserWindow::AddWindowIcon(BMessage& message)
{
    auto* tab = ActiveTab();
    auto icon = tab ? fFavicons->Icon(tab->url) : nullptr;
    BMessage archive;
    if (icon && icon->Archive(&archive) == B_OK)
        message.AddMessage("result", &archive);
}

void BrowserWindow::NoteWindowIcon()
{
    auto* tab = ActiveTab();
    auto icon = tab ? fFavicons->Icon(tab->url) : nullptr;
    if (icon == fNotedWindowIcon && !fWindowIconStale)
        return;
    fNotedWindowIcon = icon;
    fWindowIconStale = false;
    BMessage notice;
    AddWindowIcon(notice);
    SendNotices(kWindowIconChanged, &notice);
}

void BrowserWindow::MessageReceived(BMessage* message)
{
#if SUMMIT_MODERN_WEBKIT
    // Fraudulent and malicious website warnings (#150).
    if (SafeBrowsingMessage(*message)) return;
    // Off-the-record visits (#345).
    if (OffTheRecordMessage(*message)) return;
    if (ResponsiveMessage(*message)) return;
    // The shield button, its panel and the page's protections (#319).
    if (ShieldMessage(*message) || SiteStoppingMessage(*message)) return;
    // Website colours, Page Tweaks and media cards (#643, #637, #646).
    if (LookMessage(*message)) return;
#endif
#if SUMMIT_MODERN_WEBKIT
    // What needs the tab of a pin that has none yet (#1030).
    switch (message->what) {
        case kTabMenu: case kPinTab: case kRenameTab: case kChangeTabIcon: case kToggleTabMute: case kTabDragHover: case kTabDragOut:
        case kDetachTab: case kPinFolderAction:
            if (const int64 id = message->GetInt64("id", 0)) UsePin(id);
    }
#endif
    if (MobileMessage(*message)) return;
#if SUMMIT_MODERN_WEBKIT
    // Browser profiles (#157).
    if (ProfileMessage(*message)) return;
#endif
    auto* tab = ActiveTab();
#if SUMMIT_MODERN_WEBKIT
    if (tab && message->GetBool("new_tab", false) && (message->what == kBack || message->what == kForward || message->what == kReloadOrStop)) {
        OpenBeside(*tab, message->what, message->GetBool("front", false));
        return;
    }
#endif
    switch (message->what) {
        case B_GET_PROPERTY: {
            int32 index;
            BMessage specifier;
            int32 form;
            const char* property = nullptr;
            if (message->GetCurrentSpecifier(&index, &specifier, &form, &property) == B_OK && property
                && !std::strcmp(property, kWindowIconProperty)) {
                BMessage reply(B_REPLY);
                AddWindowIcon(reply);
                reply.AddInt32("error", B_OK);
                message->SendReply(&reply);
                return;
            }
            BrowserWindowBase::MessageReceived(message);
            return;
        }
#if SUMMIT_MODERN_WEBKIT
        case B_WEBKIT_EXTENSION_ACTIONS_CHANGED: RefreshExtensionActions(); break;
        case B_WEBKIT_BROWSER_COMMAND: case B_WEBKIT_BROWSER_COMMAND_CANCELLED: BrowserCommand(*message); break;
        case B_WEBKIT_WEBSITE_DATA_SIZES: case B_WEBKIT_WEBSITE_DATA_REMOVED: BrowsingDataReply(*message); break;
        case B_WEBKIT_EXTENSION_ACTIONS: ExtensionActionsReceived(*message); break;
        case kActivateExtensionAction: ActivateExtensionAction(*message); break;
        case kPreloadExtensionAction: PreloadExtensionAction(*message); break;
        case kShowExtensionActions: ShowExtensionActions(); break;
        case kExtensionActionMenu: {
            // The extension's own items first (#374).
            const char* identity = message->GetString("extension_identifier", "");
            auto* tab = ActiveTab();
            RequestExtensionMenu(*message, identity, "action", tab ? tab->view : nullptr, message->GetBool("page_action", false));
            break;
        }
        case B_WEBKIT_EXTENSION_MENU: ExtensionMenuReceived(*message); break;
        case BookmarksBar::kBookmarkBarMenu: {
            // A separator or smart folder of the tab sidebar: the bar's own menu.
            if (!message->GetInt64("bookmark", 0)) {
                fBookmarksBar->ShowContextMenu(message->GetInt32("index", -1), message->GetPoint("where", BPoint()));
                break;
            }
            // The extensions' "bookmark" items for the bookmark (#374).
            auto* tab = ActiveTab();
            const std::string bookmark = std::to_string(message->GetInt64("bookmark", 0));
            RequestExtensionMenu(*message, nullptr, "bookmark", tab ? tab->view : nullptr, false, bookmark.c_str());
            break;
        }
        case kExtensionThemeChanged:
            fExtensionColors = *message;
            if (fTabStrip) fTabStrip->SetThemeFrame(message->GetString("frame_package", nullptr), message->GetString("frame_resource", nullptr));
            ApplyExtensionColors();
            break;
        case B_COLORS_UPDATED:
            // Dark Pages follow the system's appearance (#739).
            RefreshDarkPages();
            if (!fExtensionColors.IsEmpty()) ApplyExtensionColors();
            // theme.onUpdated (#392): the colours windows draw with changed.
            if (fExtensionsEnabled) {
                fWebKitContext->NotifyExtensionUIEvent(nullptr, "theme.changed", ExtensionThemeColorsJSON().c_str());
                RefreshExtensionActions();
            }
            BrowserWindowBase::MessageReceived(message);
            break;
        case kExtensionBrowserMenuItem:
            // The menu's own window saw the click: its modifiers, a primary button.
            fWebKitContext->PerformExtensionMenuItem(message->GetUInt64("token", 0), static_cast<uint32>(modifiers()), 0);
            break;
        case kExtensionBrowserMenuClosed:
            // Only the latest menu's closing: a menu replaced by a newer one
            // closes after the newer one was shown (onHidden once each).
            if (message->GetUInt64("request", 0) == fExtensionMenuRequest) fWebKitContext->ExtensionMenuClosed();
            break;
        case kOpenExtensionOptions: OpenExtensionOptions(message->GetString("extension_identifier", "")); break;
        case kOmniboxUpdate: OmniboxUpdate(*message); break;
        case kExtensionDebuggerNotice: ExtensionDebuggerNotice(*message); break;
        case kStopExtensionDebugger: StopExtensionDebugger(message->GetInt64("tab", 0)); break;
        case B_WEBKIT_EXTENSION_ACTION_ACTIVATED:
            if (message->GetUInt64("identifier", 0) == fExtensionActionInvocation) {
                fExtensionActionResultIdentifier = fExtensionActionInvocation;
                fExtensionActionResultError = message->GetInt32("error", B_ERROR);
                if (fExtensionActionResultError != B_OK) {
                    fStatus->SetText("The extension action changed before it could open. Please try again.");
                    RefreshExtensionActions();
                }
            }
            break;
        case kRequestWindowClose:
            fQuittingApp = message->GetBool("quitting", false);
            BeginWindowClose();
            break;
#if SUMMIT_MODERN_WEBKIT
        case B_CANCEL:
            // A file panel closed: tabs.saveAsPDF() was canceled unless a
            // file was chosen.
            if (fPDFCommand && !fPDFCommandChosen) {
                fWebKitContext->RespondToBrowserCommandWithData(std::exchange(fPDFCommand, 0), B_OK, "{\"status\":\"canceled\"}");
            }
            break;
#endif
        case kActivateWindow:
            if (IsMinimized()) Minimize(false);
            Activate(true);
            break;
        case B_WEBKIT_CLOSE_PROMPT: WebKitClosePrompt(*message); break;
        case B_WEBKIT_CLOSE_COMMITTED: WebKitCloseCommitted(*message); break;
        case B_WEBKIT_CLOSE_REQUESTED: case B_WEBKIT_CLOSE_CANCELLED:
            WebKitCloseResult(*message); break;
        case B_WEBKIT_EXTERNAL_NAVIGATION_REQUESTED: {
            // An extension page sent its tab to a web page (for example a sign-in page).
            BMessenger view;
            const char* url = nullptr;
            if (message->FindMessenger("view", &view) != B_OK || message->FindString("url", &url) != B_OK) break;
            if (auto* tab = FindTab(view); tab && !tab->closeRequested && !tab->closeQueued)
                ReplaceTabView(*tab, url);
            break;
        }
#endif
        case kNavigate: {
            const char* url = nullptr;
            const bool typed = message->FindString("url", &url) != B_OK;
#if SUMMIT_MODERN_WEBKIT
            // Command+Enter opens it in a new tab, Control+Enter puts www. and
            // .com around a word (#824); an extension's keyword has the keys.
            const auto keys = typed && fOmniboxExtension.empty() ? static_cast<uint32>(message->GetInt32("modifiers", 0)) : 0;
            const auto entered = [&] {
                if (!typed || !(keys & B_CONTROL_KEY) || fSiteSearch.Active()
                    || (fSuggestions->IsShowing() && fSuggestions->Selected() >= 0)) return std::string();
                // Not what was filled in after the typed letters.
                const std::string text = fAddress->Text();
                return WordAddress(!fAutofill.Empty() && text == fAutofill.text ? fAddressTyped : text);
            }();
            fEntryInNewTab = keys & B_COMMAND_KEY;
#else
            const std::string entered;
#endif
            if (typed && entered.empty() && fSuggestions->IsShowing()) {
                const auto index = fSuggestions->Selected();
                if (index >= 0 && fSuggestions->Rows()[index].fill == fAddress->Text() && ChooseAddressAction(index)) break;
                // The first row is what Enter does: the calculator's result,
                // or a command chosen for this text before (#631).
                if (const auto& rows = fSuggestions->Rows(); index < 0 && !rows.empty() && rows.front().fill == fAddress->Text()
                    && (rows.front().kind == SuggestionRow::Kind::Calculator || rows.front().kind == SuggestionRow::Kind::Command
                        || rows.front().preferred)
                    && ChooseAddressAction(0))
                    break;
            }
            std::string target = !entered.empty() ? entered : typed ? AddressTarget() : std::string(url);
#if SUMMIT_MODERN_WEBKIT
            // A site is searched (#721), unless one of its pages is chosen.
            const bool siteSearch = typed && fSiteSearch.Active();
            if (siteSearch && target == fAddress->Text()) target = fSiteSearch.URL(target);
            // An address typed or completed, not a row of the list (#722).
            const int32 chosenRow = typed && fSuggestions->IsShowing() ? fSuggestions->Selected() : -1;
            fNavigatingTyped = typed && !siteSearch && entered.empty()
                && (chosenRow < 0 || fSuggestions->Rows()[chosenRow].kind == SuggestionRow::Kind::Visit);
#endif
            NavigationTrace("window handles the address: %s", target.c_str());
#if SUMMIT_MODERN_WEBKIT
            // Enter in an extension's keyword mode: onInputEntered (#391).
            if (typed && EnterOmnibox(-1, static_cast<uint32>(message->GetInt32("modifiers", 0)))) break;
#endif
            HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
            if (std::exchange(fEntryInNewTab, false)) MakeTabForEntry(target);
#endif
            if (auto* active = ActiveTab()) active->nextTransition = 2;
#if SUMMIT_MODERN_WEBKIT
            Navigate(target, siteSearch);
            fNavigatingTyped = false;
#else
            Navigate(target);
#endif
            // As in other browsers, the page takes the focus once an address
            // is entered, so the field follows the page again.
            if (typed && fAddress->TextView()->IsFocus())
                if (auto* tab = ActiveTab()) FocusShown(*tab);
            break;
        }
        case kPasteAndGo: {
            if (!be_clipboard->Lock()) break;
            const auto* clip = be_clipboard->Data();
            const void* bytes = nullptr;
            ssize_t size = 0;
            std::string text;
            if (clip && clip->FindData("text/plain", B_MIME_TYPE, &bytes, &size) == B_OK && size > 0 && size <= 65536)
                text = Trim(std::string_view(static_cast<const char*>(bytes), size));
            be_clipboard->Unlock();
            if (text.empty() || text.find_first_of("\r\n") != std::string::npos || text.find('\0') != std::string::npos) break;
            HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
            EndOmnibox(true);
#endif
            fAutofill = {};
            fAddressTyped = fAddressShown = text;
            fAddress->MakeFocus();
            fAddress->SetText(text.c_str());
            fAddress->TextView()->Select(text.size(), text.size());
            if (auto url = WebActionURL(text); !url.empty()) {
                Navigate(url, true);
                if (auto* tab = ActiveTab()) FocusShown(*tab);
            }
            break;
        }
        case kAddressModified: AddressModified(); break;
        case kAddressUndo: case kAddressRedo: StepAddress(message->what == kAddressRedo); break;
#if SUMMIT_MODERN_WEBKIT
        case kLeaveSiteSearch: LeaveSiteSearch(true); break;
        case kSyncTabsCommand: SyncTabsCommand(*message); break;
        case kNewLiveFolder: case kLiveFolderCommand: LiveFolderCommand(*message); break;
        case kAddSearchEngine:
            // Sent back once the page's description was read.
            if (message->GetBool("read", false)) fStatus->SetText("Ready");
            else AddSearchEngine();
            break;
#endif
        case kTypeInAddress: {
            BMessage reply(B_REPLY);
            const char* enabled = std::getenv("SUMMIT_ENABLE_INPUT_SYNTHESIS");
            if (!enabled || std::strcmp(enabled, "1") != 0) {
                reply.AddString("error", "input synthesis is disabled");
            } else {
                auto* textView = fAddress->TextView();
                if (!textView->IsFocus()) fAddress->MakeFocus();
                if (message->GetBool("select_all", false)) textView->SelectAll();
                // Real key-down messages to the field, as the keyboard sends
                // them: the field's filters and BTextView handle them.
                auto press = [&](const std::string& bytes) {
                    BMessage key(B_KEY_DOWN);
                    key.AddInt64("when", system_time());
                    key.AddInt32("modifiers", 0);
                    key.AddString("bytes", bytes.c_str());
                    key.AddInt8("byte", bytes[0]);
                    key.AddInt32("raw_char", static_cast<uint8>(bytes[0]));
                    PostMessage(&key, textView);
                };
                const std::string text = message->GetString("text", "");
                for (size_t i = 0; i < text.size();) {
                    size_t length = 1;
                    const auto lead = static_cast<unsigned char>(text[i]);
                    if (lead >= 0xf0) length = 4; else if (lead >= 0xe0) length = 3; else if (lead >= 0xc0) length = 2;
                    press(text.substr(i, length));
                    i += length;
                }
                const std::string key = message->GetString("key", "");
                if (key == "down") press(std::string(1, B_DOWN_ARROW));
                else if (key == "up") press(std::string(1, B_UP_ARROW));
                else if (key == "enter") press(std::string(1, B_ENTER));
                else if (key == "escape") press(std::string(1, B_ESCAPE));
                else if (key == "backspace") press(std::string(1, B_BACKSPACE));
                reply.AddBool("queued", true);
            }
            message->SendReply(&reply);
            break;
        }
        case kAddressFocusCheck:
            if (!fAddress->TextView()->IsFocus()) {
                HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
                EndOmnibox(true);
                if (fSiteSearch.Active()) {
                    LeaveSiteSearch();
                    if (auto* tab = ActiveTab()) fAddress->SetText(DisplayURL(tab->ShownURL()).c_str());
                }
#endif
            }
            if (fMobile) RefreshMobileEditing();
            break;
        case kSuggestionMenu: {
            const std::string url = message->GetString("url", ""), site = SuggestionSite(url);
            BPoint where;
            if (site.empty() || message->FindPoint("where", &where) != B_OK) break;
            auto item = [&](const std::string& label, bool never) {
                auto* remove = new BMessage(kRemoveSuggestion);
                remove->AddString("url", url.c_str());
                remove->AddBool("never", never);
                return new BMenuItem(label.c_str(), remove);
            };
            auto* menu = new BPopUpMenu("suggestion", false, false);
            if (message->GetBool("removable", false)) {
                auto* remove = item("Remove from history", false);
                remove->SetShortcut(B_DELETE, B_SHIFT_KEY | B_NO_COMMAND_KEY);
                menu->AddItem(remove);
            }
            menu->AddItem(item("Never suggest " + site, true));
            menu->SetTargetForItems(this);
            menu->SetAsyncAutoDestruct(true);
            menu->Go(where, true, false, true);
            break;
        }
        case kRemoveSuggestion: RemoveSuggestion(message->GetString("url", ""), message->GetBool("never", false)); break;
        case kSuggestionChosen: {
            const char* url = nullptr;
            if (message->FindString("url", &url) != B_OK || !fSuggestions->IsShowing()) break;
            const int32 index = message->GetInt32("index", -1);
            if (index < 0 || size_t(index) >= fSuggestions->Rows().size()) break;
            const auto& row = fSuggestions->Rows()[index];
#if SUMMIT_MODERN_WEBKIT
            // A Command-click opens it in a new tab, as Command+Enter does.
            fEntryInNewTab = fOmniboxExtension.empty() && (modifiers() & B_COMMAND_KEY);
#endif
            if (row.tabID != message->GetInt64("tabID", 0) || row.engineID != message->GetString("engineID", "")
                || row.command != message->GetString("command", "")
                || row.fill != message->GetString("fill", "") || ChooseAddressAction(index)) break;
#if SUMMIT_MODERN_WEBKIT
            if (EnterOmnibox(message->GetInt32("index", -1), static_cast<uint32>(modifiers()))) break;
#endif
            const std::string target = url;
#if SUMMIT_MODERN_WEBKIT
            const bool siteSearch = fSiteSearch.Active();
            fNavigatingTyped = !siteSearch && row.kind == SuggestionRow::Kind::Visit;
#else
            const bool siteSearch = false;
#endif
            HideSuggestions();
#if SUMMIT_MODERN_WEBKIT
            if (std::exchange(fEntryInNewTab, false)) MakeTabForEntry(target);
#endif
            if (auto* active = ActiveTab()) active->nextTransition = 2;
            Navigate(target, siteSearch);
#if SUMMIT_MODERN_WEBKIT
            fNavigatingTyped = false;
#endif
            if (auto* tab = ActiveTab()) FocusShown(*tab);
            break;
        }
        case kNewTab: {
            const char* url = nullptr;
#if SUMMIT_MODERN_WEBKIT
            if (!fWebApp.empty()) {
                // A web app's window has no tabs: the page opens in an ordinary window.
                RequestNewWindow({ message->FindString("url", &url) == B_OK ? url : NewTabAddress() }, fPrivate, fTor);
                break;
            }
#endif
#if SUMMIT_MODERN_WEBKIT
            // A small window has one page (#716).
            if (fSmall && !fTabs.empty()) {
                OpenInMainWindow(message->GetString("url", NewTabAddress().c_str()), false, message->GetUInt32("container", 0));
                break;
            }
            // In the container Preferences › Containers name (#634); the
            // message comes back with it.
            if (OpenNewTabInDefaultContainer(*message)) break;
            // In a locked space (#1377): once it is unlocked, or a link from
            // another application in a space that is not locked.
            if (SpacesKept() && !message->HasString("space") && SpaceShut(ActiveSpace().id)) {
                const auto open = std::find_if(fSpaceList.begin(), fSpaceList.end(), [&](const SpaceEntry& entry) { return !SpaceShut(entry.id); });
                if (!message->GetBool("external", false) || open == fSpaceList.end()) {
                    AskForSpace(ActiveSpace().id.empty() ? kDefaultSpaceID : ActiveSpace().id, *message);
                    break;
                }
                message->AddString("space", open->id.c_str());
            }
            // A link from another application whose page is open (#731).
            if (message->GetBool("external", false) && GoToOpenTab(message->GetString("url", ""), message->GetUInt32("container", 0))) break;
#endif
            // A new tab shows the home page; its address is selected, ready to type over.
            // Next to the current tab when the preference says so (#633).
            const int64 opener = SelectedTabID(), before = fNextID;
#if SUMMIT_MODERN_WEBKIT
            // A link a rule sends to a space (#715): the window follows it.
            if (const std::string space = message->GetString("space", ""); !space.empty() && space != fSpace) {
                CreateTab(message->GetString("url", ""), false, nullptr, -1, 0, 0, 0, message->GetUInt32("container", 0));
                if (auto* made = FindTabByID(before)) {
                    made->space = space;
                    SelectTab(before);
                    SaveSession();
                }
                break;
            }
#endif
#if SUMMIT_MODERN_WEBKIT
            const int64 group = NewTabGroup();
#endif
            CreateTab(message->FindString("url", &url) == B_OK ? url : NewTabAddress(), true, nullptr, NewTabIndex(), 0, 0, 0,
                message->GetUInt32("container", 0));
#if SUMMIT_MODERN_WEBKIT
            if (fNextID > before) JoinGroup(before, group);
#endif
            NoteOpener(before, opener);
            // Bring the provider page in front of Preferences and let its
            // redirects update the address without selecting the callback URL.
            const bool signIn = message->GetBool("sync_authorization", false);
            if (signIn) {
                if (IsMinimized()) Minimize(false);
                Activate(true);
            }
            // Only a blank new tab brings up the keyboard on a phone.
            if (!signIn && (!fMobile || !message->HasString("url"))) {
                fAddress->MakeFocus();
                fAddress->TextView()->SelectAll();
            } else if (auto* opened = ActiveTab()) FocusShown(*opened);
            if (fMobile) RefreshMobileEditing();
            break;
        }
        case kNewWindow: RequestNewWindow({ }, false); break;
        case kLockPrivateWindows: be_app->PostMessage(kLockPrivateWindows); break;
        case kLockWindow: SetLocked(true); break;
        case kUnlockWindow: SetLocked(false); break;
        case kNewPrivateWindow: RequestNewWindow({ }, true); break;
#if SUMMIT_MODERN_WEBKIT
        case kNewTorWindow: RequestNewWindow({ }, true, true); break;
        case kNewTorCircuit: NewTorCircuit(*message); break;
        case kOpenOnionLocation: OpenOnionLocation(); break;
        case B_WEBKIT_ONION_LOCATION: OnionLocationReceived(*message); break;
#ifdef B_WEBKIT_HAS_KEY_NOT_HANDLED
        case B_WEBKIT_KEY_NOT_HANDLED: {
            // A Command key the page did not use: Summit's shortcut for it
            // (DispatchMessage gave it to the page first, #465).
            BMessenger view;
            BMessage key;
            if (message->FindMessenger("view", &view) != B_OK || message->FindMessage("message", &key) != B_OK
                || key.what != B_KEY_DOWN || key.GetBool("summit:page-passed", false) || !FindTab(view))
                break;
            key.AddBool("summit:page-passed", true);
            PageKeyReturned(key);
            // To the preferred handler, as typed: BWindow runs shortcuts only
            // for focus messages (PostMessage(&key) would target the window).
            PostMessage(&key, nullptr);
            break;
        }
        // "Press again" (#642): the page used an "ask" command's keys.
        case B_WEBKIT_KEY_HANDLED: {
            BMessenger view;
            BMessage key;
            if (message->FindMessenger("view", &view) == B_OK && message->FindMessage("message", &key) == B_OK && FindTab(view))
                PageKeyUsed(key);
            break;
        }
#endif
#ifdef B_WEBKIT_HAS_DIALOG_WAITING
        case B_WEBKIT_DIALOG_WAITING: {
            // A background tab with a dialog waiting is marked (#432).
            BMessenger view;
            if (message->FindMessenger("view", &view) != B_OK) break;
            if (auto* tab = FindTab(view); tab && tab->dialogWaiting != message->GetBool("waiting", false)) {
                tab->dialogWaiting = !tab->dialogWaiting;
                RefreshChrome();
            }
            break;
        }
#endif
        case kTorStateChanged: TorStateChanged(*message); break;
        case kTorResized:
            fTorResizeTimer.reset();
            fTorSized = false;
            RoundTorWindowSize();
            break;
#endif
        case kCloseWindow: PostMessage(B_QUIT_REQUESTED); break;
#if SUMMIT_MODERN_WEBKIT
        case kTabMenu: {
            // The extensions' items for the clicked tab (#374), then the menu.
            const auto* clicked = FindTabByID(message->GetInt64("id", 0));
            if (fExtensionsEnabled && clicked && clicked->view) RequestExtensionMenu(*message, nullptr, "tab", clicked->view);
            else ShowTabMenu(*message);
            break;
        }
#else
        case kTabMenu: ShowTabMenu(*message); break;
#endif
        case kTabListMenu: ShowTabListMenu(*message); break;
#if SUMMIT_MODERN_WEBKIT
        case kBackForwardMenu: ShowBackForwardMenu(*message); break;
        case VpnService::kVpnChanged: VpnChanged(*message); break;
        case VpnButton::kVpnMenu: ShowVpnMenu(*message); break;
        case kVpnCommand: VpnCommand(*message); break;
        case kGoToHistoryItem: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target || !PrepareTabNavigation(*target)) break;
            LeaveLoadErrorView(*target);
            LoadStarts(*target, LoadStart::Person);
            target->view->GoToBackForwardItem(message->GetUInt64("item", 0));
            break;
        }
        case B_WEBKIT_BACK_FORWARD_LIST:
            if (auto* target = FindTabByID(static_cast<int64>(message->GetUInt64("identifier", 0)))) {
                target->backForward = *message;
                ++fBackForwardReplies;
            }
            break;
#endif
#if SUMMIT_MODERN_WEBKIT
        case kCrashReportReady:
            CrashReportReady(*message);
            break;
        case kCrashReportAnswer:
            AnswerCrashReport(*message);
            break;
        case kCrashReportAnswered:
            CrashReportAnswered(message->GetString("path", ""));
            break;
        case kShowCrashReport: {
            // In the text editor the system opens text files with.
            entry_ref ref;
            if (get_ref_for_path(message->GetString("path", ""), &ref) == B_OK) be_roster->Launch(&ref);
            break;
        }
        case kRunCommand: PerformCommand(message->GetString("command", "")); break;
#endif
        case kReloadTab: case kDuplicateTab: case kMoveTabToNewWindow: case kCloseOtherTabs: {
            int64 id;
            if (message->FindInt64("id", &id) != B_OK) id = fSelected;
#if SUMMIT_MODERN_WEBKIT
            if (id == fPreview.page && message->what != kReloadTab) break;
#endif
            auto* target = FindTabByID(id);
            if (!target) break;
            if (message->what == kReloadTab) {
#if SUMMIT_MODERN_WEBKIT
                if (target->processExited || target->crashView) {
                    ReloadCrashedTab(*target, message->GetBool("automatic", false) ? LoadStart::Summit : LoadStart::Person);
                    break;
                }
                if (target->errorView) { RetryFailedLoad(*target); break; }
                if (!PrepareTabNavigation(*target)) break;
                if (!target->deferredURL.empty()) {
                    if (GoneContainer(target->container)) break;
                    LoadDeferredTab(*target);
                    fWebKitContext->SetBrowserTabDiscarded(target->view, false);
                    break;
                }
#endif
                PrepareGeneratedPageReload(*target);
#if SUMMIT_MODERN_WEBKIT
                ReloadPage(*target, message->GetBool("automatic", false) ? LoadStart::Summit : LoadStart::Person);
#else
                target->view->Reload();
#endif
            } else if (message->what == kDuplicateTab) {
                int32 index = 0;
                for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == id) index = int32(i) + 1;
#if SUMMIT_MODERN_WEBKIT
                // A duplicate of an off-the-record visit's tab joins it (#345).
                fNewTabVisit = target->offTheRecord;
                CreateTab(target->url, true, nullptr, index, 0, 0, 0, target->container);
#else
                CreateTab(target->url, true);
#endif
            } else if (message->what == kMoveTabToNewWindow) {
                // The page itself moves, as a tab dragged out of the window
                // does: its back list, state and container go with it.
                if (fTabs.size() < 2 || target->offTheRecord) break;
                BMessage transfer(kTransferTab);
                transfer.AddMessenger("window", BMessenger(this));
                transfer.AddInt64("id", id);
                transfer.AddBool("private", fPrivate);
                transfer.AddBool("tor", fTor);
                transfer.AddBool("last", false);
                be_app->PostMessage(&transfer);
            } else {
                // Pinned tabs hold their place (#632); the notice's Undo
                // reopens the others (#633).
                std::vector<int64> others;
                // First, as it can change the window's space.
                SelectTab(id);
#if SUMMIT_MODERN_WEBKIT
                // Those of the strip: tabs of other spaces and hidden ones are not on show.
                for (const auto& page : fTabs) if (page.id != id && !page.pinned && InStrip(page)) others.push_back(page.id);
                CloseTabsWithUndo(others, "", false);
#else
                for (const auto& page : fTabs) if (page.id != id && !page.pinned) others.push_back(page.id);
                for (auto other : others) CloseTab(other);
#endif
            }
            break;
        }
        case kSelectTab: case kCloseTab: {
            int64 id;
            if (message->FindInt64("id", &id) != B_OK) id = fSelected;
#if SUMMIT_MODERN_WEBKIT
            fStripFocusUntil = message->GetBool("keep_focus", false) ? system_time() + 1000000 : 0;
            // The user's close: a pinned tab unloads and resets (#632).
            if (message->what == kCloseTab) { UserCloseTab(id); break; }
#endif
            if (message->what == kSelectTab) SelectTab(id); else CloseTab(id); break;
        }
        case kBack:
#if SUMMIT_MODERN_WEBKIT
            // From an error page to the page before it, which is still there.
            if (tab && tab->errorView && LeaveLoadErrorView(*tab)) break;
            if (tab && tab->safetyView) { LeaveSafetyWarning(*tab); break; }
            if (!tab || !tab->back || !PrepareNavigation()) break;
            LoadStarts(*tab, LoadStart::Person);
#endif
            if (tab) tab->view->GoBack();
            break;
        case kForward:
#if SUMMIT_MODERN_WEBKIT
            if (!tab || !tab->forward || !PrepareNavigation()) break;
            LoadStarts(*tab, LoadStart::Person);
#endif
            if (tab) tab->view->GoForward();
            break;
        case kReload: if (tab) {
#if SUMMIT_MODERN_WEBKIT
            if (tab->unloadedView) { LoadHeldPage(tab->id); break; }
            if (tab->processExited || tab->crashView) { ReloadCrashedTab(*tab); break; }
            if (tab->errorView && !tab->loading) { RetryFailedLoad(*tab); break; }
            if (!PrepareNavigation()) break;
#endif
            tab->nextTransition = 9;
            PrepareGeneratedPageReload(*tab);
#if SUMMIT_MODERN_WEBKIT
            ReloadPage(*tab, LoadStart::Person);
#else
            tab->view->Reload();
#endif
        } break;
        case kReloadOrStop:
            if (tab) PostMessage(tab->loading ? kStopLoading : kReload);
            break;
        case kStopLoading:
            if (!tab || !tab->loading) break;
#if SUMMIT_MODERN_WEBKIT
            tab->view->Stop();
#else
            tab->view->StopLoading();
#endif
            break;
        case kHome: Navigate(HomeAddress()); break;
#if SUMMIT_MODERN_WEBKIT
        case kFocusPage: FocusPage(); break;
        case kStripItemFocused:
            if (const char* text = message->GetString("text", nullptr)) fStatus->SetText(text);
            else if (tab) ShowTabStatus(*tab);
            break;
#endif
        case kFocusAddress:
#if SUMMIT_MODERN_WEBKIT
            // Compact and Focus Mode: the toolbar or the sidebar comes for it (#630).
            RevealChrome(!AddressInSidebar(), AddressInSidebar());
#endif
            fAddress->MakeFocus();
            fAddress->TextView()->SelectAll();
            break;
#if SUMMIT_MODERN_WEBKIT
        case kToggleCompactMode: SetCompactMode(!fCompact); break;
        case kToggleFocusMode: SetFocusMode(!fFocus); break;
        case kChromeTimer: ChromeTick(); break;
#endif
#if SUMMIT_MODERN_WEBKIT
        case kShowTabOfView: {
            BMessenger view;
            if (message->FindMessenger("view", &view) != B_OK) break;
            if (auto* tab = FindTab(view)) {
                SelectTab(tab->id);
                Activate();
            }
            break;
        }
#endif
        case kShowBookmarks: {
            // An extension's chrome_url_overrides.bookmarks page (#379), outside private windows.
            const auto page = fPrivate ? std::string() : fShared->GetExtensionOverrides().bookmarks;
            if (page.empty()) ShowBookmarkQuery(0);
            else ShowInternalPage(page);
            break;
        }
        case kShowHistory: {
            const auto page = fPrivate ? std::string() : fShared->GetExtensionOverrides().history;
            ShowInternalPage(page.empty() ? std::string(kHistoryPage) : page);
            break;
        }
        case kShowPrivacyReport: ShowInternalPage(kPrivacyReportPage); break;
        case kShowExtensions: be_app->PostMessage(kShowExtensions); break;
#if SUMMIT_MODERN_WEBKIT
        case kShowCertificate: ShowCertificate(); break;
        case kToggleReader: ToggleReader(); break;
        case kReaderLook: case kReaderLookMenu: ReaderLookMessage(*message); break;
        case kTranslatePage: {
            auto* tab = message->HasInt64("tab") ? FindTabByID(message->GetInt64("tab", 0)) : ActiveTab();
            if (!tab) break;
            if (message->GetBool("offer", false)) {
                tab->translation.dismissed = false;
                if (!tab->translation.active) ProbeTranslation(*tab, true);
                else RefreshNoticeBar();
            } else StartTranslation(*tab);
            break;
        }
        case kRestoreTranslation: {
            if (auto* tab = FindTabByID(message->GetInt64("tab", fSelected))) RestoreTranslation(*tab);
            break;
        }
        case kDismissTranslation: {
            if (auto* tab = FindTabByID(message->GetInt64("tab", fSelected))) tab->translation.dismissed = true;
            RefreshNoticeBar(); break;
        }
        case kTranslationStatus: TranslationStatus(*message); break;
        case kTranslationTick: TranslationTick(); break;
        case kTranslateButton: ShowTranslateMenu(); break;
        case kFeedButton: case kFeedMenuCommand: case kShowFeeds: case kFeedsImportChosen: case kFeedsExportChosen: case kFeedsFileRead:
        case FeedService::kFeedsChanged: case FeedService::kPreviewFetched: case 'fdun':
            FeedsCommand(*message);
            break;
        case kTranslateMenuCommand: TranslateMenuCommand(*message); break;
        case kTranslateSelection: {
            BPoint where(-1, -1);
            message->FindPoint("where", &where);
            ShowTranslateWindow(fShared, Unrecorded(tab), message->GetString("text", ""), true, where);
            break;
        }
        case kShowTranslateWindow: ShowTranslateWindow(fShared, Unrecorded(tab), message->GetString("text", "")); break;
        case kShowLanguagePreferences: {
            BMessage show(kShowPreferences);
            show.AddString("tab", "languages");
            be_app->PostMessage(&show);
            break;
        }
        // Block Element… (#320).
        case kBlockElement: case kElementPickerTick: case kElementPickerPreview: case kElementPickerFinish:
            ElementPickerCommand(*message);
            break;
        case B_WEBKIT_JAVASCRIPT_RESULT:
#if SUMMIT_MODERN_WEBKIT
            if (PDFPaperResult(*message) || McpIsolatedResult(*message)) break;
#endif
            if (message->GetUInt64("identifier", 0) == kBookmarkletQuery) {
                BMessenger view;
                if (tab && message->FindMessenger("view", &view) == B_OK && view == BMessenger(tab->view)
                    && message->GetUInt64("generation", 0) == tab->loadGeneration)
                    fStatus->SetText(message->GetString("error", "Bookmarklet finished."));
                break;
            }
            if (TranslationResult(*message)) break;
            if (FeedProbeResult(*message)) break;
#if SUMMIT_MODERN_WEBKIT
            if (HighlightLinkResult(*message)) break;
            if (SearchLinksResult(*message)) break;
            if (UndoFocusResult(*message)) break;
            if (ReplaceResult(*message) || SelectionResult(*message) || CaptureResult(*message)) break;
            if (TrackChangesResult(*message) || PageWatchResult(*message)) break;
            if (EnergyFormResult(*message) || MemorySaverFormResult(*message)) break;
#endif
            if (ElementPickerResult(*message)) break;
            if (message->GetUInt64("identifier", 0) == kWebAppQuery) {
                InstallWebAppResult(*message);
                break;
            }
            if (message->GetUInt64("identifier", 0) == kNowPlayingQuery) {
                BMessenger view;
                if (message->FindMessenger("view", &view) == B_OK) {
                    for (auto& candidate : fTabs) {
                        if (candidate.view && BMessenger(candidate.view) == view)
                            candidate.nowPlaying = message->GetString("result", "");
                    }
                }
                break;
            }
            if (message->GetUInt64("identifier", 0) == kPictureInPictureQuery) {
                // kLargestVideoScript: the page's largest video.
                const char* token = nullptr;
                if (message->FindString("result", &token) == B_OK && token && *token) StartPictureInPicture(token);
                else fStatus->SetText("This page has no video for picture in picture.");
                break;
            }
            ReaderResult(*message);
            break;
        case B_WEBKIT_SCRIPT_MESSAGE: PageScriptMessage(*message); break;
        case B_WEBKIT_RESPONSIVENESS_CHANGED: ResponsivenessChanged(*message); break;
        case B_WEBKIT_POINTER_LOCK_CHANGED: {
            // A game or 3D view took the mouse (#143): say how to get it back.
            BMessenger view;
            if (message->FindMessenger("view", &view) == B_OK && FindTab(view) == ActiveTab()) {
                const bool locked = message->GetBool("locked", false);
                fPointerLocked = locked;
                fStatus->SetText(locked ? "Press Esc to show your mouse pointer." : "");
                // Full screen hides the status bar: the notice says it (#439).
                if (locked && fFullScreenTab) ShowFullScreenNotice(" has hidden your mouse pointer. Press Esc to show it.");
            }
            break;
        }
        case B_WEBKIT_PRINT_REQUESTED: {
            BMessenger view;
            if (message->FindMessenger("view", &view) == B_OK && FindTab(view) == ActiveTab())
                PrintPage(message->GetUInt64("frame_identifier", 0), message->GetUInt64("generation", 0));
            break;
        }
        case B_WEBKIT_PRINT_PAGES: PrintPagesReceived(*message); break;
        case kPrint: PrintPage(); break;
        case kPageSetup: PrintJob::ConfigurePage(); break;
        case kSaveAsPDF: SaveAsPDF(); break;
        case kSaveAsPDFChosen: SaveAsPDFChosen(*message); break;
        case kPDFPaperTimeout: PDFPaperResult(*message); break;
        case kSavePage: SavePageAs(); break;
        case kSharePage: SharePage(); break;
        case kShareChosen: ShareChosen(*message); break;
        case B_WEBKIT_SHARE_REQUESTED: ShareRequested(*message); break;
        case kSavePageFormat: SavePageFormatChosen(message->GetUInt32("format", 0)); break;
        case kSavePageChosen: SavePageChosen(*message); break;
        case B_WEBKIT_PAGE_CONTENTS:
            if (!ReadingListArchiveReceived(*message)) PageContentsReceived(*message);
            break;
        case kShowArchive: if (!fPrivate) ShowInternalPage(kArchivePage); break;
        case kClearArchive:
            if (message->GetInt32("which", 0) != 1) break;
            fShared->Change([](Profile& profile) { return profile.ClearCleanedTabs() ? uint32(SharedProfile::kClosedSessionsChanged) : 0u; });
            break;
        // Reading List (#156).
        case kAddToReadingList: case kOpenReadingListItem: case kMarkReadingListItem:
        case kRemoveReadingListItem: case kShowReadingList: case kLoadLivePage:
            ReadingListCommand(*message);
            break;
        case kPrintPagesRequest: {
            BMessenger reply;
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (message->FindMessenger("reply", &reply) != B_OK) break;
            if (!target || target->processExited || target->loading || target->loadGeneration != message->GetUInt64("generation", 0)) {
                BMessage failed(B_WEBKIT_PRINT_PAGES);
                failed.AddUInt64("identifier", message->GetUInt64("identifier", 0));
                failed.AddString("error", "The document changed or the tab closed.");
                reply.SendMessage(&failed);
                break;
            }
            BSize paper;
            BRect margins;
            message->FindSize("paper", &paper);
            message->FindRect("margins", &margins);
            target->view->DrawFramePagesForPrinting(reply, message->GetUInt64("identifier", 0),
                message->GetUInt64("frame_identifier", 0), message->GetUInt64("generation", 0), paper.width, paper.height, margins,
                message->GetFloat("page_scale", 1), message->GetInt32("first", 0), message->GetInt32("count", 1), message->GetFloat("scale", 2), false);
            break;
        }
        case kPictureInPicture: {
            if (!tab || tab->processExited) break;
            const char* token = nullptr;
            if (message->FindString("token", &token) == B_OK && token && *token) StartPictureInPicture(token);
            else {
                // In the world that is kept: only that one marks the video
                // where the page does not see it.
                const std::string script = std::string(kVideoMarks) + "\n" + kLargestVideoScript;
                tab->view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(this), kPictureInPictureQuery, tab->loadGeneration, true);
            }
            break;
        }
        case kPictureInPictureCommand: PictureInPictureCommand(*message); break;
        case kToggleTabMute: ToggleTabMute(message->GetInt64("id", fSelected)); break;
        case kToggleSiteMute: ToggleSiteMute(message->GetInt64("id", fSelected)); break;
        case kTabMediaCommand: {
            Tab* target = FindTabByID(message->GetInt64("id", fSelected));
            if (target && target->view) target->view->SendMediaCommand(message->GetString("command", "toggle"));
            break;
        }
        case kCheckMemory: UnloadTabsIfMemoryIsLow(); break;
        case kCheckCoverage:
            fCoveredSince = system_time();
            UpdateCoverage();
            break;
#if SUMMIT_AIROS
        case kLookForCover: LookForCover(); break;
#endif
        case kCoverageSettled:
            fCoverageRunner.reset();
            UpdateCoverage();
            break;
        case kCheckFreezing:
            fFreezeRunner.reset();
            fFreezeDue = 0;
            UpdateTabFreezing();
            break;
        case B_WEBKIT_FREEZE_CHANGED: {
            BMessenger view;
            if (message->FindMessenger("view", &view) != B_OK) break;
            if (auto* tab = FindTab(view)) {
                const bool frozen = message->GetBool("frozen", false);
                const char* blocker = message->GetString("blocker", "");
                tab->freezer.Answered(frozen, *blocker, system_time() / 1000, fFreezeTimings);
                if (getenv("SUMMIT_FREEZE_TRACE"))
                    fprintf(stderr, "[freeze] tab %lld %s%s%s (%s)\n", static_cast<long long>(tab->id), frozen ? "frozen" : "awake",
                        *blocker ? ": " : "", blocker, tab->url.c_str());
            }
            UpdateTabFreezing();
            break;
        }
        case kDiscardTab:
            if (const auto error = DiscardTab(message->GetInt64("id", 0)); !error.empty()) fStatus->SetText(error.c_str());
            break;
        // Energy Saver and busy tabs (#626, #640; BrowserWindowEnergy.cpp).
        case kEnergyTick: EnergyTick(); break;
        case kMemorySaverUnload: MemorySaverUnload(message->GetInt64("id", 0)); break;
        case kBusyNoticeAnswer: BusyNoticeAnswer(*message); break;
        case kShowTaskManager: be_app->PostMessage(kShowTaskManager); break;
        case kSpaceUnlocked: SpaceUnlocked(*message); break;
        case kSetPrimaryPassword:
            if (message->GetInt32("which", 0) == 1) vault::ShowPrimaryPasswordWindow();
            break;
        case kTaskManagerTabs: {
            BMessage reply(B_REPLY);
            reply.AddString("tabs", TaskManagerTabs().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace).c_str());
            reply.AddBool("private", fPrivate);
            message->SendReply(&reply);
            break;
        }
        case kTaskManagerAction: {
            const int64 id = message->GetInt64("id", 0);
            Tab* target = FindTabByID(id);
            if (!target) break;
            const std::string action = message->GetString("action", "");
            if (action == "unload") {
                if (const auto error = DiscardTab(id); !error.empty()) fStatus->SetText(("Task manager: " + error).c_str());
            } else if (action == "reload") {
                if (!target->deferredURL.empty()) SelectTab(id);
                else if (target->view && PrepareTabNavigation(*target)) ReloadPage(*target, LoadStart::Person);
            } else if (action == "show") {
                SelectTab(id);
                Activate();
            }
            break;
        }
        case kBackToPin: case kUpdatePin: {
            const int64 id = message->GetInt64("id", fSelected);
            auto* tab = FindTabByID(id);
            if (!tab || !tab->pinned || tab->offTheRecord) break;
            if (message->what == kUpdatePin && PinsOn() && !tab->pinID.empty()) PinCurrentPage(id);
            else if (message->what == kUpdatePin) {
                const auto target = WebActionURL(tab->url);
                if (!target.empty()) { tab->pinTarget = target; SaveSession(); }
            } else if (const auto target = tab->pinTarget; !target.empty() && target != tab->url) {
                SelectTab(id);
                Navigate(target, true);
            }
            break;
        }
        case kPinCommand: PinCommand(*message); break;
        case kTabCommand: TabCommand(message->GetString("action", "")); break;
        case kPinTab: SetTabPinned(message->GetInt64("id", fSelected), message->GetBool("pinned", true)); break;
        case kMoveTab: {
#if SUMMIT_MODERN_WEBKIT
            // A drag along the strip is one change (#724), however many
            // places it passes.
            const int32 drag = message->GetInt32("drag", 0);
            const bool same = drag && drag == fNotedDrag;
            fNotedDrag = drag;
            if (!same) NoteTabChange("Move tab");
            ++fTabChangeDepth;
#endif
            // The strip's index: hidden tabs are not in it.
            MoveTabTo(message->GetInt64("id", 0), TabIndexForStrip(static_cast<size_t>(std::max<int32>(0, message->GetInt32("index", 0))), message->GetInt64("id", 0)),
                message->HasInt64("group") ? std::optional<int64>(message->GetInt64("group", 0)) : std::nullopt);
#if SUMMIT_MODERN_WEBKIT
            // Split View: a tile dragged away from its entry leaves its tiling.
            if (TabMovedInStrip(message->GetInt64("id", 0))) {
                SyncBrowserWindow();
                RefreshChrome();
                SaveSession();
            }
            --fTabChangeDepth;
#endif
            break;
        }
        case kTabGroupMenu: ShowTabGroupMenu(*message); break;
        case kSelectSpace: case kSwitchSpace: case kSpaceMenu: case kNewSpace: case kSpaceAction: case kMoveTabToSpace:
            SpaceMessage(message);
            break;
        case kPinFolderMenu: case kPinFolderAction: case kTogglePinFolder: case kGroupPanelTimer: case kShowGroupPanel: case kGroupPanelClosed: case kGroupPanelPick:
            PinFolderMessage(*message);
            break;
        case kToggleTabGroup: case kAddTabToGroup: case kRemoveTabFromGroup: case kTabGroupAction: TabGroupMessage(*message); break;
#if SUMMIT_MODERN_WEBKIT
        case kTileCommand: TilingCommand(message); break;
        case kShowDeviceTabs: ShowDeviceTabs(); break;
        case kTabDragHover: {
            BPoint where;
            message->FindPoint("where", &where);
            TabDragHover(message->GetInt64("id", 0), where, message->GetBool("end", false));
            break;
        }
#endif
        case kTabDragOut: {
            BPoint where;
            if (message->FindPoint("where", &where) == B_OK) TabDraggedOut(message->GetInt64("id", 0), where);
            break;
        }
        case kDetachTab: {
            BMessenger target;
            if (message->FindMessenger("target", &target) == B_OK) DetachTab(message->GetInt64("id", 0), target, -1, 0, message->GetString("space", ""));
            break;
        }
        case kAdoptTab: AdoptTab(*message); break;
        case kTabTaken: TabTaken(message->GetBool("late", false)); break;
        case kContainersChanged: ContainersChanged(*message); break;
        case kCloseTabsToRight: {
            const int64 id = message->GetInt64("id", fSelected);
            std::vector<int64> right;
            bool after = false;
            for (const auto& candidate : fTabs) {
                if (after && InStrip(candidate)) right.push_back(candidate.id);
                if (candidate.id == id) after = true;
            }
            // One action, which the notice's Undo reopens (#633).
            CloseTabsWithUndo(right, " to the right", false);
            break;
        }
        case kTabHygiene: TabHygieneCommand(*message); break;
        case kImportedTabs: ImportedTabs(*message); break;
        case kImportPlace: {
            BMessage reply(B_REPLY);
            reply.AddString("space", SpacesOn() ? ActiveSpace().id.c_str() : "");
            reply.AddInt32("room", int32(kMaxTabs - std::min(kMaxTabs, fTabs.size() + (fPreviewPage ? 1 : 0))));
            message->SendReply(&reply);
            break;
        }
        case kRenameTab: case kChangeTabIcon: ShowRenameTab(message->GetInt64("id", 0), message->what == kChangeTabIcon); break;
        case kTabNamed: TabNamed(*message); break;
        case kTabHover: case kTabCardTimer: case kTabCardClosed: case kShowTabCard: case kTabSwitcherTimer: case kTabSwitcherPick:
        case kTabCardRefresh: case kTakeLeftPicture: case kPagePicture: TabCardMessage(*message); break;
        case kReopenClosedWindow: be_app->PostMessage(message); break;
        case kLoadHeldPage: LoadHeldPage(message->GetInt64("tab", 0), message->GetBool("no_container", false)); break;
        case kCloseGroupAnswer:
            fCloseQuestion = BMessenger();
            if (message->GetBool("stop", false)) fShared->Change([](Profile& profile) -> uint32 {
                StopAsking(Closing::Group, profile);
                return SharedProfile::kSettingsChanged;
            });
            if (message->GetInt32("which", 0) == 1 && !IsClosing()) CloseTabGroup(message->GetInt64("group", 0));
            break;
        case kMoveTabToWindow: case kMoveTabToProfile: case kMergeWindows: case kMoveAllTabs: case kDropPages: TabMoveMessage(*message); break;
        case kTidyTabs: TidyTabs(); break;
        case kGoToOpenTab: {
            const std::string url = message->GetString("url", "");
            if (FindTabByID(message->GetInt64("id", 0))) ShowOpenTab(message->GetInt64("id", 0), url);
            else if (!url.empty()) CreateTab(url, true, nullptr, -1, 0, 0, 0, message->GetUInt32("container", 0));
            if (IsMinimized()) Minimize(false);
            Activate();
            break;
        }
        case kUndoTabChange: case kRedoTabChange: StepTabChange(message->what == kRedoTabChange); break;
        case kDismissDrmNotice: {
            if (auto* target = FindTabByID(message->GetInt64("tab", 0))) {
                target->drmKeySystem = "-";
                RefreshNoticeBar();
            }
            break;
        }
        case kOpenBlockedPopup: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target) break;
            const auto url = std::exchange(target->blockedPopup, {});
            target->blockedPopups = 0;
            RefreshNoticeBar();
            if (!message->GetBool("dismiss", false) && !url.empty()) OpenBlockedPopup(*target, url);
            break;
        }
        case kAllowSitePopups: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target) break;
            // The origin of the document that asked (the engine's word for
            // it), not whatever the address field shows.
            const std::string origin = target->blockedPopupOrigin;
            if (origin.empty()) break;
            if (Unrecorded(*target)) {
                // A private window's choice lasts as long as it does, an
                // off-the-record visit's as long as the visit (#345).
                if (auto context = TabContext(*target)) context->SetSitePermission("popups", origin.c_str(), 1);
            } else {
                BMessage change(kSitePermissionChange);
                change.AddString("permission", "popups");
                change.AddString("origin", origin.c_str());
                change.AddInt32("state", 1);
                be_app->PostMessage(&change);
            }
            const auto popup = std::exchange(target->blockedPopup, {});
            target->blockedPopups = 0;
            RefreshNoticeBar();
            if (!popup.empty()) OpenBlockedPopup(*target, popup);
            break;
        }
        case kWaitForPage: case kStopPage: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target) break;
            if (message->what == kStopPage) target->view->TerminateWebProcess();
            else target->waitedForPage = true;
            RefreshNoticeBar();
            break;
        }
        case kSpellingCommand: SpellingCommand(*message); break;
#if SUMMIT_MODERN_WEBKIT
        case kToggleSidebar: {
            const std::string identifier = message->GetString("identifier", "");
            if (identifier == fSidebarExtension) { CloseSidebar(); break; }
            const auto [url, title] = SidebarPage(identifier);
            BMessage open(kOpenSidebarOnApp);
            open.AddMessenger("window", BMessenger(this));
            open.AddString("identifier", identifier.c_str());
            open.AddString("url", url.empty() ? message->GetString("url", "") : url.c_str());
            open.AddString("title", title.empty() ? message->GetString("title", "") : title.c_str());
            be_app->PostMessage(&open);
            break;
        }
        case kCloseSidebar: CloseSidebar(); break;
        case kToggleCaretBrowsing:
        case kToggleReducedMotion:
        case kToggleIncreasedContrast:
        case kToggleOverrideColors: {
            // One saved setting for the whole browser (#118): every window
            // applies it when the profile tells it of the change.
            const uint32 what = message->what;
            fShared->Change([what](Profile& profile) -> uint32 {
                bool& aid = what == kToggleCaretBrowsing ? profile.caretBrowsing : what == kToggleReducedMotion ? profile.reduceMotion
                    : what == kToggleIncreasedContrast ? profile.increaseContrast : profile.overrideColors;
                aid = !aid;
                return SharedProfile::kSettingsChanged;
            });
            break;
        }
#endif
        case kToggleZoomTextOnly:
            fShared->Change([](Profile& profile) -> uint32 {
                profile.zoomTextOnly = !profile.zoomTextOnly;
                return SharedProfile::kSettingsChanged;
            }, BMessenger(this));
            break;
        case kStartSpeaking:
        case kStopSpeaking: {
            // In an isolated world: the page's own scripts can't see or
            // stop it, and its speechSynthesis is the same engine.
            if (!tab || !tab->view || tab->processExited) break;
            static const char* kStart = R"JS((() => {
                const synth = window.speechSynthesis;
                if (!synth) return 'unavailable';
                synth.cancel();
                let text = String(window.getSelection ? window.getSelection() : '').trim();
                if (!text) {
                    const article = document.querySelector('article, main, [role=main]') || document.body;
                    text = article ? article.innerText.trim() : '';
                }
                if (!text) return 'empty';
                const utterance = new SpeechSynthesisUtterance(text.slice(0, 100000));
                utterance.lang = document.documentElement.lang || navigator.language;
                synth.speak(utterance);
                return 'speaking';
            })())JS";
            static const char* kStop = "window.speechSynthesis && window.speechSynthesis.cancel(), 'stopped'";
            tab->view->EvaluateJavaScriptIsolated(message->what == kStartSpeaking ? kStart : kStop, BMessenger(), 0, tab->loadGeneration);
            break;
        }
        case kToggleSpellChecking: {
            const bool enabled = !fShared->Read([](const Profile& profile) { return profile.spellChecking; });
            BMessage changed(kPreferencesChanged);
            changed.AddBool("spell_checking", enabled);
            be_app->PostMessage(&changed);
            break;
        }
        case kPasswordBarAnswer: PasswordBarAnswer(*message); break;
        case kInsecureFormAnswer: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target || !target->insecureFormToken) break;
            BWebKitView::ReplyToScriptMessage(std::exchange(target->insecureFormToken, 0), message->GetBool("send", false) ? "send" : "");
            RefreshNoticeBar();
            break;
        }
        case kLookAlikeAnswer: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target) break;
            const std::string site = std::exchange(target->lookAlike, {});
            target->lookAlikeSite.clear();
            if (message->GetBool("go", false) && !site.empty() && target->view && PrepareTabNavigation(*target))
                LoadIn(*target, "https://" + site + "/");
            RefreshNoticeBar();
            break;
        }
        case kAutomaticDownloadsAnswer: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target) break;
            const std::string site = linkprivacy::HostOf(target->url);
            auto held = std::exchange(target->heldDownloads, {});
            if (message->GetBool("allow", false)) {
                fAutomaticDownloadsAllowed.insert(site);
                if (target->view)
                    for (const auto& url : held) {
                        target->releasedDownloads.insert(url);
                        if (auto path = fHeldDownloadPaths.find(url); path != fHeldDownloadPaths.end()) {
                            std::error_code error;
                            if (!std::filesystem::exists(path->second, error)) fSaveAsTargets[url] = path->second;
                        }
                        target->view->DownloadURL(url.c_str());
                    }
            } else
                fAutomaticDownloadsBlocked.insert(site);
            for (const auto& url : held) fHeldDownloadPaths.erase(url);
            RefreshNoticeBar();
            break;
        }
        case kInsecureDownloadAnswer: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            if (!target || target->insecureDownloadURL.empty()) break;
            const auto url = std::exchange(target->insecureDownloadURL, {});
            target->insecureDownloadName.clear();
            if (message->GetBool("download", false) && target->view) {
                target->insecureDownloadAllowed = url;
                target->view->DownloadURL(url.c_str());
            }
            RefreshNoticeBar();
            break;
        }
        case kRetryFailedLoad:
            if (auto* target = FindTabByID(message->GetInt64("tab", 0))) RetryFailedLoad(*target);
            break;
        case kProxyScriptAgain: RetryProxyScriptLoads(); break;
        case kContinueOverHttp:
            if (auto* target = FindTabByID(message->GetInt64("tab", 0))) {
                // The page of a host that has had https (#1016): over https
                // first once more, now with the step back to http.
                if (message->GetBool("offered", false)) {
                    if (!PrepareTabNavigation(*target)) break;
                    LoadIn(*target, std::exchange(target->httpOffer, { }));
                } else ContinueOverHttp(*target, message->GetString("url", ""));
            }
            break;
        case kCheckNetwork: CheckNetworkForErrorPages(); break;
        case summit::kCaptivePortalFound: OpenCaptivePortalTab(); break;
        case kWindowNotice: case kDismissWindowNotice: {
            // Only that notice, if it is still shown (#625).
            if (const char* text = nullptr; message->FindString("if_text", &text) == B_OK && fWindowNotice != text) break;
            // A button of the notice's own answers the application.
            if (BMessage reply; message->what == kDismissWindowNotice && message->FindMessage("reply", &reply) == B_OK)
                be_app->PostMessage(&reply);
            fWindowNotice = message->what == kWindowNotice ? message->GetString("text", "") : "";
            fWindowNoticeButtons.clear();
            BMessage reply;
            for (int32 i = 0; message->what == kWindowNotice && i < 3 && message->FindMessage("reply", i, &reply) == B_OK; ++i)
                fWindowNoticeButtons.emplace_back(message->GetString("button", i, "OK"), reply);
            RefreshNoticeBar();
            break;
        }
        case kBlockingNotice:
            if (const std::string text = message->GetString("text", ""); text != fBlockingNotice) {
                fBlockingNotice = text;
                RefreshNoticeBar();
            }
            break;
        case kDismissSoftwareRenderingNotice:
            fSoftwareRenderingNoticePending = false;
            RefreshNoticeBar();
            break;
        case kBookmarkAllTabs: {
            // A folder named after the day, in Other Bookmarks.
            char name[64] = "Tabs";
            const std::time_t now = std::time(nullptr);
            if (std::tm local; localtime_r(&now, &local)) std::strftime(name, sizeof name, "Tabs %Y-%m-%d %H:%M", &local);
            size_t added = 0;
            fShared->Change([&](Profile& profile) -> uint32 {
                const int64 folder = profile.bookmarks.AddFolder(kOtherBookmarksFolder, name);
                if (!folder) return 0;
                for (const auto& page : fTabs)
                    if (IsBookmarkableURL(page.url) && profile.bookmarks.Add({page.url, page.httpStatus < 400 ? page.title : ""}, folder)) ++added;
                if (!added) profile.bookmarks.Remove(folder);
                return SharedProfile::kBookmarksChanged;
            });
            fStatus->SetText(added ? (std::to_string(added) + " tabs bookmarked in Other Bookmarks › " + name).c_str()
                : "None of these tabs can be bookmarked.");
            break;
        }
        case kSelectTabNumber: {
            // The tabs in the strip (hidden ones are not).
            std::vector<int64> shown;
            for (const auto* candidate : ListedTabs(true)) shown.push_back(candidate->id);
            const int32 number = message->GetInt32("number", 0);
            if (number >= 9 && !shown.empty()) SelectTab(shown.back());
            else if (number >= 1 && size_t(number) <= shown.size()) SelectTab(shown[number - 1]);
            break;
        }
        case kInstallWebApp:
            if (fTor) break;
            if (tab && (tab->url.rfind("https://", 0) == 0 || tab->url.rfind("http://", 0) == 0) && !tab->processExited)
                tab->view->EvaluateJavaScript(kWebAppPageScript, BMessenger(this), kWebAppQuery, true);
            else ShowError("Only web pages can be installed as apps.");
            break;
        case kWebAppInstalled: WebAppInstalled(*message); break;
        case kScrollToTop: case kScrollToBottom:
            // The page, or what scrolls in its place.
            if (tab && tab->view) tab->view->EvaluateJavaScriptIsolated(message->what == kScrollToTop ? kScrollTopScript : kScrollBottomScript,
                BMessenger(), 0, tab->loadGeneration);
            break;
        case kNewSmallWindow: OpenSmallWindow({}); break;
        case kKeepAbove: SetKeptAbove(!fKeptAbove); break;
        case kLookAbove: LookAbove(); break;
        case kAskSearchSuggestions: AskSearchSuggestions(message->GetUInt64("request", 0)); break;
        case kSearchSuggestionsAnswer: SearchSuggestionsCame(*message); break;
        case kSmallWindow:
            if (const char* link = message->GetString("url", nullptr); link && *link) OpenSmallWindow(link);
            else SmallWindowCommand(message->GetString("space", ""));
            break;
        case kSmallWindowSpaces: {
            auto* spaces = new BPopUpMenu("spaces", false, false);
            FillSmallWindowSpaces(spaces);
            spaces->SetAsyncAutoDestruct(true);
            spaces->Go(fOpenInMainButton->ConvertToScreen(fOpenInMainButton->Bounds().LeftBottom()), true, true, true);
            break;
        }
        case kSmallWindowIdle: LookAtSmallWindow(); break;
        case kOpenInBrowser:
            if (tab) {
                RequestNewWindow({ tab->url }, fPrivate, fTor);
                if (!fWebApp.empty() && tab->back) {
                    LoadStarts(*tab, LoadStart::Summit);
                    tab->view->GoBack();
                }
            }
            break;
        case kPasswordChecked: {
            auto* target = FindTabByID(message->GetInt64("tab", 0));
            // The user signed in with a password saved in Summit: the site may
            // add a passkey to the account now (conditional create, #111).
            if (target && message->GetBool("same", false))
                NotePasswordSignIn(message->GetString("origin", ""), message->GetString("username", ""));
            if (!target || message->GetBool("same", false)) break;
            if (const std::string reused = message->GetString("reusedFor", ""); !reused.empty()) {
                // Not offered for saving here: the user is told instead.
                target->notice = "You entered your " + DisplayText(reused, 80) + " password on "
                    + DisplayText(linkprivacy::HostOf(message->GetString("origin", "")), 80)
                    + ", which is not " + DisplayText(reused, 80) + ". If you did not mean to, change your "
                    + DisplayText(reused, 80) + " password now.";
                target->noticeUntil = system_time() + 60 * 1000000LL;
                std::fprintf(stderr, "Summit: a saved password was typed on a look-alike of %s\n", reused.c_str());
                RefreshNoticeBar();
                break;
            }
            target->pendingPassword = Tab::PendingPassword { message->GetString("origin", ""), message->GetString("username", ""),
                message->GetString("password", ""), message->GetBool("update", false) };
            RefreshNoticeBar();
            break;
        }
#ifdef B_WEBKIT_HAS_COPY_IMAGE
        case kCopyImage:
            if (auto* target = FindTabByID(message->GetInt64("tab", 0)); target && target->view) target->view->CopyMenuImage();
            break;
#endif
#ifdef B_WEBKIT_HAS_WHEEL_OBSERVER
        case B_WEBKIT_WHEEL_RESULT: WheelResult(*message); break;
        case kFinishHistorySwipe:
            if (message->GetUInt64("serial", 0) == fSwipeSerial) FinishSwipe(true);
            break;
#endif
        case B_WEBKIT_AUTHENTICATION_REQUESTED: AuthenticationRequested(*message); break;
#ifdef B_WEBKIT_HAS_FORM_RESEND
        case B_WEBKIT_FORM_RESEND_REQUESTED: FormResendRequested(*message); break;
        case kFormResendAnswer: AnswerFormQuestion(message->GetUInt64("identifier", 0), message->GetInt32("which", 0) == 1); break;
#endif
        case kAuthenticationAccounts: AuthenticationAccounts(*message); break;
        case kAuthenticationLate: AuthenticationLate(*message); break;
        case kAuthenticationBehind:
            fAuthenticationLook = false;
            ShowAuthenticationPrompt();
            break;
        case kAuthenticationWaits: ProxyAuthentication(message->GetUInt64("identifier", 0)); break;
        case kAuthenticationAnswer: AuthenticationAnswered(*message); break;
        case kAuthenticationWorked: SaveWorkingSignIns(); break;
        case B_WEBKIT_PASSKEY_REQUESTED: PasskeyRequested(*message); break;
        case kPasskeyAnswer: PasskeyAnswered(*message); break;
        case kPasskeyConditionalChosen: ConditionalPasskeyChosen(*message); break;
        case fingerprint::kEvent: AutofillFingerprintEvent(*message); break;
        case B_WEBKIT_PASSKEYS_CHANGED: PasskeysChanged(*message); break;
        case kKeyStoreAsks: {
            constexpr char kWaiting[] = "The key store waits for your answer; its window may be behind this one.";
            if (message->GetBool("asks", false)) fStatus->SetText(kWaiting);
            else if (!strcmp(fStatus->Text(), kWaiting)) fStatus->SetText("Ready");
            break;
        }
        case kPasswordSaved: {
            const std::string error = message->GetString("error", "");
            if (!error.empty()) ShowError("Could not save the password: " + error);
            else fStatus->SetText("The password was saved.");
            break;
        }
        // AutoFill (#149, BrowserWindowAutoFill.cpp).
        case kAutoFillCardsRead: ShowAutoFillList(*message); break;
        case kAutoFillChosen:
            if (fAutoFill && fAutoFill->serial == message->GetUInt64("serial", 0)) AutoFillChosen(message->GetInt32("index", -1));
            break;
        case kAutoFillAllowed: AutoFillAllowed(*message); break;
        case kCaptureControl: CaptureControl(*message); break;
        case kCaptureIcon: CaptureIconMenu(*message); break;
        case kAutoFillSecretRead: AutoFillSecretRead(*message); break;
        case kAutoFillCardChecked: AutoFillCardChecked(*message); break;
        case kAutoFillBarAnswer: AutoFillBarAnswer(*message); break;
        case kAutoFillSaved: {
            const std::string error = message->GetString("error", "");
            if (!error.empty()) ShowError("Could not save the card: " + error);
            else fStatus->SetText("The card was saved for AutoFill.");
            break;
        }
        case B_WEBKIT_URL_SCHEME_REQUEST:
            if (!std::strncmp(message->GetString("url", ""), "summit-page:", 12)) InternalPageResource(*message);
            else ReaderResource(*message);
            break;
        case B_WEBKIT_URL_SCHEME_REQUEST_STOPPED: break;
        case kExtensionStoreInstall: {
            const auto item = fExtensionsEnabled && tab ? ParseExtensionStoreURL(tab->url) : std::nullopt;
            if (!item) break;
            if (const auto identifier = StoreItemIdentifier(*item); fShared->InstalledExtensions().contains(identifier)) {
                BMessage show(kShowExtensions);
                show.AddString("extension_identifier", identifier.c_str());
                be_app->PostMessage(&show);
                break;
            }
            BMessage request(kExtensionStoreInstall);
            request.AddMessenger("window", BMessenger(this));
            request.AddString("url", tab->url.c_str());
            be_app->PostMessage(&request);
            break;
        }
#endif
        case kOpenBookmark: {
            const char* url = nullptr;
            if (message->FindString("url", &url) != B_OK || !url) break;
            if (IsBookmarkQueryURL(url)) {
                const auto parent = message->GetInt64("query_parent", 0);
                const auto section = message->GetUInt32("query_section", 0);
                if (parent || section) {
                    const auto target = fShared->Read([&](const Profile& profile) {
                        return ResolveBookmarkQueryTarget(profile.bookmarks, profile.history, parent, section);
                    });
                    if (parent && section && target.error.empty() && target.node.url == url) ShowBookmarkQuery(parent, section);
                    else fStatus->SetText("This smart folder has been removed or changed.");
                    break;
                }
                const auto id = fShared->Read([&](const Profile& profile) {
                    const auto* node = profile.bookmarks.Find(message->GetInt64("id", 0));
                    return node && node->url == url ? node->id : int64_t(0);
                });
                if (id) ShowBookmarkQuery(id); else Navigate(url);
                break;
            }
            if (IsBookmarkletURL(url)) {
                // This message is also used by history and tab-strip drops.
                // Only a deliberately saved bookmark may run a script.
                if (fShared->Read([&](const Profile& profile) { return profile.bookmarks.Contains(url); }))
                    RunBookmarklet(url);
                break;
            }
            if (message->GetBool("new_tab", false)) CreateTab(url);
            else {
                // The same message opens history entries and dropped links.
                if (auto* active = ActiveTab(); active && fShared->Read([&](const Profile& profile) { return profile.bookmarks.Contains(url); }))
                    active->nextTransition = 3;
                Navigate(url);
            }
            break;
        }
        case kBookmarkButton: ShowBookmarkMenu(); break;
        case kBookmark: case kAddToBookmarksBar: case kRemoveFromBookmarksBar: case kRemoveBookmark: {
            // From a bookmarks bar menu for that bookmark, otherwise for the current page.
            const char* url = nullptr;
            const std::string target = message->FindString("url", &url) == B_OK && url ? url : tab ? tab->url : "";
            if (!Bookmarkable(target)) break;
            const std::string title = tab && tab->httpStatus < 400 && tab->url == target ? tab->title : "";
            const uint32 what = message->what;
            const char* status = nullptr;
            // Every window hears of the change (ProfileChanged) and redraws its bar and star.
            fShared->Change([&](Profile& profile) -> uint32 {
                auto& bookmarks = profile.bookmarks;
                if (what == kRemoveBookmark) {
                    if (!profile.RemoveBookmark(target)) return 0;
                    status = "Bookmark removed";
                } else if (what == kRemoveFromBookmarksBar) {
                    // Off the bar, into Other Bookmarks.
                    int64 id = 0;
                    for (const auto& child : bookmarks.Bar().children)
                        if (!child.folder && child.url == target) { id = child.id; break; }
                    if (!id || !bookmarks.Move(id, kOtherBookmarksFolder, kBookmarkEnd)) return 0;
                    status = "Moved to Other Bookmarks";
                } else {
                    const bool bar = what == kAddToBookmarksBar;
                    if (bookmarks.Contains(target) && (!bar || bookmarks.OnBar(target))) {
                        status = bar ? "This page is already on the bookmarks bar" : "This page is already bookmarked";
                        return 0;
                    }
                    profile.AddBookmark({target, title}, bar);
                    if (!bookmarks.Contains(target)) { status = "You have reached the bookmark limit."; return 0; }
                    status = bar ? "Added to the bookmarks bar" : "Bookmark saved";
                }
                return SharedProfile::kBookmarksChanged;
            }, BMessenger(this));
            if (status) fStatus->SetText(status);
            break;
        }
        case kBookmarkLink: {
            const char* url = nullptr;
            const char* title = "";
            if (message->FindString("url", &url) != B_OK || !Bookmarkable(url)) break;
            message->FindString("title", &title);
            fShared->Change([&](Profile& profile) -> uint32 {
                if (profile.bookmarks.Contains(url)) return 0;
                profile.AddBookmark({url, title}, false);
                return profile.bookmarks.Contains(url) ? SharedProfile::kBookmarksChanged : 0;
            }, BMessenger(this));
            fStatus->SetText("Bookmark saved");
            break;
        }
        case kToggleBookmarksBar: SetBookmarksBarVisible(!fBookmarksBarVisible); break;
#if SUMMIT_MODERN_WEBKIT
        case kToggleVerticalTabs:
        case kCollapseVerticalTabs: {
            // The sidebar's edge dragged past its minimum sets the state;
            // the toggle and the menu flip it.
            bool collapsed = false;
            const bool set = message->FindBool("collapsed", &collapsed) == B_OK;
            fShared->Change([collapse = message->what == kCollapseVerticalTabs, set, collapsed](Profile& profile) -> uint32 {
                if (collapse) profile.verticalTabsCollapsed = set ? collapsed : !profile.verticalTabsCollapsed;
                else profile.verticalTabs = !profile.verticalTabs;
                return SharedProfile::kSettingsChanged;
            }, BMessenger(this));
            break;
        }
        case kSidebarSide:
            fShared->Change([side = std::string(message->GetString("side", ""))](Profile& profile) -> uint32 {
                profile.sidebarSide = !side.empty() ? side : profile.sidebarSide == "right" ? "left" : "right";
                return SharedProfile::kSettingsChanged;
            }, BMessenger(this));
            break;
        case kVerticalTabsWidth:
            fShared->Change([width = std::clamp(message->GetInt32("width", 0), int32(0), int32(1000))](Profile& profile) -> uint32 {
                if (profile.verticalTabsWidth == width) return 0;
                profile.verticalTabsWidth = width;
                return SharedProfile::kSettingsChanged;
            }, BMessenger(this));
            break;
#endif
        case kEditBookmark: {
            int64 id = message->GetInt64("id", 0);
            if (!id && tab) id = fShared->Read([&](const Profile& profile) {
                const auto* node = profile.bookmarks.FindURL(tab->url);
                return node ? node->id : int64(0);
            });
            OpenBookmarkEditor(id);
            break;
        }
        case kNewBookmarkFolder: OpenNewBookmarkEditor(message->GetInt64("folder", kOtherBookmarksFolder), true); break;
        case kAddBookmarkToFolder: OpenNewBookmarkEditor(kOtherBookmarksFolder, false); break;
        case kBookmarkEdited: BookmarkEdited(*message); break;
        case kDeleteBookmarkNode: DeleteBookmark(message->GetInt64("id", 0), true); break;
        case kDeleteBookmarkReply:
            if (message->GetInt32("which", 0) == 1) DeleteBookmark(message->GetInt64("id", 0), false);
            break;
        case kMoveBookmark: case kDropBookmark: {
            // From the bookmarks bar: one of its buttons, or a page dropped on it.
            const int64 folder = message->GetInt64("folder", kBookmarksBarFolder);
            const size_t index = message->HasInt64("index") ? size_t(std::max<int64>(0, message->GetInt64("index", 0))) : kBookmarkEnd;
            const std::string url = message->GetString("url", "");
            const std::string title = message->GetString("title", "");
            const int64 id = message->GetInt64("id", 0);
            const uint32 what = message->what;
            if (what == kDropBookmark && !Bookmarkable(url)) break;
            const char* status = nullptr;
            fShared->Change([&](Profile& profile) -> uint32 {
                auto& bookmarks = profile.bookmarks;
                int64 moving = id;
                // A page already bookmarked moves to where it was dropped.
                if (what == kDropBookmark)
                    if (const auto* existing = bookmarks.FindURL(url)) moving = existing->id;
                if (moving) return bookmarks.Move(moving, folder, index) ? SharedProfile::kBookmarksChanged : 0;
                if (!bookmarks.Add({url, title.empty() ? url : title}, folder, index, std::time(nullptr))) {
                    status = "You have reached the bookmark limit.";
                    return 0;
                }
                status = "Bookmark saved";
                return SharedProfile::kBookmarksChanged;
            }, BMessenger(this));
            if (status) fStatus->SetText(status);
            break;
        }
        case kOpenBookmarkFolder: {
            const int64 id = message->GetInt64("id", 0);
            const auto urls = fShared->Read([&](const Profile& profile) {
                std::vector<std::string> urls;
                if (const auto* folder = profile.bookmarks.Find(id)) {
                    const auto children = IsBookmarkQueryURL(folder->url)
                        ? QueryBookmarks(folder->url, profile.bookmarks, profile.history, folder->origin).items : folder->children;
                    for (const auto& child : children)
                        if (!child.folder && !child.separator && !IsBookmarkletURL(child.url) && !IsBookmarkQueryURL(child.url) && urls.size() < 50) urls.push_back(child.url);
                } else if (!id) {
                    const char* url = nullptr;
                    for (int32 i = 0; i < 50 && message->FindString("url", i, &url) == B_OK; ++i)
                        if (IsBookmarkableURL(url) && !IsBookmarkletURL(url) && !IsBookmarkQueryURL(url)) urls.push_back(url);
                }
                return urls;
            });
            for (size_t i = 0; i < urls.size(); ++i) CreateTab(urls[i], i == 0);
            break;
        }
        case kImportBookmarks: ShowBookmarkImportWindow(fShared, Frame()); break;
#if SUMMIT_MODERN_WEBKIT
        case kImportFromBrowser: {
            // Cookies go through a page of this window's ordinary store; a
            // private window has none, and the import then says so.
            ShowBrowserImportWindow(fShared, Frame(), [target = BMessenger(this)](const std::function<void(BWebKitView&)>& function) {
                BLooper* looper = nullptr;
                if (!target.LockTarget()) return false;
                target.Target(&looper);
                auto* window = dynamic_cast<BrowserWindow*>(looper);
                auto* page = window ? window->OrdinaryPage() : nullptr;
                if (page) function(*page);
                if (looper) looper->Unlock();
                return page != nullptr;
            });
            break;
        }
#endif
#if SUMMIT_MODERN_WEBKIT
        case kShowFirstRun: {
            // The first-run setup (#647) as a sheet over this window.
            const auto profile = fShared->Read([](const Profile& profile) { return profile; });
            (new FirstRunWindow(this, be_app_messenger, BMessenger(this), profile, message->GetBool("first", false)))->Show();
            break;
        }
#endif
        case kExportBookmarks: ExportBookmarks(); break;
        case kExportBookmarksChosen: ExportBookmarksTo(*message); break;
#if SUMMIT_MODERN_WEBKIT
        case kExportSpaces: ExportSpaces(); break;
        case kExportSpacesChosen: ExportSpacesTo(*message); break;
#endif
        case kFileWorkDone:
            if (const char* error = message->GetString("error", nullptr)) {
#if SUMMIT_MODERN_WEBKIT
                if (auto* tab = ActiveTab()) ShowTabStatus(*tab); // no longer "Exporting…"
#endif
                ShowError(error);
            } else {
                fStatus->SetText(message->GetString("text", ""));
#if SUMMIT_MODERN_WEBKIT
                // The page's own status does not cover it at once.
                if (auto* tab = ActiveTab(); tab && (tab->notice.empty() || tab->noticeUntil < system_time())) {
                    tab->notice = message->GetString("text", "");
                    tab->noticeUntil = system_time() + 10 * 1000000LL;
                    ShowTabStatus(*tab);
                }
#endif
            }
            break;
        case kClearHistory: {
            auto* alert = LossAlert("Clear history", ClearHistoryQuestion().c_str(), "Clear history");
            alert->Go(new BInvoker(new BMessage(kClearHistoryReply), this));
            break;
        }
#if SUMMIT_MODERN_WEBKIT
        case kCertificateDecision: CertificateDecision(*message); break;
#endif
        case kClearHistoryReply:
            if (message->GetInt32("which", 0) != 1) break;
            // Form history goes with it (#149), as Firefox's and Safari's do.
            fShared->ClearForms(0);
            fShared->ClearHistory(BMessenger(this));
            fStatus->SetText("History cleared");
            break;
        case kShowPreferences: {
            // A section of it ("tab"), if named.
            BMessage show(kShowPreferences);
            if (const char* section = nullptr; message->FindString("tab", &section) == B_OK) show.AddString("tab", section);
            be_app->PostMessage(&show);
            break;
        }
#if SUMMIT_MODERN_WEBKIT
        // Containers (#634, #635).
        case kNewTemporaryContainer:
            if (!message->HasMessenger("reply") && !fPrivate) {
                BMessage ask(*message);
                ask.AddMessenger("reply", BMessenger(this));
                be_app->PostMessage(&ask);
            }
            break;
        case kNewTabMenu: ShowNewTabMenu(*message); break;
        case kReopenInContainer: ReopenInContainer(message->GetInt64("id", 0), message->GetUInt32("container", 0)); break;
        case kAlwaysOpenSiteIn: AlwaysOpenSiteIn(message->GetInt64("id", 0), message->GetUInt32("container", 0)); break;
        case kRouteToContainer: RouteToContainer(*message); break;
        case kPersonNavigates: {
            BMessenger view;
            if (auto* tab = message->FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr) tab->byForgetting.Starts(true);
            break;
        }
        case kExpireClosedTemporaryTabs: ExpireClosedTemporaryTabs(); break;
#endif
#if SUMMIT_MODERN_WEBKIT
        case kCheckForUpdates: be_app->PostMessage(kCheckForUpdates); break;
#endif
        case kPreferencesUseCurrentPage:
            // From the application's Preferences window, for the front window's page.
            if (tab && Bookmarkable(tab->url)) {
                const std::string url = tab->url;
                fShared->Change([&](Profile& profile) -> uint32 {
                    if (profile.homeURL == url) return 0;
                    profile.homeURL = url;
                    return SharedProfile::kSettingsChanged;
                }, BMessenger(this));
            } else fStatus->SetText("This page cannot be used as the home page.");
            break;
        case kProfileChanged: ProfileChanged(*message); break;
#if SUMMIT_MODERN_WEBKIT
        case kFindReplace: case kCloseFindReplace: case kReplaceEdited: case kReplaceNext: case kReplacePrevious: case kReplaceOne:
        case kReplaceAll: case kReplaceUndo: case kReplaceContinue: case kReplaceAnswer:
            FindReplaceCommand(*message);
            break;
        case kFindSelection: case kJumpToSelection: SelectionCommand(message->what); break;
        case kEmailPage: EmailPageAddress(); break;
        case kToggleDarkPages: case kToggleDarkSite: DarkPagesCommand(message->what); break;
        case kDarkPagesLearned: RefreshDarkPages(); break;
        case kToggleAutoPip: ToggleAutoPictureInPictureSite(); break;
        case kCaptureVisible: case kCapturePage: case kCaptureArea: case kCaptureCancel: case kCaptureContinue:
        case kCaptureTaken: case kCaptureAnswer: case kCaptureSaved:
            CaptureMessage(*message);
            break;
        case kSearchSelection: SearchSelection(message->GetString("text", "")); break;
#endif
        case kFind:
#if SUMMIT_MODERN_WEBKIT
            if (ReplaceBarShown()) fReplace.view->Hide();
            PageToolsLeavePage();
#endif
            if (!ActiveTab()) break;
            if (fFindBar->IsHidden(fFindBar)) fFindBar->Show(); fFindText->MakeFocus(); fFindText->TextView()->SelectAll(); break;
        case kCloseFind:
            if (!fFindBar->IsHidden(fFindBar)) fFindBar->Hide();
            if (tab) {
#if SUMMIT_MODERN_WEBKIT
                tab->view->HideFindUI();
                fStatus->SetText(tab->loading ? "Loading…" : "Ready");
#endif
                FocusShown(*tab);
            }
            break;
        case kFindNext: case kFindPrevious:
            if (tab) {
                tab->view->FindString(fFindText->Text(), message->what == kFindNext);
#if SUMMIT_MODERN_WEBKIT
                fStatus->SetText(*fFindText->Text() ? "Searching…" : "Ready");
#endif
            }
            break;
        case kZoomIn: ChangeZoom(1); break;
        case kZoomOut: ChangeZoom(-1); break;
        case kZoomReset: ChangeZoom(0); break;
        case kSaveSession:
            fSaveTimer.reset();
            SaveSession();
#if SUMMIT_MODERN_WEBKIT
            ReportOpenSites();
#endif
#if SUMMIT_MODERN_WEBKIT
            // Checked with each session save (shortly after the window's
            // messages): pages of a window whose daemon is gone draw through
            // app_server again.
            if (!fDirectDaemonLostHandled && DirectDaemonLost()) {
                fDirectDaemonLostHandled = true;
                std::fprintf(stderr, "Summit: the window's direct daemon is gone; pages draw through app_server\n");
                BWebKitView::WindowDirectConnected(this, nullptr);
            }
#endif
            break;
        case kNextTab: case kPreviousTab:
            // The next tab in the strip: hidden ones are passed over.
            if (const auto shown = ListedTabs(true); shown.size() > 1)
                for (size_t i = 0; i < shown.size(); ++i) if (shown[i]->id == fSelected) {
                    SelectTab(shown[(i + (message->what == kNextTab ? 1 : shown.size() - 1)) % shown.size()]->id);
                    break;
                }
            break;
        case kReopenTab:
            if (const auto last = LastClosedTab(); last != fClosedTabs.rend()) {
                auto closed = std::move(*last);
                fClosedTabs.erase(std::next(last).base());
                const auto& page = closed.page;
#if SUMMIT_MODERN_WEBKIT
                ForgetClosedSessionTab(page.url, closed.container);
                fRestoringState = page.sessionState;
                // In its container (#634).
                if (GoneContainer(closed.container)) break;
                const int64 before = fNextID;
                CreateTab(page.url, true, nullptr, -1, 0, 0, 0, closed.container);
                RestoreCreatedTab(before, page, closed.index);
                // From behind a locked space to its own.
                if (!fSelected && fNextID != before) SelectTab(fNextID - 1);
                // Undo Tab Change knows it as the tab it was.
                if (closed.id && fNextID != before) fReopenedTabs[closed.id] = fNextID - 1;
#else
                CreateTab(page.url);
#endif
            }
#if SUMMIT_MODERN_WEBKIT
            else ReopenProfileTab();
#endif
            break;
        case kOpenFile:
            if (!fOpenPanel) {
                BMessenger target(this);
                fOpenPanel = std::make_unique<BFilePanel>(B_OPEN_PANEL, &target);
            }
            fOpenPanel->Show(); break;
        case B_SIMPLE_DATA:
            // Files and links dropped on the toolbar (a page and the tab strip
            // take their own drops) open in new tabs, as in other browsers.
#if SUMMIT_MODERN_WEBKIT
            if (message->WasDropped() && DropItems(*message, 0)) break;
#else
            if (message->WasDropped() && message->HasRef("refs")) {
                message->what = B_REFS_RECEIVED;
                PostMessage(message);
                break;
            }
#endif
            BrowserWindowBase::MessageReceived(message);
            break;
        case B_REFS_RECEIVED: {
            entry_ref ref;
            for (int32 i = 0; message->FindRef("refs", i, &ref) == B_OK; ++i)
                if (const auto url = RefURL(ref); !url.empty()) {
#if SUMMIT_MODERN_WEBKIT
                    if (GoToOpenTab(url, 0)) continue;
#endif
                    CreateTab(url);
                }
            break;
        }
#if SUMMIT_MODERN_WEBKIT
        case kToggleDownloadsPanel:
            // The menu (Command+J) goes into a panel that opened by itself;
            // its button closes it.
            if (fDownloadsPanelByItself && fDownloadsPanel.IsValid() && !message->HasInt32("be:value")) {
                fDownloadsPanelByItself = false;
                fDownloadsPanel.SendMessage(kDownloadsPanelStay);
            } else ToggleDownloadsPanel();
            break;
        case kDownloadsPanelClosed: {
            BMessenger panel;
            if (message->FindMessenger("panel", &panel) != B_OK || panel != fDownloadsPanel) break;
            fDownloadsPanel = {};
            if (message->GetBool("deactivated", false)) fDownloadsPanelClosedAt = system_time();
            break;
        }
        case kDownloadsChanged: RefreshDownloadsButton(); break;
        case kDownloadRetry: {
            const char* url = nullptr;
            auto* active = ActiveTab();
            if (message->FindString("url", &url) != B_OK || !url || !*url || !active || !active->view) break;
            const uint64 before = message->GetUInt64("identifier", 0);
            // Only in the session it began in: a tab's page that is in
            // another one is not asked for it.
            if (const auto entry = DownloadList::Default().Find(before)) {
                const auto session = entry->privateBrowsing || entry->tor ? entry->session.lock() : fPrivate ? nullptr : ContainerContext(entry->container);
                if (!session) {
                    fStatus->SetText(entry->tor ? "The download was not started: its Tor session has ended"
                        : entry->privateBrowsing || fPrivate ? "The download was not started: its private session has ended"
                        : "The download was not started: its container has been removed");
                    break;
                }
                if (session != TabContext(*active)) {
                    BMessage again(kDownloadResume);
                    again.AddUInt64("identifier", before);
                    again.AddMessenger("window", BMessenger(this));
                    be_app->PostMessage(&again);
                    break;
                }
            }
            active->releasedDownloads.insert(url); // The person's own: not held as an automatic one.
            active->view->DownloadURL(url);
            if (before) DownloadList::Default().Remove(before);
            break;
        }
        case kStoreItemResolved: StoreItemResolved(*message); break;
#endif
        case kShowDownloads: {
            BPath path;
            std::string error;
#if SUMMIT_MODERN_WEBKIT
            const bool found = FindDownloads(*fShared, path, error);
#else
            const bool found = FindDownloads(path, error);
#endif
            if (!found) { ShowError(error); break; }
            entry_ref ref;
            status_t status = get_ref_for_path(path.Path(), &ref);
            if (status == B_OK) status = be_roster->Launch(&ref);
            // Tracker receives the folder reference even when it is already running.
            if (status != B_OK && status != B_ALREADY_RUNNING)
                ShowError("Could not open Downloads: " + std::string(std::strerror(status)));
            break;
        }
#if !SUMMIT_MODERN_WEBKIT
        case B_DOWNLOAD_ADDED: {
            BWebDownload* download = nullptr;
            if (message->FindPointer("download", reinterpret_cast<void**>(&download)) != B_OK || !download) break;
            BPath path;
            std::string error;
            if (!FindDownloads(path, error)) {
                download->Cancel();
                ShowError(error);
                break;
            }
            fDownloads.push_back(download);
            download->SetProgressListener(BMessenger(this));
            download->Start(path);
            fStatus->SetText("Downloading…"); break;
        }
        case B_DOWNLOAD_PROGRESS: {
            int64 current = 0; message->FindInt64("current size", &current);
            std::string status = "Downloaded " + std::to_string(current / 1024) + " KiB";
            fStatus->SetText(status.c_str()); break;
        }
        case B_DOWNLOAD_REMOVED: {
            BWebDownload* download = nullptr;
            message->FindPointer("download", reinterpret_cast<void**>(&download));
            fDownloads.erase(std::remove(fDownloads.begin(), fDownloads.end(), download), fDownloads.end());
            int32 status = -1;
            if (message->FindInt32("status", &status) != B_OK) status = -1;
            switch (status) {
                case B_DOWNLOAD_FINISHED: fStatus->SetText("Download complete — open Downloads to view the file"); break;
                case B_DOWNLOAD_FAILED: fStatus->SetText("Download failed"); break;
                case B_DOWNLOAD_BLOCKED: fStatus->SetText("Download blocked"); break;
                case B_DOWNLOAD_CANNOT_SHOW_URL: fStatus->SetText("This address could not be downloaded"); break;
                default: fStatus->SetText("Download ended — open Downloads to view the file"); break;
            }
            message->SendReply(B_REPLY); break;
        }
#else
        case B_WEBKIT_DOWNLOAD_STARTED: {
            uint64 identifier = 0;
            if (message->FindUInt64("identifier", &identifier) != B_OK || !identifier) break;
            // A download is its page's context's: a container's or an
            // off-the-record visit's (#345) is stopped there.
            BMessenger downloadView;
            const Tab* downloadTab = message->FindMessenger("view", &downloadView) == B_OK ? FindTab(downloadView) : nullptr;
            const auto downloadContext = downloadTab ? TabContext(*downloadTab) : fWebKitContext;
            auto cancelDownload = [&] { if (downloadContext) downloadContext->CancelDownload(identifier); };
            // #415: an http download that an https page started is stopped
            // (Chrome and Firefox block these "mixed downloads"); the
            // notice offers it again.
            if (BMessenger view; message->FindMessenger("view", &view) == B_OK) {
                const std::string url = message->GetString("url", "");
                auto* tab = FindTab(view);
                if (tab && InsecurePage(url) && tab->url.starts_with("https://")
                    && std::exchange(tab->insecureDownloadAllowed, {}) != url) {
                    cancelDownload();
                    tab->insecureDownloadURL = url;
                    tab->insecureDownloadName = message->GetString("filename", "");
                    if (tab->insecureDownloadName.empty()) tab->insecureDownloadName = "a file";
                    std::fprintf(stderr, "Summit: insecure download from a secure page stopped\n");
                    if (tab->id == fSelected) RefreshNoticeBar();
                    break;
                }
            }
            // A download from a listed site (#435): stopped, as Chrome's
            // Safe Browsing stops one.
            if (const std::string url = message->GetString("url", ""); !url.empty()) {
                BMessenger view;
                Tab* tab = message->FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
                if (!tab) tab = ActiveTab();
                const auto threat = SafeBrowsingService::Shared().Check(url, tab ? KindOf(*tab) : BrowsingKindOf(fPrivate, fTor));
                if (threat != safebrowsing::Threat::None) {
                    cancelDownload();
                    if (!Unrecorded(tab)) PrivacyStatsService::Shared().RecordDangerousBlocked();
                    if (tab) {
                        tab->notice = "Summit stopped a download from " + DisplayText(linkprivacy::HostOf(url), 80)
                            + (threat == safebrowsing::Threat::Malware ? ", a site known to spread malware." : ", a site known for phishing.");
                        tab->noticeUntil = system_time() + 15 * 1000000LL;
                        if (tab->id == fSelected) ShowTabStatus(*tab);
                    }
                    std::fprintf(stderr, "Summit: download from a listed site stopped\n");
                    break;
                }
            }
            // Automatic downloads (#436): a page's second download without a
            // click or key press in between waits for the user, as Chrome's
            // "download multiple files" question.
            if (BMessenger view; message->FindMessenger("view", &view) == B_OK && !fSaveAsTargets.contains(message->GetString("url", ""))) {
                if (auto* tab = FindTab(view)) {
                    const std::string url = message->GetString("url", "");
                    const std::string site = linkprivacy::HostOf(tab->url);
                    const bool released = tab->releasedDownloads.erase(url) > 0;
                    if (!released && tab->downloadsSinceInput >= 1 && !fAutomaticDownloadsAllowed.contains(site)) {
                        cancelDownload();
                        if (fHeldDownloads.size() < 1000) fHeldDownloads.insert(identifier);
                        if (!fAutomaticDownloadsBlocked.contains(site) && tab->heldDownloads.size() < 20) tab->heldDownloads.push_back(url);
                        std::fprintf(stderr, "Summit: automatic download held (%zu waiting)\n", tab->heldDownloads.size());
                        if (tab->id == fSelected) RefreshNoticeBar();
                        break;
                    }
                    ++tab->downloadsSinceInput;
                    if (!Unrecorded(*tab) && fShared->Read([](const Profile& profile) { return profile.recordDownloadOrigin; }))
                        fDownloadPages[identifier] = tab->url;
                    // An off-the-record visit's download (#345) is a private
                    // one: listed in private windows only, never in History.
                    if (tab->offTheRecord) {
                        tab->notice = "Downloading. Off-the-record downloads are not listed in Downloads.";
                        tab->noticeUntil = system_time() + 10 * 1000000LL;
                        if (tab->id == fSelected) ShowTabStatus(*tab);
                    }
                }
            }
            fDownloads.insert(identifier);
            // A tab downloading stays loaded while Energy Saver saves (#626).
            if (downloadTab) fDownloadTabs[identifier] = downloadTab->id;
            if (const char* url = nullptr; message->FindString("url", &url) == B_OK)
                if (auto target = fSaveAsTargets.find(url); target != fSaveAsTargets.end()) {
                    fSaveAsDownloads[identifier] = target->second;
                    fSaveAsTargets.erase(target);
                }
            // A download manager extension turned this off (downloads.setUiOptions).
            if (fShared->DownloadUIHidden()) break;
            fStatus->SetText("Downloading…");
            // As in Firefox, a download started here shows the panel; not when
            // the question where to save it comes first.
            if (fShared->Read([](const Profile& profile) { return profile.askDownloadPlace; })) break;
            if (IsActive() && !fDownloadsPanel.IsValid() && fDownloadsButton
                && !fDownloadsButton->IsHidden(fDownloadsButton))
                ToggleDownloadsPanel(true);
            break;
        }
        case B_WEBKIT_DOWNLOAD_PROGRESS: {
            if (fShared->DownloadUIHidden()) break;
            uint64 current = 0;
            message->FindUInt64("current_size", &current);
            std::string status = "Downloaded " + std::to_string(current / 1024) + " KiB";
            // A resumed download whose server sent the whole file again.
            if (message->GetBool("restarted", false))
                status = "The server could not resume the download, so it started over — " + status;
            fStatus->SetText(status.c_str());
            break;
        }
        case B_WEBKIT_DOWNLOAD_FINISHED: {
            uint64 identifier = 0;
            uint32 result = B_WEBKIT_DOWNLOAD_FAILED;
            if (message->FindUInt64("identifier", &identifier) != B_OK || !identifier) break;
            fDownloads.erase(identifier);
            fDownloadTabs.erase(identifier);
            message->FindUInt32("result", &result);
            // A held download (#436) that was quicker than its cancel (a
            // page's blob: or data: file is there at once): its file goes,
            // and so does its entry; Allow downloads it again.
            if (fHeldDownloads.erase(identifier)) {
                if (result != B_WEBKIT_DOWNLOAD_PAUSED) {
                    if (const char* path = message->GetString("path", nullptr); path && *path && result == B_WEBKIT_DOWNLOAD_SUCCEEDED) {
                        std::error_code error;
                        std::filesystem::remove(path, error);
                        // Allow saves it under the page's name again.
                        if (const char* url = message->GetString("url", nullptr); url && *url && fHeldDownloadPaths.size() < 100)
                            fHeldDownloadPaths[url] = path;
                    }
                    if (auto entry = DownloadList::Default().FindByEngine(identifier)) DownloadList::Default().Remove(entry->identifier);
                }
                fDownloadPages.erase(identifier);
                break;
            }
            if (auto page = fDownloadPages.find(identifier); page != fDownloadPages.end()) {
                if (result == B_WEBKIT_DOWNLOAD_SUCCEEDED) RecordDownloadOrigin(*message, page->second);
                if (result != B_WEBKIT_DOWNLOAD_PAUSED) fDownloadPages.erase(page);
            }
            if (fSaveAsDownloads.contains(identifier)) DownloadFinishedForSave(*message);
            else if (fShared->DownloadUIHidden()) break;
            else if (result == B_WEBKIT_DOWNLOAD_SUCCEEDED)
                fStatus->SetText("Download complete — open Downloads to view the file");
            else if (result == B_WEBKIT_DOWNLOAD_CANCELLED)
                fStatus->SetText("Download cancelled");
            else if (result == B_WEBKIT_DOWNLOAD_PAUSED)
                fStatus->SetText("Download paused — resume it in the downloads panel");
            else {
                const char* description = nullptr;
                message->FindString("error_description", &description);
                std::string status = "Download failed";
                if (description && *description) status += ": " + std::string(description);
                fStatus->SetText(status.c_str());
            }
            break;
        }
        case B_WEBKIT_SCHEME_OPEN_REQUESTED:
        case B_WEBKIT_SCHEME_REGISTRATION: {
            BMessenger view;
            if (message->FindMessenger("view", &view) != B_OK) break;
            auto* tab = FindTab(view);
            if (!tab || tab != ActiveTab()) break;
            const std::string source = message->GetString("source_url", "");
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED && message->GetBool("main_frame", true)
                && BookmarkPageRequest(*tab, source, message->GetString("url", "")))
                break;
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED && message->GetBool("main_frame", true)
                && ReadingListPageRequest(*tab, source, message->GetString("url", "")))
                break;
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED && message->GetBool("main_frame", true)
                && PrivacyPageRequest(*tab, source, message->GetString("url", "")))
                break;
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED && message->GetBool("main_frame", true)
                && FeedsPageRequest(*tab, source, message->GetString("url", "")))
                break;
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED && message->GetBool("main_frame", true)
                && ArchivePageRequest(*tab, source, message->GetString("url", "")))
                break;
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED && message->GetBool("main_frame", true)
                && TorPageRequest(*tab, source, message->GetString("url", "")))
                break;
            // An app link's own checks are in SchemeOpenRequested: a redirect
            // reports the page it left as committed_url.
            if (source != tab->url && message->what != B_WEBKIT_SCHEME_OPEN_REQUESTED) break;
            if (message->what == B_WEBKIT_SCHEME_OPEN_REQUESTED) {
                SchemeOpenRequested(*message, *tab);
                break;
            }
            // An off-the-record visit's site registers nothing (#345).
            if (tab->offTheRecord) break;
            fProtocolHandlers->Register(message->GetString("scheme", ""), message->GetString("url", ""),
                message->GetBool("remove", false), tab->id, source);
            break;
        }
        case B_WEBKIT_FULLSCREEN_REQUESTED: FullScreenRequested(*message); break;
        case B_WEBKIT_WEBAUTHN_UNHANDLED: {
            // The page asked for a passkey, no extension answered, and
            // Summit could not (its passkeys turned off with
            // SUMMIT_PLATFORM_PASSKEYS=0, security keys with
            // SUMMIT_SECURITY_KEYS=0, or neither suits the request), so the
            // page saw an error.
            BMessenger messenger;
            if (message->FindMessenger("view", &messenger) != B_OK) break;
            auto* tab = FindTab(messenger);
            if (!tab || tab->id != fSelected) break;
            std::string notice = message->GetBool("create", false)
                ? "This page tried to create a passkey, but neither Summit nor a password manager could."
                : "This page asked for a passkey, but neither Summit nor a password manager answered.";
            notice += " An extension such as 1Password provides its own passkeys";
            notice += fPrivate ? ", and must be allowed in private windows (Extensions)." : ".";
            // Shown for a while: the page's own reaction (a title or a reload)
            // would otherwise put "Ready" back at once.
            tab->notice = notice;
            tab->noticeUntil = system_time() + 30 * 1000000LL;
            ShowTabStatus(*tab);
            std::fprintf(stderr, "Summit: %s\n", notice.c_str());
            break;
        }
        case 'fsra': {
            BMessenger messenger;
            if (message->FindMessenger("view", &messenger) == B_OK)
                if (auto* tab = FindTab(messenger))
                    tab->view->CompleteFullScreenRequest(message->GetUInt64("request", 0), true);
            break;
        }
        case 'fsnh':
            if (message->GetInt32("serial", 0) != fFullScreenNoticeSerial) break;
            // Also Compact and Focus Mode's background tab notice (#630).
            if (!fFullScreenNotice->IsHidden(fFullScreenNotice))
                fFullScreenNotice->Hide();
            break;
        case kKeepScreenAwake:
            KeepScreenAwake();
            break;
        case B_WEBKIT_STATE_CHANGED: case B_WEBKIT_PROCESS_EXITED:
            WebKitStateChanged(*message);
            // A page that started capturing draws even when covered (#619).
            if (fOccluded || fCoveredByOthers.load()) UpdateCoverage();
            // A tab opened behind starts its wait; one that stopped playing
            // sound or loading may freeze (#617).
            UpdateTabFreezing();
            break;
        case B_WEBKIT_FIND_RESULT:
            WebKitFindResult(*message);
            break;
        case B_WEBKIT_ICON_LOADED:
            IconLoaded(*message);
            break;
        case B_WEBKIT_CONTEXT_MENU: ShowPageContextMenu(*message); break;
        case B_WEBKIT_CONTEXT_MENU_EXTENSIONS: RefreshPageMenuExtensions(*message); break;
        case kPageMenuOpened: PageMenuOpened(*message); break;
        case kPageMenuClosed: PageMenuClosed(*message); break;
        case B_WEBKIT_NEW_PAGE_REQUESTED: NewPageRequested(*message); break;
#if B_WEBKIT_HAS_PAGE_NOTICES
        case B_WEBKIT_PAGE_NOTICE: PageNotice(*message); break;
#ifdef B_WEBKIT_HAS_FILES_NOT_TAKEN
        case B_WEBKIT_FILES_NOT_TAKEN: OpenFilesNotTaken(*message); break;
#endif
#endif
        case B_WEBKIT_LINK_OPEN_REQUESTED: LinkOpenRequested(*message); break;
        case B_WEBKIT_LINK_HOVERED: LinkHovered(*message); break;
        case kPreviewLink: {
            auto* source = FindTabByID(message->GetInt64("source", 0));
            if (!source) break;
            const auto target = PreviewTarget(*source, message->GetString("url", ""));
            if (!target.empty()) CreateTab(target, true, nullptr, -1, 0, 0, 0, source->container, false, source->id);
            break;
        }
        case kCloseLinkPreview: case kKeepLinkPreview:
            FinishLinkPreview(message->GetInt64("page", 0), message->what == kKeepLinkPreview);
            break;
        case kOpenLink: case kOpenLinkInNewTab: case kOpenLinkInNewWindow: case kOpenLinkInNewPrivateWindow: case kOpenLinkInNewTorWindow:
        case kDownloadLink: case kSaveLinkAs: case kSearchFor: {
            const char* url = nullptr;
            if (message->FindString("url", &url) != B_OK || !*url) break;
            if (message->what == kOpenLink) Navigate(url);
            // A link opens in the container of the page it is on, or the one chosen.
            else if (message->what == kOpenLinkInNewTab) {
                // A link of an off-the-record visit's site stays in the visit (#345).
                if (tab && tab->offTheRecord && !message->HasUInt32("container") && requestotr::OnSite(url, tab->offTheRecord->site))
                    fNewTabVisit = tab->offTheRecord;
                if (OpenInMainWindow(url, true, message->GetUInt32("container", tab ? tab->container : 0))) break;
                const int64 openerID = tab ? tab->id : 0, before = fNextID;
                CreateTab(url, false, nullptr, BackgroundTabIndex(), 0, 0, 0, message->GetUInt32("container", tab ? tab->container : 0));
                NoteOpener(before, openerID);
            }
            else if (message->what == kOpenLinkInNewWindow) RequestNewWindow({ url }, fPrivate, fTor);
            else if (message->what == kOpenLinkInNewPrivateWindow) RequestNewWindow({ url }, true);
            else if (message->what == kOpenLinkInNewTorWindow) RequestNewWindow({ url }, true, true);
            // Selected text is searched for even when it looks like an address.
#if SUMMIT_MODERN_WEBKIT
            else if (message->what == kSearchFor) SearchSelection(url);
#else
            else if (message->what == kSearchFor) CreateTab(SearchURL(url), true, nullptr, BackgroundTabIndex());
#endif
            else if (message->what == kDownloadLink) {
                if (tab) tab->view->DownloadURL(url);
                fStatus->SetText("Downloading…");
            } else SaveLinkAs(url, message->GetString("filename", ""));
            break;
        }
        case kSaveLinkAsChosen: {
            // The save panel's answer: a folder and a name for fSavePanelURL.
            entry_ref directory;
            const char* name = nullptr;
            if (message->FindRef("directory", &directory) != B_OK || message->FindString("name", &name) != B_OK
                || fSavePanelURL.empty() || !tab || !tab->view) break;
            BPath path(&directory);
            if (path.InitCheck() != B_OK || path.Append(name) != B_OK) break;
#if SUMMIT_MODERN_WEBKIT
            // Another tab may be in front by now: only one of the same session.
            if (const auto session = fSavePanelSession.lock(); !session || session != TabContext(*tab)) {
                fStatus->SetText("Not saved: the link's tab is no longer open. Open it and save the link again.");
                fSavePanelURL.clear();
                break;
            }
#endif
            fSaveAsTargets[fSavePanelURL] = path.Path();
            tab->view->DownloadURL(fSavePanelURL.c_str());
            fStatus->SetText(("Saving " + std::string(name) + "…").c_str());
            fSavePanelURL.clear();
            break;
        }
        case kExtensionMenuItem:
            BWebKitView::PerformContextMenuExtensionItem(message->GetUInt64("token", 0));
            break;
        case kShowDeveloperTools: ShowDeveloperTools(message->GetString("panel", nullptr), message); break;
        case kViewPageSource: ShowPageSource(); break;
        case kDeveloperToolsClosed: {
            BMessenger window;
            if (message->FindMessenger("window", &window) != B_OK) break;
            for (auto& open : fTabs)
                if (open.devTools == window) {
                    open.devTools = BMessenger();
                    open.devToolsDocked = false;
                }
            PlaceDockedDeveloperTools();
            break;
        }
        case kDockDeveloperTools: {
            const int64 id = message->GetInt64("tab", -1);
            const bool docked = message->GetBool("docked", false);
            for (auto& open : fTabs) {
                if (open.id != id || !open.devTools.IsValid()) continue;
                open.devToolsDocked = docked;
                open.devToolsDockSide = message->GetInt32("side", 0) == 1 ? 1 : 0;
                // A window let go is told so; a docked one where it goes.
                if (!docked) {
                    BMessage place(kDeveloperToolsDock);
                    place.AddBool("docked", false);
                    open.devTools.SendMessage(&place);
                }
            }
            PlaceDockedDeveloperTools();
            break;
        }
        case kDockSlotChanged: PlaceDockedDeveloperTools(); break;
        case kCopyCleanLink: {
            const Tab* tab = ActiveTab();
            if (tab && (tab->url.starts_with("https://") || tab->url.starts_with("http://")))
                CopyToClipboard(LinkPrivacyService::Shared().CleanForSharing(tab->url));
            break;
        }
        case kCopyAddress: case kCopyMarkdown: CopyPageLink(message->what); break;
        case kCopyLinkWithHighlight: CopyLinkWithHighlight(); break;
#if SUMMIT_MODERN_WEBKIT
        case kTrackChanges: TrackChanges(FindTabByID(message->GetInt64("tab", 0)), message->GetBool("track", true)); break;
        case kPageWatch: PageWatchAction(*message); break;
        case kSinceLastVisitStatus: fStatus->SetText(message->GetString("text", "")); break;
#endif
        case kForgetSiteFromTab: {
            const Tab* tab = FindTabByID(message->GetInt64("id", 0));
            if (tab) AskToForgetSite(ShieldSite(*tab));
            break;
        }
        case kCopyText: {
            const char* text = nullptr;
            if (message->FindString("text", &text) != B_OK || !be_clipboard->Lock()) break;
            be_clipboard->Clear();
            if (BMessage* clip = be_clipboard->Data())
                clip->AddData("text/plain", B_MIME_TYPE, text, std::strlen(text));
            be_clipboard->Commit();
            be_clipboard->Unlock();
            break;
        }
#endif
        case B_ABOUT_REQUESTED: {
#if SUMMIT_MODERN_WEBKIT
            // The packages (and commit) say which build this is.
            std::string info = "Summit — a web browser for air/OS and Haiku\nBuilt for " SUMMIT_TARGET_NAME " ("
                + std::string(PackageArchitecture()) + ")\n\n" + BuildDescription()
                + "\n\nWebKit " + std::string(BWebKitVersion()) + "\nHaiku port " + BWebKitPortVersion()
                // The licences of the blocking lists Summit carries (#320).
                + "\n\n" + ContentBlockerLicences();
#else
            std::string info = "Summit — a web browser for air/OS and Haiku\nBuilt for " SUMMIT_TARGET_NAME
                "\nDevelopment build\n\nWebKit "
                + std::string(WebKitInfo::WebKitVersion().String()) + "\nHaiku port "
                + WebKitInfo::HaikuWebKitVersion().String();
#endif
            (new BAlert("About Summit", info.c_str(), "OK"))->Go(nullptr); break;
        }
#if SUMMIT_MODERN_WEBKIT && defined(B_WEBKIT_HAS_FORCE_PASTE)
        case B_WEBKIT_FORCE_PASTE:
            // The clipboard's text goes to the page as typing: no paste
            // event for it to cancel (#638). Elsewhere it is a plain paste.
            if (tab && (CurrentFocus() == tab->view || message->GetBool("page", false)))
                tab->view->ExecuteEditCommand(B_WEBKIT_FORCE_PASTE);
            else if (CurrentFocus()) PostMessage(B_PASTE, CurrentFocus());
            break;
#endif
        case B_CUT: case B_COPY: case B_PASTE: case B_SELECT_ALL: case B_UNDO: case B_REDO:
#if SUMMIT_MODERN_WEBKIT
            // With no text field in use, the strip's last change (#724).
            if ((message->what == B_UNDO || message->what == B_REDO) && !message->GetBool("page", false) && UndoKeyForTabs(message->what)) break;
            if (tab && (CurrentFocus() == tab->view || message->GetBool("page", false))) {
                tab->view->ExecuteEditCommand(message->what);
                break;
            }
#endif
            if (CurrentFocus()) PostMessage(message, CurrentFocus());
            break;
#if SUMMIT_MODERN_WEBKIT
        case kRemoteControlChanged: ShowRemoteControl(); break;
        case kAgentTabsChanged: AgentTabsChanged(); break;
        case kCloseAgentTabs: CloseAgentTabs(*message); break;
        case kStopMcpClient:
            // Stop in the toolbar (#648): the clients driving the selected tab
            // lose their sessions and the tabs they opened.
            if (!mcp::Clients::Shared().StopTab(std::to_string(fKey) + "." + std::to_string(fSelected), mcp::SteadySeconds()))
                mcp::Clients::Shared().End(message->GetString("session", ""), true);
            break;
        case kMcpRequest: {
            if (!McpRequestFromSummit(*message)) break;
            if (McpIsolated(message)) break;
            // MCP tools read and screenshot the drawn pages (#619).
            fLastMcpRequest = system_time();
            if (fOccluded) UpdateCoverage();
            BMessage reply(B_REPLY);
            reply.AddString("reply", McpRequest(message->GetString("request", "{}")).c_str());
            message->SendReply(&reply);
            break;
        }
#endif
        case kSimulateScroll: {
            BMessage reply(B_REPLY);
            SimulateScroll(*message, reply);
            message->SendReply(&reply);
            break;
        }
        case kFrameStats: {
            BMessage reply(B_REPLY);
#if SUMMIT_MODERN_WEBKIT
            if (tab) {
                if (auto* statsView = dynamic_cast<FrameStatsWebKitView*>(tab->view))
                    statsView->AppendFrameStats(reply);
            }
            if (fScrollBurstCompletionFrameStatsAvailable)
                reply.AddMessage("at_scroll_completion", &fScrollBurstCompletionFrameStats);
#endif
            message->SendReply(&reply);
            break;
        }
        case kScrollBurstCompleted:
            fScrollBurstSent = message->GetInt32("sent", 0);
            fScrollBurstStatus = message->GetInt32("status", B_ERROR);
            fScrollBurstDuration = message->GetInt64("duration_us", 0);
#if SUMMIT_MODERN_WEBKIT
            if (tab) {
                if (auto* statsView = dynamic_cast<FrameStatsWebKitView*>(tab->view)) {
                    fScrollBurstCompletionFrameStats.MakeEmpty();
                    fScrollBurstCompletionFrameStatsAvailable = statsView->AppendFrameStats(fScrollBurstCompletionFrameStats);
                }
            }
#endif
            fScrollBurstActive = false;
            break;
        case kBrowserState: {
            BMessage reply(B_REPLY);
            reply.AddInt32("count", fTabs.size()); reply.AddInt64("selected", fSelected);
            reply.AddBool("scroll_active", fScrollBurstActive);
            reply.AddInt32("scroll_requested", fScrollBurstRequested);
            reply.AddInt32("scroll_sent", fScrollBurstSent);
            reply.AddInt32("scroll_status", fScrollBurstStatus);
            reply.AddInt64("scroll_duration_us", fScrollBurstDuration);
            reply.AddString("address", fAddress->Text());
            {
                int32 start = 0, end = 0;
                fAddress->TextView()->GetSelection(&start, &end);
                reply.AddInt32("address_selection_start", start);
                reply.AddInt32("address_selection_end", end);
                reply.AddBool("address_focused", fAddress->TextView()->IsFocus());
                reply.AddString("address_typed", fAddressTyped.c_str());
                reply.AddString("autofill_url", fAutofill.url.c_str());
                reply.AddBool("suggestions_showing", fSuggestions->IsShowing());
                reply.AddInt32("suggestion_selected", fSuggestions->Selected());
                for (const auto& row : fSuggestions->Rows()) {
                    reply.AddString("suggestion_title", row.title.c_str());
                    reply.AddString("suggestion_url", row.url.c_str());
                }
            }
            reply.AddString("status", fStatus->Text());
            reply.AddInt64("now", system_time());
            reply.AddRect("frame", Frame());
#if SUMMIT_MODERN_WEBKIT
            reply.AddString("backend", "modern");
            reply.AddBool("fullscreen", fFullScreenTab != 0);
            reply.AddBool("private", fPrivate);
            reply.AddInt32("download_count", fDownloads.size());
            reply.AddUInt64("extension_action_snapshot", fExtensionActionSnapshot);
            reply.AddUInt64("extension_action_result_identifier", fExtensionActionResultIdentifier);
            reply.AddInt32("extension_action_result_error", fExtensionActionResultError);
            if (fExtensionActionSnapshot)
                for (const auto& action : fExtensionActionState) reply.AddMessage("extension_action", &action);
            reply.AddBool("closing", fClosingWindow || fWindowCloseQueued || fCloseCommitPending
                || std::any_of(fTabs.begin(), fTabs.end(), [](const Tab& tab) {
                    return tab.closeRequested || tab.closeQueued || tab.closeApproved;
                }));
            reply.AddBool("engine_version_available", true);
            reply.AddString("webkit", BWebKitVersion());
            reply.AddString("haiku_webkit", BWebKitPortVersion());
            reply.AddString("webkit_revision", BWebKitSourceRevision());
#else
            reply.AddString("backend", "legacy");
            reply.AddString("webkit", WebKitInfo::WebKitVersion());
            reply.AddString("haiku_webkit", WebKitInfo::HaikuWebKitVersion());
#endif
            for (const auto& page : fTabs) {
                BMessage item; item.AddInt64("id", page.id); item.AddString("url", page.url.c_str());
                item.AddString("title", page.title.c_str()); item.AddBool("loading", page.loading);
#if SUMMIT_MODERN_WEBKIT
                item.AddDouble("pageZoom", page.pageZoom);
                item.AddString("zoomKey", page.zoomKey.c_str());
                // What the shield panel shows (#319), as JSON, when asked
                // for ("protections": it names every blocked request's list).
                if (message->GetBool("protections", false)) item.AddString("protections", ProtectionsJSON(page).c_str());
                if (page.devTools.IsValid()) item.AddMessenger("devtools", page.devTools);
                item.AddDouble("textZoom", page.textZoom);
                item.AddBool("loadError", !page.loadError.empty());
                item.AddString("loadErrorText", page.loadError.c_str());
                item.AddString("loadErrorDescription", page.loadErrorDescription.c_str());
                item.AddString("loadErrorDomain", page.loadErrorDomain.c_str());
                item.AddString("loadErrorURL", page.loadErrorURL.c_str());
                item.AddInt32("loadErrorCode", page.loadErrorCode);
                item.AddBool("loadErrorProvisional", page.loadErrorProvisional);
                item.AddUInt64("loadGeneration", page.loadGeneration);
                item.AddBool("readerAvailable", page.readerAvailable);
                item.AddBool("readerActive", page.readerActive);
                item.AddBool("readerBusy", page.readerExtracting);
                item.AddString("loadOutcome", page.loadOutcome.c_str());
                item.AddUInt64("loadSuccessSequence", page.loadSuccessSequence);
                item.AddInt64("loadStartedAt", page.loadStartedAt);
                item.AddInt64("loadFinishedAt", page.loadFinishedAt);
                if (auto* stats = dynamic_cast<FrameStatsWebKitView*>(page.view)) {
                    item.AddInt64("shownAt", stats->ShownAt());
                    item.AddInt64("firstFrameAfterShow", stats->FirstFrameAfterShow());
                }
#endif
                reply.AddMessage("tab", &item);
            }
            message->SendReply(&reply); break;
        }
        default: BrowserWindowBase::MessageReceived(message); break;
    }
}
#if SUMMIT_MODERN_WEBKIT
int32 BrowserWindow::BackgroundTabIndex()
{
    int32 active = -1;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == fSelected) active = int32(i);
    fBackgroundInsert = std::min<int32>(std::max(fBackgroundInsert, active) + 1, int32(fTabs.size()));
    return fBackgroundInsert;
}

static std::string ShortLabel(const std::string& text, size_t limit = 32)
{
    std::string label;
    for (char character : text) {
        if (static_cast<unsigned char>(character) < 0x20) character = ' ';
        if (character == ' ' && (label.empty() || label.back() == ' ')) continue;
        label += character;
    }
    while (!label.empty() && label.back() == ' ') label.pop_back();
    if (label.size() <= limit) return label;
    size_t cut = limit;
    while (cut && (static_cast<unsigned char>(label[cut]) & 0xC0) == 0x80) --cut;
    return label.substr(0, cut) + "…";
}

static std::string FileNameFor(const std::string& url, const std::string& suggested)
{
    if (!suggested.empty()) return suggested;
    std::string path = url.substr(0, url.find_first_of("?#"));
    if (auto slash = path.find_last_of('/'); slash != std::string::npos) path = path.substr(slash + 1);
    return path.empty() ? "download" : path;
}

void BrowserWindow::ShowPageContextMenu(const BMessage& message)
{
    BMessenger sender;
    BPoint where;
    if (message.FindMessenger("view", &sender) != B_OK || message.FindPoint("where", &where) != B_OK) return;
    auto* tab = FindTab(sender);
    if (!tab) return;
    if (tab->id != fSelected) {
        tab->view->ContextMenuClosed();
        return;
    }
    const std::string link = message.GetString("link_url", "");
    const std::string image = message.GetString("image_url", "");
    const std::string media = message.GetString("media_url", "");
    const std::string selection = message.GetString("selected_text", "");
    const bool editable = message.GetBool("editable", false);
    auto withURL = [](uint32 what, const std::string& url, const char* filename = nullptr) {
        auto* invocation = new BMessage(what);
        invocation->AddString("url", url.c_str());
        if (filename) invocation->AddString("filename", filename);
        return invocation;
    };
    auto copy = [](const std::string& text) {
        auto* invocation = new BMessage(kCopyText);
        invocation->AddString("text", text.c_str());
        return invocation;
    };
    if (IsClosing()) return;
    auto* menu = new CancellableMenu("page", fMenusCancelled);
    auto separate = [menu] { if (menu->CountItems() && !dynamic_cast<BSeparatorItem*>(menu->ItemAt(menu->CountItems() - 1))) menu->AddSeparatorItem(); };
    const bool web = [](const std::string& url) {
        return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0 || url.rfind("file:", 0) == 0
            || url.rfind("data:", 0) == 0 || url.rfind("blob:", 0) == 0;
    }(link);
    if (message.GetBool("misspelled", false)) {
        // Spelling suggestions for the word under the pointer (#66).
        const char* guess = nullptr;
        int32 guesses = 0;
        for (; message.FindString("spelling_guess", guesses, &guess) == B_OK && guesses < 6; ++guesses) {
            auto* replace = new BMessage(kSpellingCommand);
            replace->AddUInt32("command", B_WEBKIT_SPELLING_REPLACE);
            replace->AddString("word", guess);
            menu->AddItem(new BMenuItem(guess, replace));
        }
        if (!guesses) {
            auto* none = new BMenuItem("No guesses found", nullptr);
            none->SetEnabled(false);
            menu->AddItem(none);
        }
        menu->AddSeparatorItem();
        auto spelling = [](uint32 command) {
            auto* invocation = new BMessage(kSpellingCommand);
            invocation->AddUInt32("command", command);
            return invocation;
        };
        menu->AddItem(new BMenuItem("Ignore spelling", spelling(B_WEBKIT_SPELLING_IGNORE)));
        menu->AddItem(new BMenuItem("Add to dictionary", spelling(B_WEBKIT_SPELLING_LEARN)));
        menu->AddSeparatorItem();
    }
    if (!link.empty()) {
        const bool script = link.rfind("javascript:", 0) == 0;
        auto* open = new BMenuItem("Open link", withURL(kOpenLink, link));
        open->SetEnabled(!script);
        menu->AddItem(open);
        auto* tabItem = new BMenuItem("Open link in new tab", withURL(kOpenLinkInNewTab, link));
        tabItem->SetEnabled(!script);
        menu->AddItem(tabItem);
#if SUMMIT_MODERN_WEBKIT
        if (!PreviewTarget(*tab, link).empty()) {
            auto* preview = withURL(kPreviewLink, link);
            preview->AddInt64("source", tab->id);
            menu->AddItem(new BMenuItem("Preview link", preview));
        }
        // Tab tiling (#336): beside this page, or in its follower.
        if (!fMobile && !fPreviewPage && (link.starts_with("http://") || link.starts_with("https://"))) {
            auto tiled = [&](const char* label, bool follower) {
                auto* message = new BMessage(kTileCommand);
                message->AddString("action", "link");
                message->AddString("url", link.c_str());
                message->AddBool("follower", follower);
                menu->AddItem(new BMenuItem(label, message));
            };
            tiled("Open link in tiled tab", false);
            const auto* tiling = TilingOf(tab->id);
            tiled(tiling && FollowerOf(*tiling, tab->id) ? "Open link in follower tile" : "Open link in tiled follower tab", true);
        }
#endif
        if (!fPrivate && !script) {
            // A temporary container of its own (#634), or one of the containers.
            BMessage temporary(kOpenLinkInNewTab);
            temporary.AddString("url", link.c_str());
            menu->AddItem(new BMenuItem("Open link in new temporary container", NewTemporaryContainerMessage(temporary)));
            auto* containers = ContainerMenu("Open link in new container tab", kOpenLinkInNewTab, link, false);
            if (containers->CountItems() > 0) menu->AddItem(containers);
            else delete containers;
        }
        // A private window's links open in private windows.
        auto* windowItem = new BMenuItem(fTor ? "Open link in new Tor window" : fPrivate ? "Open link in new private window" : "Open link in new window",
            withURL(kOpenLinkInNewWindow, link));
        windowItem->SetEnabled(!script);
        menu->AddItem(windowItem);
        auto* smallItem = new BMenuItem("Open link in small window", withURL(kSmallWindow, link));
        smallItem->SetEnabled(!script);
        menu->AddItem(smallItem);
        if (!fPrivate) {
            auto* privateItem = new BMenuItem("Open link in new private window", withURL(kOpenLinkInNewPrivateWindow, link));
            privateItem->SetEnabled(!script);
            menu->AddItem(privateItem);
        }
        if (!fTor) {
            auto* torItem = new BMenuItem("Open link in new Tor window", withURL(kOpenLinkInNewTorWindow, link));
            torItem->SetEnabled(!script && (link.rfind("https://", 0) == 0 || link.rfind("http://", 0) == 0));
            menu->AddItem(torItem);
        }
        menu->AddSeparatorItem();
        const std::string filename = FileNameFor(link, message.GetString("link_filename", ""));
        auto* download = new BMenuItem("Download linked file", withURL(kDownloadLink, link));
        download->SetEnabled(web);
        menu->AddItem(download);
        auto* saveAs = new BMenuItem("Save linked file as…", withURL(kSaveLinkAs, link, filename.c_str()));
        saveAs->SetEnabled(web);
        menu->AddItem(saveAs);
        AddCopyAddressItems(menu, *tab, link, true);
#if SUMMIT_MODERN_WEBKIT
        if (!Unrecorded(tab))
            if (auto* send = SendToDeviceMenu("Send link to device", link, ShortLabel(message.GetString("link_label", ""), 200))) menu->AddItem(send);
#endif
        if (Bookmarkable(link)) {
            auto* bookmark = withURL(kBookmarkLink, link);
            bookmark->AddString("title", ShortLabel(message.GetString("link_label", ""), 200).c_str());
            menu->AddItem(new BMenuItem("Bookmark link", bookmark));
        }
        if (!Unrecorded(tab) && IsReadingListURL(link)) {
            // Reading List (#156): its offline copy is saved when it is first opened.
            auto* later = withURL(kAddToReadingList, link);
            later->AddString("title", ShortLabel(message.GetString("link_label", ""), 200).c_str());
            menu->AddItem(new BMenuItem("Add link to reading list", later));
        }
    }
    if (!image.empty()) {
        separate();
        menu->AddItem(new BMenuItem("Open image in new tab", withURL(kOpenLinkInNewTab, image)));
        const std::string filename = FileNameFor(image, message.GetString("image_filename", ""));
        menu->AddItem(new BMenuItem("Save image as…", withURL(kSaveLinkAs, image, filename.c_str())));
        menu->AddItem(new BMenuItem("Download image", withURL(kDownloadLink, image)));
#ifdef B_WEBKIT_HAS_COPY_IMAGE
        // The picture itself, as the page has it (#954).
        auto* picture = new BMessage(kCopyImage);
        picture->AddInt64("tab", tab->id);
        menu->AddItem(new BMenuItem("Copy image", picture));
#endif
        menu->AddItem(new BMenuItem("Copy image address", copy(image)));
    }
    if (!tab->pipToken.empty()) {
        // The page's script named the video under the pointer (#74).
        separate();
        auto* picture = new BMessage(kPictureInPicture);
        picture->AddString("token", tab->pipToken.c_str());
        menu->AddItem(new BMenuItem("Picture in picture", picture));
        tab->pipToken.clear();
    }
    if (!media.empty() && media.rfind("blob:", 0) != 0) {
        // Streamed (Media Source) video has a blob: address nothing else can open.
        separate();
        menu->AddItem(new BMenuItem("Open media in new tab", withURL(kOpenLinkInNewTab, media)));
        menu->AddItem(new BMenuItem("Save media as…", withURL(kSaveLinkAs, media, FileNameFor(media, "").c_str())));
        menu->AddItem(new BMenuItem("Copy media address", copy(media)));
    }
    // Editing commands go to the page even when another view has the focus.
    auto edit = [menu](const char* label, uint32 what) {
        auto* invocation = new BMessage(what);
        invocation->AddBool("page", true);
        menu->AddItem(new BMenuItem(label, invocation));
    };
    if (editable) {
        separate();
        edit("Undo", B_UNDO);
        edit("Redo", B_REDO);
        menu->AddSeparatorItem();
        edit("Cut", B_CUT);
        edit("Copy", B_COPY);
        edit("Paste", B_PASTE);
#if SUMMIT_MODERN_WEBKIT && defined(B_WEBKIT_HAS_FORCE_PASTE)
        edit("Force paste", B_WEBKIT_FORCE_PASTE);
#endif
        edit("Select all", B_SELECT_ALL);
    } else if (!selection.empty()) {
        separate();
        menu->AddItem(new BMenuItem("Copy", copy(selection)));
        // A link that opens the page at this passage (#644).
        if (tab->url.starts_with("https://") || tab->url.starts_with("http://"))
            menu->AddItem(new BMenuItem("Copy link with highlight", new BMessage(kCopyLinkWithHighlight)));
    }
#if SUMMIT_MODERN_WEBKIT
    if (!selection.empty()) menu->AddItem(new BMenuItem("Speak", new BMessage(kStartSpeaking)));
#endif
    if (!selection.empty()) {
        const std::string label = "Search " + SearchEngineName() + " for “" + ShortLabel(selection) + "”";
        menu->AddItem(new BMenuItem(label.c_str(), withURL(kSearchFor, ShortLabel(selection, 400))));
#if SUMMIT_MODERN_WEBKIT
        // On this computer, in a small window at the selection (#334).
        auto* translate = new BMessage(kTranslateSelection);
        translate->AddString("text", selection.substr(0, 20000).c_str());
        translate->AddPoint("where", tab->view->ConvertToScreen(where));
        menu->AddItem(new BMenuItem("Translate selection", translate));
#endif
    }
    if (link.empty() && image.empty() && media.empty() && selection.empty() && !editable) {
        // The page itself.
        auto* back = new BMenuItem("Back", new BMessage(kBack));
        back->SetEnabled(tab->back);
        menu->AddItem(back);
        auto* forward = new BMenuItem("Forward", new BMessage(kForward));
        forward->SetEnabled(tab->forward);
        menu->AddItem(forward);
        menu->AddItem(new BMenuItem(tab->loading ? "Stop" : "Reload", new BMessage(tab->loading ? kStopLoading : kReload)));
#if SUMMIT_MODERN_WEBKIT
        // Off-the-record visits (#345): any site, in a session of its own.
        if (!fPrivate) {
            auto* otr = new BMessage(tab->offTheRecord ? kEndOffTheRecord : kReloadOffTheRecord);
            otr->AddInt64("tab", tab->id);
            auto* otrItem = new BMenuItem(tab->offTheRecord ? "End off-the-record visit" : "Reload off the record", otr);
            otrItem->SetEnabled(tab->offTheRecord || !requestotr::VisitSite(tab->url).empty());
            menu->AddItem(otrItem);
        }
#endif
        menu->AddSeparatorItem();
        auto* bookmark = new BMenuItem("Bookmark this page", new BMessage(kBookmark));
        bookmark->SetEnabled(Bookmarkable(tab->url));
        menu->AddItem(bookmark);
        auto* later = new BMenuItem("Add to reading list", new BMessage(kAddToReadingList));
        later->SetEnabled(!Unrecorded(*tab) && IsReadingListURL(tab->url));
        menu->AddItem(later);
#if SUMMIT_MODERN_WEBKIT
        // Since Last Visit: the next visit shows what changed since now.
        if (CanTrackChanges(*tab)) {
            const bool tracked = ChangesTracked(*tab);
            auto* track = new BMessage(kTrackChanges);
            track->AddInt64("tab", tab->id);
            track->AddBool("track", !tracked);
            menu->AddItem(new BMenuItem(tracked ? "Stop tracking changes" : "Track changes", track));
        }
        if (CanWatchPage(*tab)) {
            auto* watch = new BMessage(kPageWatch);
            watch->AddString("action", "ask");
            watch->AddInt64("tab", tab->id);
            menu->AddItem(new BMenuItem("Notify me when this page changes…", watch));
        }
#endif
        if (DisplayURL(tab->url).empty()) {
            auto* copyAddress = new BMenuItem("Copy page address", copy(tab->url));
            copyAddress->SetEnabled(false);
            menu->AddItem(copyAddress);
        } else AddCopyAddressItems(menu, *tab, tab->url, false);
        auto* share = new BMenuItem("Share…", new BMessage(kSharePage));
        share->SetEnabled(tab->url.starts_with("https://") || tab->url.starts_with("http://"));
        menu->AddItem(share);
        edit("Select all", B_SELECT_ALL);
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Print…", new BMessage(kPrint)));
        menu->AddItem(new BMenuItem("View page source", new BMessage(kViewPageSource)));
        menu->AddSeparatorItem();
        menu->AddItem(new BMenuItem("Developer tools", new BMessage(kShowDeveloperTools)));
    }
    // The element under the pointer, in the Developer Tools.
    separate();
    auto* inspect = new BMessage(kShowDeveloperTools);
    inspect->AddString("panel", "elements");
    inspect->AddPoint("inspect", where);
    menu->AddItem(new BMenuItem("Inspect element", inspect));
    // A rule of My filters that hides the element under the pointer (#320).
    if (tab->url.starts_with("https://") || tab->url.starts_with("http://")) {
        auto* block = new BMessage(kBlockElement);
        block->AddInt64("tab", tab->id);
        block->AddPoint("where", where);
        menu->AddItem(new BMenuItem("Block element…", block));
    }
    // menus.overrideContext without showDefaults (#374): the extension's
    // items alone.
    if (message.GetBool("extension_items_only", false))
        while (menu->CountItems()) delete menu->RemoveItem(int32(0));
    // Extensions' items come last, so menus.refresh can replace them in the
    // menu's own thread (the window learns its messenger when it opens).
    const int32 extensionsStart = menu->CountItems();
    AddExtensionMenuItems(menu, message, this);
    fPageMenu = BMessenger();
    fPageMenuTab = tab->id;
    fPageMenuShowing = true;
    fPendingMenuRefresh = BMessage();
    BMessage opened(kPageMenuOpened), closed(kPageMenuClosed);
    opened.AddUInt64("serial", ++fPageMenuSerial);
    closed.AddUInt64("serial", fPageMenuSerial);
    menu->SetNotices(BMessenger(this), opened, closed);
    menu->SetRefreshHook([extensionsStart, target = BMessenger(this)](BMenu* open, const BMessage& refreshed) {
        while (open->CountItems() > extensionsStart) delete open->RemoveItem(extensionsStart);
        BLooper* looper = nullptr;
        auto* handler = target.Target(&looper);
        AddExtensionMenuItems(open, refreshed, handler ? handler : looper);
    });
    menu->SetTargetForItems(this);
    menu->SetAsyncAutoDestruct(true);
    menu->Go(tab->view->ConvertToScreen(where), true, false, true);
}

void BrowserWindow::AddExtensionMenuItems(BMenu* menu, const BMessage& message, BHandler* target)
{
    // Items extensions add with the menus API, under the extension's name
    // unless it has just one, with or without items below it, as in Chrome:
    // Bitwarden has one "Bitwarden" with everything in it (#1045).
    auto separate = [menu] { if (menu->CountItems() && !dynamic_cast<BSeparatorItem*>(menu->ItemAt(menu->CountItems() - 1))) menu->AddSeparatorItem(); };
    std::function<void(BMenu*, const BMessage&)> addExtensionItems = [&](BMenu* into, const BMessage& from) {
        BMessage entry;
        for (int32 i = 0; from.FindMessage("item", i, &entry) == B_OK; ++i) {
            if (entry.GetBool("separator", false)) { into->AddSeparatorItem(); continue; }
            const std::string title = ShortLabel(entry.GetString("title", ""), 60);
            BMenuItem* item;
            if (entry.HasMessage("item")) {
                auto* submenu = new BMenu(title.c_str());
                addExtensionItems(submenu, entry);
                item = new BMenuItem(submenu);
            } else {
                auto* invocation = new BMessage(kExtensionMenuItem);
                invocation->AddUInt64("token", entry.GetUInt64("token", 0));
                item = new BMenuItem(title.c_str(), invocation);
                item->SetTarget(target);
                item->SetMarked(entry.GetBool("checkable", false) && entry.GetBool("checked", false));
            }
            item->SetEnabled(entry.GetBool("enabled", true));
            into->AddItem(item);
        }
    };
    BMessage extension;
    for (int32 i = 0; message.FindMessage("extension", i, &extension) == B_OK; ++i) {
        separate();
        BMessage only;
        const bool single = extension.FindMessage("item", 1, &only) != B_OK && extension.FindMessage("item", 0, &only) == B_OK;
        if (single) addExtensionItems(menu, extension);
        else {
            auto* submenu = new BMenu(ShortLabel(extension.GetString("name", "Extension"), 40).c_str());
            addExtensionItems(submenu, extension);
            menu->AddItem(new BMenuItem(submenu));
        }
    }
    for (int32 i = 0; i < menu->CountItems(); ++i)
        if (!menu->ItemAt(i)->Target()) menu->ItemAt(i)->SetTarget(target);
}

void BrowserWindow::RefreshPageMenuExtensions(const BMessage& message)
{
    // menus.refresh while the page's menu is open: its extension items
    // again, rebuilt by the menu itself (a gone menu's messenger fails).
    BMessenger sender;
    auto* tab = message.FindMessenger("view", &sender) == B_OK ? FindTab(sender) : nullptr;
    if (!tab || fPageMenuTab != tab->id || !fPageMenuShowing) return;
    BMessage refresh(message);
    refresh.what = CancellableMenu::kMenuRefresh;
    // onShown listeners usually answer before the menu has opened: the
    // refresh waits for it (PageMenuOpened).
    if (!fPageMenu.IsValid()) fPendingMenuRefresh = refresh;
    else fPageMenu.SendMessage(&refresh);
}

void BrowserWindow::PageMenuOpened(const BMessage& message)
{
    if (message.GetUInt64("serial", 0) != fPageMenuSerial || message.FindMessenger("menu", &fPageMenu) != B_OK) return;
    if (fPendingMenuRefresh.what) fPageMenu.SendMessage(&fPendingMenuRefresh);
    fPendingMenuRefresh = BMessage();
}

void BrowserWindow::PageMenuClosed(const BMessage& message)
{
    if (message.GetUInt64("serial", 0) != fPageMenuSerial) return;
    fPageMenu = BMessenger();
    fPageMenuShowing = false;
    fPendingMenuRefresh = BMessage();
    if (auto* tab = FindTabByID(fPageMenuTab)) tab->view->ContextMenuClosed();
}

// The inspector's name for the tab's page, which a session that is not the
// page's first is not told.
static std::string PageTarget(uint64 pageIdentifier)
{
    return pageIdentifier ? "page-" + std::to_string(pageIdentifier) : std::string();
}

void BrowserWindow::ShowDeveloperTools(const char* panel, const BMessage* request)
{
    auto* tab = ActiveTab();
    if (!tab || !tab->view || fClosingWindow || tab->closeQueued) return;
    BMessage show(kShowDeveloperTools);
    if (panel) show.AddString("panel", panel);
    BPoint where;
    if (request && request->FindPoint("inspect", &where) == B_OK) {
        // In the page view's pixels; the tools need the page's.
        show.AddPoint("inspect", where);
        show.AddDouble("zoom", tab->pageZoom);
    }
    if (request && request->GetBool("pick", false)) show.AddBool("pick", true);
    if (tab->devTools.IsValid()) {
        tab->devTools.SendMessage(&show);
        return;
    }
    auto* window = new DevToolsWindow(BMessenger(this), tab->id, tab->title, Frame(), fWebKitContext);
    // The window hears of the page's messages, so it is made first; it reads
    // them only once it runs.
    window->SetInspector(BWebKitInspectorSession::Create(*tab->view, BMessenger(window), static_cast<uint64>(tab->id)),
        PageTarget(tab->pageIdentifier));
    tab->devTools = BMessenger(window);
    tab->devToolsIdentifier = window->ToolsIdentifier();
    // Its Responsive Design Mode button shows the tab's mode.
    BMessage responsive(kResponsiveDesignState);
    responsive.AddBool("active", tab->responsive.active);
    window->PostMessage(&responsive);
    if (!show.IsEmpty()) window->PostMessage(&show);
    window->Show();
    // Extensions' devtools_page views, made on WebKit's application thread.
    BMessage pages(kOpenDevToolsExtensionsOnApp);
    pages.AddMessenger("window", BMessenger(this));
    pages.AddInt64("tab", tab->id);
    be_app->PostMessage(&pages);
    // Docked if the tools were last docked, where they were.
    tab->devToolsDocked = DevToolsWindow::DockedByDefault();
    tab->devToolsDockSide = DevToolsWindow::DockSideByDefault();
    PlaceDockedDeveloperTools();
}

void BrowserWindow::OpenDevToolsExtensionPages(int64 tabIdentifier)
{
    auto* tab = FindTabByID(tabIdentifier);
    if (!tab || !tab->view || !tab->devTools.IsValid() || !tab->devToolsIdentifier || !fWebKitContext || fClosingWindow) return;
    std::vector<BWebKitContext::DevToolsPage> pages;
    if (fWebKitContext->CreateExtensionDevToolsPages(BRect(0, 0, 399, 299), *tab->view, tab->devToolsIdentifier,
            DevToolsWindow::Theme(), tab->devTools, pages) != B_OK || pages.empty())
        return;
    BMessage adopt(kDevToolsExtensionPages);
    for (const auto& page : pages) {
        adopt.AddPointer("view", page.view);
        adopt.AddString("extension", page.extensionIdentifier.c_str());
    }
    // The tools may have closed meanwhile: then nobody owns the views.
    if (tab->devTools.SendMessage(&adopt) != B_OK)
        for (const auto& page : pages) delete page.view;
}

void BrowserWindow::ShowPageSource()
{
    auto* tab = ActiveTab();
    if (!tab || !tab->view || fClosingWindow || tab->closeQueued) return;
    auto* window = new SourceWindow("Source of " + tab->url, Frame());
    window->FetchPageSource(BWebKitInspectorSession::Create(*tab->view, BMessenger(window), static_cast<uint64>(tab->id)),
        PageTarget(tab->pageIdentifier));
    window->Show();
}

// The dock under the pages is shown while the selected tab's tools are
// docked; those tools are placed over it, and other tabs' docked tools are
// hidden until their tab is selected.
void BrowserWindow::PlaceDockedDeveloperTools()
{
    if (!fDock || !fSideDock || !fPageSplit || !fSideSplit || !fContentSplit) return;
    const auto* active = ActiveTab();
    const bool show = active && active->devTools.IsValid() && active->devToolsDocked && !fClosingWindow && !IsHidden() && !IsMinimized();
    const int32 side = show ? active->devToolsDockSide : -1;
    // The slot of the side the tools are on is shown, the other hidden.
    bool changed = false;
    if (side == 0 && fDock->IsHidden(fDock)) {
        fDock->Show();
        // Room for the tools: about two fifths of the page's height.
        fPageSplit->SetItemWeight(0, 0.6f, false);
        fPageSplit->SetItemWeight(1, 0.4f, true);
        changed = true;
    } else if (side != 0 && !fDock->IsHidden(fDock)) {
        fDock->Hide();
        changed = true;
    }
    if (side == 1 && fSideDock->IsHidden(fSideDock)) {
        fSideDock->Show();
        changed = true;
    } else if (side != 1 && !fSideDock->IsHidden(fSideDock)) {
        fSideDock->Hide();
        changed = true;
    }
    if (changed) {
        UpdateSplitters();
        Layout(true);
    }
    BView* slot = side == 1 ? fSideDock : fDock;
    for (auto& tab : fTabs) {
        if (!tab.devTools.IsValid() || !tab.devToolsDocked) continue;
        BMessage place(kDeveloperToolsDock);
        const bool here = show && &tab == active;
        place.AddBool("docked", true);
        place.AddBool("shown", here);
        place.AddInt32("side", tab.devToolsDockSide);
        place.AddPointer("owner", this);
        if (here) place.AddRect("frame", slot->ConvertToScreen(slot->Bounds()));
        tab.devTools.SendMessage(&place);
    }
}

void BrowserWindow::CloseDeveloperTools(Tab& tab, bool wait)
{
    if (tab.devTools.IsValid()) {
        tab.devTools.SendMessage(B_QUIT_REQUESTED);
        for (int i = 0; wait && i < 200 && tab.devTools.IsValid(); ++i) snooze(10000);
    }
    tab.devTools = BMessenger();
}

void BrowserWindow::SaveLinkAs(const std::string& url, const std::string& filename)
{
    if (!fSavePanel) {
        BMessenger target(this);
        fSavePanel = std::make_unique<BFilePanel>(B_SAVE_PANEL, &target, nullptr, 0, false, new BMessage(kSaveLinkAsChosen));
        BPath downloads;
        std::string error;
        // The name before the folder: the panel looks at it then to enable Save.
        fSavePanel->SetSaveText(filename.c_str());
#if SUMMIT_MODERN_WEBKIT
        const bool found = FindDownloads(*fShared, downloads, error);
#else
        const bool found = FindDownloads(downloads, error);
#endif
        if (found) fSavePanel->SetPanelDirectory(downloads.Path());
    }
    fSavePanelURL = url;
#if SUMMIT_MODERN_WEBKIT
    const auto* active = ActiveTab();
    fSavePanelSession = active ? TabContext(*active) : nullptr;
#endif
    fSavePanel->SetSaveText(filename.c_str());
    fSavePanel->Window()->SetTitle("Summit: Save as");
    fSavePanel->Show();
}

// Where a download came from (#436), on the file as BFS attributes, as the
// Mac's quarantine and "where from" and Windows' zone mark: SUMMIT:origin (the
// file's address) and SUMMIT:referrer (the page), without user names, queries
// or fragments. The Downloads panel asks before opening a risky file that has
// them, naming the site.
// A site whose name is one letter or one look-alike away from a site the
// user visits often (#423: "paypa1.com" for "paypal.com"), on its first
// visits: a notice says so. Computed here, from the history; nothing is
// looked up anywhere.
void BrowserWindow::CheckLookAlike(Tab& tab)
{
    if (!tab.lookAlike.empty() && linkprivacy::HostOf(tab.url) != tab.lookAlikeSite) {
        tab.lookAlike.clear();
        tab.lookAlikeSite.clear();
        if (tab.id == fSelected) RefreshNoticeBar();
    }
    if (fPrivate || !(tab.url.starts_with("https://") || tab.url.starts_with("http://"))) return;
    auto& frequent = fFrequentSites[fShared->HasOwnHistory(HistoryContainer(tab)) ? HistoryContainer(tab) : 0];
    if (!frequent.read || system_time() - frequent.read > 10 * 60 * 1000000LL) {
        frequent.read = system_time();
        std::map<std::string, int> visits;
        fShared->ReadFor(HistoryContainer(tab), [&](const Profile&, const Profile& records) {
            for (const auto& page : records.history) visits[RegistrableDomain(page.url)] += std::max(page.visits, 1);
        });
        frequent.sites.clear();
        for (const auto& [site, count] : visits)
            if (count >= 3 && !site.empty()) frequent.sites.push_back(site);
    }
    const std::string host = linkprivacy::HostOf(tab.url);
    const std::string similar = LookAlikeOf(host, frequent.sites);
    if (similar.empty()) return;
    std::fprintf(stderr, "Summit: look-alike site notice shown\n");
    tab.lookAlike = similar;
    tab.lookAlikeSite = host;
    if (tab.id == fSelected) RefreshNoticeBar();
}

void BrowserWindow::RecordDownloadOrigin(const BMessage& finished, const std::string& page)
{
    const char* path = finished.GetString("path", nullptr);
    if (!path || !*path) return;
    auto plain = [](std::string url) {
        url = url.substr(0, url.find_first_of("?#"));
        const size_t scheme = url.find("://");
        if (scheme == std::string::npos) return url.starts_with("data:") || url.starts_with("blob:") ? url.substr(0, 5) : url;
        const size_t end = url.find('/', scheme + 3);
        if (const size_t at = url.rfind('@', end); at != std::string::npos && at > scheme)
            url.erase(scheme + 3, at + 1 - scheme - 3);
        return url;
    };
    BNode node(path);
    if (node.InitCheck() != B_OK) return;
    const BString origin(plain(finished.GetString("url", finished.GetString("request_url", ""))).c_str());
    node.WriteAttrString("SUMMIT:origin", &origin);
    if (!page.empty()) {
        const BString referrer(plain(page).c_str());
        node.WriteAttrString("SUMMIT:referrer", &referrer);
    }
    // Tracker shows a type's attributes that its file type lists (as
    // columns, and in air/OS's details pane, which leaves out empty ones):
    // the downloaded file's type lists the two, once (registrar calls, off
    // the window's thread).
    std::thread([path = std::string(path)] {
        static std::mutex lock;
        static std::set<std::string> done;
        char type[B_MIME_TYPE_LENGTH] = {};
        BNode file(path.c_str());
        BNodeInfo info(&file);
        if (file.InitCheck() != B_OK || info.InitCheck() != B_OK) return;
        if (info.GetType(type) != B_OK || !*type) {
            update_mime_info(path.c_str(), false, true, false);
            if (info.GetType(type) != B_OK || !*type) return;
        }
        std::lock_guard guard(lock);
        if (!done.insert(type).second) return;
        BMimeType mime(type);
        if (mime.InitCheck() != B_OK || !mime.IsInstalled() || !strcmp(type, B_FILE_MIME_TYPE)) return;
        BMessage attributes;
        if (mime.GetAttrInfo(&attributes) != B_OK) attributes.MakeEmpty();
        for (int32 i = 0; const char* name = attributes.GetString("attr:name", i, nullptr); ++i)
            if (!strcmp(name, "SUMMIT:origin")) return;
        int32 count = 0;
        type_code code;
        attributes.GetInfo("attr:name", &code, &count);
        // Each field is a column of the table; add to those every entry has.
        auto complete = [&](const char* field) {
            int32 have = 0;
            return count == 0 || (attributes.GetInfo(field, &code, &have) == B_OK && have == count);
        };
        for (const auto& [name, label] : { std::pair { "SUMMIT:origin", "Downloaded from" }, std::pair { "SUMMIT:referrer", "Download page" } }) {
            attributes.AddString("attr:name", name);
            if (complete("attr:public_name")) attributes.AddString("attr:public_name", label);
            if (complete("attr:type")) attributes.AddInt32("attr:type", B_STRING_TYPE);
            if (complete("attr:viewable")) attributes.AddBool("attr:viewable", true);
            if (complete("attr:editable")) attributes.AddBool("attr:editable", false);
            if (complete("attr:extra")) attributes.AddBool("attr:extra", false);
            if (complete("attr:alignment")) attributes.AddInt32("attr:alignment", B_ALIGN_LEFT);
            if (complete("attr:width")) attributes.AddInt32("attr:width", 200);
            ++count;
        }
        mime.SetAttrInfo(&attributes);
    }).detach();
}

void BrowserWindow::DownloadFinishedForSave(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    const auto target = fSaveAsDownloads[identifier];
    fSaveAsDownloads.erase(identifier);
    if (message.GetUInt32("result", B_WEBKIT_DOWNLOAD_FAILED) != B_WEBKIT_DOWNLOAD_SUCCEEDED) {
        fStatus->SetText("The file could not be saved.");
        return;
    }
    // Downloads land in the Downloads folder; move the file where it was asked for.
    const std::filesystem::path source = message.GetString("path", "");
    std::error_code error;
    if (source.empty()) error = std::make_error_code(std::errc::no_such_file_or_directory);
    else if (std::filesystem::equivalent(source, target, error) && !error) {
        fStatus->SetText(("Saved " + std::filesystem::path(target).filename().string()).c_str());
        return;
    }
    if (!source.empty()) {
        error.clear();
        std::filesystem::rename(source, target, error);
        if (error) {
            // Another volume: copy, then remove the download.
            error.clear();
            std::filesystem::copy_file(source, target, std::filesystem::copy_options::overwrite_existing, error);
            if (!error) std::filesystem::remove(source, error);
        }
    }
    if (error) fStatus->SetText(("Could not save the file: " + error.message()).c_str());
    else fStatus->SetText(("Saved " + std::filesystem::path(target).filename().string()).c_str());
}

void BrowserWindow::NewPageRequested(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (!identifier) return;
    BMessenger sender;
    message.FindMessenger("view", &sender);
    auto* opener = FindTab(sender);
    // The sidebar's pages open theirs as the shown tab would.
    if (!opener && fSidebarView && sender == BMessenger(fSidebarView)) opener = ActiveTab();
    // window.open() without an address sends an empty one: a blank page its
    // opener fills in or sends somewhere later (sign-in, payment, printing).
    std::string url = message.GetString("url", "");
    if (url.empty()) url = "about:blank";
    // What the new tab is called until its own page is there. (CreateTab turns
    // another application's address away.)
    const std::string shown = IsExternalScheme(URLScheme(url)) ? url : OpenedTabAddress(message.GetBool("opener", true), url);
    const int32 modifiers = message.GetInt32("modifiers", 0);
    const int32 button = message.GetInt32("button", 0);
    if (!opener || fClosingWindow || opener->id == fPreview.page) { BWebKitView::DeclineNewPage(identifier); return; }
    // A page of an off-the-record visit (#345) is of the visit's session: a
    // tab of the visit after its opener, pop-ups included (a window of its
    // own would be a window of the normal session).
    if (opener->offTheRecord) {
        int32 index = -1;
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == opener->id) index = int32(i) + 1;
        fNewTabVisit = opener->offTheRecord;
        CreateTab(shown, true, nullptr, index, 0, 0, identifier, 0);
        return;
    }
    // The engine says when only the page that it made will do.
    const bool limited = message.GetBool("limited", false);
    // A link with a target clicked with the preview modifiers (#645): a
    // preview of it instead of the new page.
    if (const uint32 preview = PreviewModifiers(); preview && !limited && !message.GetBool("popup", false) && message.GetBool("user_gesture", false)
        && button == B_PRIMARY_MOUSE_BUTTON && uint32(modifiers & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY)) == preview)
        if (const auto target = PreviewTarget(*opener, url); !target.empty()) {
            BWebKitView::DeclineNewPage(identifier);
            CreateTab(target, true, nullptr, -1, 0, 0, 0, opener->container, false, opener->id);
            return;
        }
    // A clicked link that a rule sends elsewhere (#715).
    if (!limited && !fPrivate && !opener->offTheRecord && button == B_PRIMARY_MOUSE_BUTTON && !message.GetBool("popup", false)
        && message.GetBool("user_gesture", false) && RegistrableDomain(url) != RegistrableDomain(opener->url)
        && RoutesPageLink(url.c_str(), opener->url.c_str())) {
        BWebKitView::DeclineNewPage(identifier);
        BMessage route(kRouteLink);
        route.AddString("url", url.c_str());
        be_app->PostMessage(&route);
        return;
    }
    // A web app's window has no tabs: what its pages open goes in a window.
    // So has a small window one page (#716).
    // The windows pages size themselves can open as tabs (#740).
    const bool ownWindow = message.GetBool("popup", false)
        && !fShared->Read([](const Profile& profile) { return profile.PopUpsAsTabs(false); });
    if (ownWindow || (modifiers & B_SHIFT_KEY && !(modifiers & B_COMMAND_KEY)) || !fWebApp.empty() || fSmall) {
        // A sized pop-up (sign-in and payment windows) or Shift-click: its own window.
        BMessage request(kNewWindow);
        request.AddUInt64("new_page", identifier);
        bool sized = false;
        request.AddString("new_page_url", shown.c_str());
        // The page belongs to the opener's context, so it opens in a window of the same kind.
        request.AddBool("private", fPrivate);
        request.AddBool("tor", fTor);
        request.AddUInt32("container", message.GetUInt32("container", opener->container));
        BRect frame = Frame().OffsetByCopy(24, 24);
        float width, height;
        if (message.FindFloat("width", &width) == B_OK && message.FindFloat("height", &height) == B_OK) {
            // Room for the page plus the window's own bars: this window's,
            // less those a pop-up does not have or show yet.
            float chrome = Bounds().Height() - fPages->Bounds().Height();
            for (BView* bar : std::initializer_list<BView*>{fBookmarksRow, fNoticeBar, fFindBar, fReplace.view})
                if (bar && !bar->IsHidden(bar)) chrome -= bar->Bounds().Height() + 1;
            // A BRect's width is one pixel short of the pixels it covers.
            frame.right = frame.left + std::clamp(width, 200.0f, 4000.0f) - 1;
            frame.bottom = frame.top + std::clamp(height, 150.0f, 4000.0f) - 1 + chrome;
            sized = message.GetBool("popup", false);
            float x, y;
            if (message.FindFloat("x", &x) == B_OK && message.FindFloat("y", &y) == B_OK) frame.OffsetTo(x, y);
        }
        request.AddRect("frame", frame);
        request.AddBool("popup", sized);
        if (fOwnerSpace) request.AddString("owner_space", fOwnerSpace->c_str());
        else if (SpacesKept() && !fSmall) request.AddString("owner_space", opener->space.c_str());
        request.AddBool("small", fSmall && !sized);
        if (be_app->PostMessage(&request) != B_OK) BWebKitView::DeclineNewPage(identifier);
        return;
    }
    // target=_blank and window.open(): a tab after the opener, in front unless
    // opened with the middle button or Command.
    const bool background = button == B_TERTIARY_MOUSE_BUTTON || (modifiers & B_COMMAND_KEY);
    // A clicked link whose page is open: its tab (#731). A page's
    // window.open() names no button; it may wait for the window it opened.
    if (!background && button == B_PRIMARY_MOUSE_BUTTON && message.GetBool("user_gesture", false)
        && GoToOpenTab(url, message.GetUInt32("container", opener->container), opener->id)) {
        BWebKitView::DeclineNewPage(identifier);
        return;
    }
    int32 index = -1;
    for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == opener->id) index = int32(i) + 1;
    if (background && opener->id == fSelected) index = BackgroundTabIndex();
    // The engine names the opener's container; the page is already of it.
    const int64 openerID = opener->id, before = fNextID;
    CreateTab(shown, !background, nullptr, index, 0, 0, identifier, message.GetUInt32("container", opener->container));
    NoteOpener(before, openerID);
}

void BrowserWindow::LinkOpenRequested(const BMessage& message)
{
    const char* url = nullptr;
    if (message.FindString("url", &url) != B_OK || !*url) return;
    const int32 modifiers = message.GetInt32("modifiers", 0);
    // The link's tab opens in the container of the page it is on.
    BMessenger sender;
    message.FindMessenger("view", &sender);
    const auto* opener = FindTab(sender);
    const uint32 container = opener ? opener->container : 0;
    const int64 openerID = opener ? opener->id : 0, before = fNextID;
    // A rule sends the link elsewhere (#715). A private window keeps it.
    if (message.GetBool("routed", false)) {
        auto* page = FindTab(sender);
        if (!page) return;
        if (fPrivate || page->offTheRecord) {
            LoadForPage(*page, url);
            return;
        }
        BMessage route(kRouteLink);
        route.AddString("url", url);
        be_app->PostMessage(&route);
        return;
    }
    // A click with the preview modifiers (#645), or a pinned tab's link to
    // another site (#632): a preview over the tab, else a tab beside it.
    if (message.GetBool("preview", false) || message.GetBool("outside", false)) {
        if (!opener || opener->id == fPreview.page) return;
        if (const auto target = PreviewTarget(*opener, url); !target.empty()) {
            CreateTab(target, true, nullptr, -1, 0, 0, 0, container, false, opener->id);
            return;
        }
        if (opener->offTheRecord && requestotr::OnSite(url, opener->offTheRecord->site)) fNewTabVisit = opener->offTheRecord;
        int32 index = -1;
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == opener->id) index = int32(i) + 1;
        CreateTab(url, true, nullptr, index, 0, 0, 0, container);
        NoteOpener(before, openerID);
        return;
    }
    if (OpenInMainWindow(url, !(modifiers & B_SHIFT_KEY), container)) return;
    // A link of an off-the-record visit's site opens in the visit (#345).
    if (opener && opener->offTheRecord && requestotr::OnSite(url, opener->offTheRecord->site)) fNewTabVisit = opener->offTheRecord;
    // Shift brings the new tab to the front, as in other browsers.
    if (modifiers & B_SHIFT_KEY) {
        int32 index = -1;
        for (size_t i = 0; i < fTabs.size(); ++i) if (fTabs[i].id == fSelected) index = int32(i) + 1;
        CreateTab(url, true, nullptr, index, 0, 0, 0, container);
    } else CreateTab(url, false, nullptr, BackgroundTabIndex(), 0, 0, 0, container);
    NoteOpener(before, openerID);
}

void BrowserWindow::LinkHovered(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    auto* tab = FindTab(sender);
    if (!tab || tab->id != fSelected) return;
    fHoveredLink = message.GetString("url", "");
    // The status bar shows where a link goes, as in WebPositive, but not the
    // buttons of Summit's own pages (summit-archive: and the like).
    if (fHoveredLink.starts_with("summit-")) fHoveredLink.clear();
    if (fHoveredLink.empty()) ShowTabStatus(*tab);
    else fStatus->SetText(fHoveredLink.c_str());
}

void BrowserWindow::WebKitFindResult(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    auto* tab = FindTab(sender);
    const char* query = nullptr;
    if (!tab || tab->id != fSelected || message.FindString("query", &query) != B_OK
        || !query || std::strcmp(query, fFindText->Text())) return;
    int32 error;
    if (message.FindInt32("error", &error) != B_OK) return;
    if (error != B_OK) {
        fStatus->SetText("Could not search this page.");
        return;
    }
    bool found;
    if (message.FindBool("found", &found) == B_OK)
        fStatus->SetText(found ? "Match found" : "No matches");
}

void BrowserWindow::WebKitStateChanged(const BMessage& message)
{
    BMessenger sender;
    if (message.FindMessenger("view", &sender) != B_OK) return;
    auto* tab = FindTab(sender);
    if (!tab) return;
    const std::string titleBefore = tab->title;
    if (message.what == B_WEBKIT_PROCESS_EXITED && message.HasString("reason")) {
        // The engine's second notice says why the process ended.
        ProcessExitReason(*tab, message.GetString("reason", ""));
        return;
    }
    if (message.what == B_WEBKIT_PROCESS_EXITED) {
        CancelTranslation(*tab);
        tab->translation = {};
        tab->processExited = true;
        tab->freezer.Reset();
        tab->loading = false;
        tab->progress = 0;
        tab->keepScreenAwake = false;
        if (tab->id == fSelected) UpdateKeepScreenAwake();
        int32 error;
        tab->processError = message.FindInt32("error", &error) == B_OK && error != B_OK
            ? "Could not initialize the web page: " + std::string(std::strerror(error))
            : "The page process exited. Reload to try again.";
        if (tab->id == fSelected && !tab->endedForSite) fStatus->SetText(tab->processError.c_str());
        RefreshChrome();
        return;
    }
    if (int32 process = 0; message.FindInt32("processID", &process) == B_OK) tab->processID = process;
    if (uint64 page = 0; message.FindUInt64("pageIdentifier", &page) == B_OK) tab->pageIdentifier = page;
    bool closeInvalidated = false;
    if (message.FindBool("closeApprovalInvalidated", &closeInvalidated) == B_OK) {
        // Still being asked, or closing: the answer to that comes first.
        if (tab->closeRequested || (tab->closeApproved && fCloseCommitPending)) tab->closeOvertaken = closeInvalidated;
        else if (closeInvalidated && fClosingWindow && tab->closeApproved && !AskCloseAgain(*tab)) InvalidateWindowClose();
    }
    const char* value = nullptr;
    uint64 generation;
    // Error fields are a copied snapshot, never a native pointer into WebKit.
    // Older generations may still carry ordinary progress/close state, but
    // cannot restore a previous navigation's load error.
    if (message.FindUInt64("loadGeneration", &generation) == B_OK && generation >= tab->loadGeneration) {
        if (generation != tab->loadGeneration) {
            tab->waitsSince = system_time();
            tab->askedToSignIn = false;
            // Not for http after an https try that the person left with Cancel.
            if (const std::string to = message.GetString("url", ""); !to.starts_with("http://") || tab->url != "https://" + to.substr(7))
                ForgetProxyCancel(tab->id);
            TypedLoadStarted(*tab, message.GetString("url", ""));
            CancelTranslation(*tab);
            tab->translation = {};
            tab->readerRequest = 0;
            tab->readerExtracting = false;
            tab->readerAvailable = false;
            // A new page: the last one's blocked pop-ups and its video are gone.
            tab->blockedPopup.clear();
            tab->blockedPopupOrigin.clear();
            tab->blockedPopups = 0;
            if (tab->insecureFormToken) BWebKitView::ReplyToScriptMessage(std::exchange(tab->insecureFormToken, 0), "");
            tab->insecureDownloadURL.clear();
            tab->drmKeySystem.clear();
            tab->pipToken.clear();
            tab->ResetMedia();
            if (tab->id == fSelected) {
                // The link under the pointer belonged to the page that goes.
                fHoveredLink.clear();
                RefreshNoticeBar();
            }
        }
#if SUMMIT_MODERN_WEBKIT
        if (generation != tab->loadGeneration && fSwipeOwner == tab->id) FinishSwipe(false);
#endif
        tab->loadGeneration = generation;
        tab->httpStatus = message.GetInt32("httpStatus", 0);
        fAutoPipControl.PageGone(uint64_t(tab->id));
        if (tab->id == fSelected) {
            ReplacePageChanged();
            PageToolsLeavePage();
        }
        tab->connectionCertificate.MakeEmpty();
        message.FindMessage("connectionCertificate", &tab->connectionCertificate);
        if (message.FindString("loadOutcome", &value) == B_OK && value) tab->loadOutcome = value;
        // A navigation that failed or was cancelled leaves no visit to classify.
        if (tab->loadOutcome == "failed" || tab->loadOutcome == "cancelled" || tab->loadOutcome == "process-exited") tab->nextTransition = 0;
        bool failed = false;
        if (message.FindBool("loadError", &failed) == B_OK) {
            if (!failed) tab->certificate.reset();
            tab->loadError.clear();
            tab->loadErrorDescription.clear();
            tab->loadErrorDomain.clear();
            tab->loadErrorURL.clear();
            tab->loadErrorCode = 0;
            tab->loadErrorProvisional = false;
            if (failed) {
                if (message.FindString("loadErrorDescription", &value) == B_OK && value) tab->loadErrorDescription = value;
                if (message.FindString("loadErrorDomain", &value) == B_OK && value) tab->loadErrorDomain = value;
                if (message.FindString("loadErrorURL", &value) == B_OK && value) tab->loadErrorURL = value;
                message.FindInt32("loadErrorCode", &tab->loadErrorCode);
                message.FindBool("loadErrorProvisional", &tab->loadErrorProvisional);
            }
            if (failed && MediaTookOverLoad(*tab, message, generation)) {
                tab->loadErrorDescription.clear();
                tab->loadErrorDomain.clear();
                tab->loadErrorURL.clear();
                tab->loadErrorCode = 0;
                tab->loadErrorProvisional = false;
            } else if (failed) {
                tab->loadError = tab->loadErrorProvisional ? "Could not load " : "Loading was interrupted for ";
                tab->loadError += tab->loadErrorURL.empty() ? "this page" : tab->loadErrorURL;
                bool certificateFailed = false;
                if (message.FindBool("loadErrorCertificate", &certificateFailed) == B_OK && certificateFailed) {
                    Tab::CertificateProblem problem;
                    problem.url = tab->loadErrorURL;
                    problem.host = message.GetString("loadErrorCertificateHost", "");
                    problem.sha256 = message.GetString("loadErrorCertificateSHA256", "");
                    problem.subject = message.GetString("loadErrorCertificateSubject", "");
                    problem.issuer = message.GetString("loadErrorCertificateIssuer", "");
                    problem.problem = message.GetString("loadErrorCertificateProblem", "");
                    problem.names = message.GetString("loadErrorCertificateNames", "");
                    problem.validFrom = message.GetDouble("loadErrorCertificateValidFrom", 0);
                    problem.validUntil = message.GetDouble("loadErrorCertificateValidUntil", 0);
                    problem.generation = generation;
                    // Only a page the user asked for is worth a question; a
                    // failed request after the page committed stays in the status.
                    problem.asked = !tab->loadErrorProvisional || problem.host.empty() || problem.sha256.empty();
                    // Every later snapshot of the same load repeats its error;
                    // it was already asked about (or answered).
                    if (tab->certificate && tab->certificate->generation == generation
                        && tab->certificate->sha256 == problem.sha256)
                        problem.asked = tab->certificate->asked;
                    tab->certificate = std::move(problem);
                    tab->loadError += ": the server's certificate is not trusted"
                        + (tab->certificate->problem.empty() ? std::string() : " (" + tab->certificate->problem + ")") + ".";
                } else {
                    tab->loadError += ": " + (tab->loadErrorDescription.empty()
                        ? std::string("The request failed.") : tab->loadErrorDescription);
                }
                tab->loadError += " Enter the address again to retry.";
                // Keep native status text on one line; retain the original
                // diagnostic strings separately in the state probe.
                for (auto& character : tab->loadError)
                    if (static_cast<unsigned char>(character) < 0x20 || character == 0x7f) character = ' ';
            }
        }
    }
    // The engine has no address for the blank page of a tab a page opened: a
    // load that was stopped or refused there leaves that page.
    if (message.FindString("url", &value) == B_OK && value && !*value && tab->hasPage) value = "about:blank";
    else if (message.FindString("url", &value) != B_OK) value = nullptr;
    if (value && *value) {
        tab->readerActive = !tab->readerURL.empty() && tab->readerURL == value;
        const std::string before = tab->url;
        tab->url = StoredURL(value);
        // Pointed at after the load began, on the page that is gone now. (A
        // page that only changes its own address keeps its links.)
        if (bool loading = false; tab->id == fSelected && tab->url != before
            && message.FindBool("loading", &loading) == B_OK && loading)
            fHoveredLink.clear();
        // Once for a load: its page may change its own address afterwards.
        if (bool loading = false; tab->questionGeneration != tab->loadGeneration
            && tab->url.substr(0, tab->url.find('#')) != before.substr(0, before.find('#'))
            && message.FindBool("loading", &loading) == B_OK && loading) {
            tab->questionGeneration = tab->loadGeneration;
            PageLeft(*tab);
        }
        UpdateBookmarkQueryLocation(*tab, value);
        ApplySiteZoom(*tab);
        if (const std::string host = linkprivacy::HostOf(tab->url);
            host != linkprivacy::HostOf(before) || host != tab->lookAlikeCheckedHost) {
            tab->lookAlikeCheckedHost = host;
            CheckLookAlike(*tab);
        }
    }
    // An unloaded tab keeps the title it had until its page loads.
    if (message.FindString("title", &value) == B_OK && value && (*value || tab->deferredURL.empty())) {
        const auto before = tab->title;
        bool loads = false;
        tab->title = *value ? value : tab->url == "summit:home" ? "Start page"
            : tab->url == "about:blank" && message.FindBool("loading", &loads) == B_OK && loads ? "Loading…" : WithoutUserInfo(tab->url);
#if SUMMIT_MODERN_WEBKIT
        if (tab->httpStatus < 400 && tab->title != before && *value) TypedAddressLanded(*tab, tab->url, tab->title, true);
#endif
        if (tab->title != before && tab->devTools.IsValid()) {
            BMessage page(kDeveloperToolsPage);
            page.AddString("title", tab->title.c_str());
            tab->devTools.SendMessage(&page);
        }
    }
    const bool wasLoading = tab->loading;
    message.FindBool("loading", &tab->loading);
    if (tab->loading && !wasLoading) {
        tab->loadStartedAt = tab->waitsSince = system_time();
        tab->loadFinishedAt = 0;
        tab->askedToSignIn = false;
    }
    else if (!tab->loading && wasLoading) {
        tab->loadFinishedAt = system_time();
#if SUMMIT_MODERN_WEBKIT
        // Its new entry in the back/forward list, for the session (#627).
        UpdateSessionState(*tab);
#endif
    }
    message.FindBool("canGoBack", &tab->back);
    message.FindBool("canGoForward", &tab->forward);
    const bool capturingBefore[] = { tab->capturingCamera, tab->capturingMicrophone, tab->capturingScreen };
    message.FindBool("capturingCamera", &tab->capturingCamera);
    message.FindBool("capturingMicrophone", &tab->capturingMicrophone);
    message.FindBool("capturingScreen", &tab->capturingScreen);
    const bool mutedBefore[] = { tab->cameraMuted, tab->microphoneMuted, tab->screenMuted };
    message.FindBool("cameraMuted", &tab->cameraMuted);
    message.FindBool("microphoneMuted", &tab->microphoneMuted);
    message.FindBool("screenMuted", &tab->screenMuted);
    {
        // The capture bar follows what the page captures and what is paused (#439).
        const bool captures = tab->capturingCamera || tab->capturingMicrophone || tab->capturingScreen;
        const bool mutedChanged = mutedBefore[0] != tab->cameraMuted || mutedBefore[1] != tab->microphoneMuted
            || mutedBefore[2] != tab->screenMuted;
        const bool kindsChanged = capturingBefore[0] != tab->capturingCamera || capturingBefore[1] != tab->capturingMicrophone
            || capturingBefore[2] != tab->capturingScreen;
        if (captures != tab->captureShown || (captures && mutedChanged)) {
            tab->captureShown = captures;
            RefreshNoticeBar();
        }
        // The address field's capture icons.
        if (tab->id == fSelected && (kindsChanged || mutedChanged)) RefreshChrome();
#if SUMMIT_MODERN_WEBKIT
        // The Deskbar indicator (#439).
        ReportCaptureTabs();
#endif
    }
    const bool wasPlaying = tab->playingAudio;
    message.FindBool("playingAudio", &tab->playingAudio);
#if SUMMIT_MODERN_WEBKIT
    // Energy Saver keeps an answer to a sent form loaded (#626).
    message.FindBool("postPage", &tab->postPage);
#endif
    // What it plays, for the tab menu (#144): asked again when it starts
    // playing or its title changes (the next track of a playlist).
    if (tab->view && tab->playingAudio && (!wasPlaying || tab->title != titleBefore))
        tab->view->EvaluateJavaScriptIsolated("(() => { const m = navigator.mediaSession && navigator.mediaSession.metadata;"
            " if (!m || !m.title) return ''; return m.artist ? m.title + ' — ' + m.artist : m.title; })()",
            BMessenger(this), kNowPlayingQuery, tab->loadGeneration);
    message.FindBool("audioMuted", &tab->audioMuted);
    ApplySiteMute(*tab);
    // The engine's text zoom first: a site's text size (#637), set below,
    // is newer than this report.
    double zoom;
    if (message.FindDouble("textZoom", &zoom) == B_OK && std::isfinite(zoom)) tab->textZoom = zoom;
    // The page's colours (#643), its media for the media card (#646) and
    // its site's text size (#637).
    LookStateChanged(*tab, message, wasPlaying);
    message.FindBool("softwareRendering", &tab->softwareRendering);
    if (tab->softwareRendering && !fSoftwareRenderingNoticeShown) {
        fSoftwareRenderingNoticeShown = true;
        fSoftwareRenderingNoticePending = true;
        RefreshNoticeBar();
    }
    if (message.FindBool("keepScreenAwake", &tab->keepScreenAwake) == B_OK && tab->id == fSelected)
        UpdateKeepScreenAwake();
    double progress;
    if (message.FindDouble("progress", &progress) == B_OK && std::isfinite(progress))
        tab->progress = static_cast<float>(std::clamp(progress, 0.0, 1.0));
#if SUMMIT_MODERN_WEBKIT
    // The progress passes its first tenth when a page is committed.
    if (const bool shown = tab->loading ? tab->progress > 0.11f : tab->loadOutcome == "succeeded" || tab->loadOutcome == "idle";
        shown && *message.GetString("url", "")) {
        tab->hasPage = true;
        tab->shownPage = tab->url;
        if ((tab->loading || tab->loadOutcome == "succeeded") && tab->url.starts_with("http")) {
            tab->answeredURL = tab->url;
            tab->answeredTitle = tab->title;
        }
    }
    if (tab->loadGeneration > tab->askedGeneration && (!tab->loading || tab->progress > 0.11f)) tab->askedURL.clear();
    if (tab->loadGeneration > tab->loadStartGeneration && (!tab->loading || tab->progress > 0.11f)) {
        tab->loadStart = LoadStart::Page;
        if (tab->hasPage && tab->loadOutcome != "failed" && tab->loadOutcome != "cancelled") {
            tab->formRefused = false;
            if (!tab->safetyView) tab->unsentForm.clear();
        }
    }
#endif
    // pageZoom is the window's own: it sets every change, and the engine's
    // report can predate the latest one.
    if (tab->loading) {
        tab->processExited = false;
        tab->processError.clear();
        if (tab->crashView) RemoveCrashView(*tab);
        tab->exitReason.clear();
        tab->exitedInBackground = false;
    }
    uint64 successSequence;
    bool internalPageLoaded = false;
    if (message.FindUInt64("loadSuccessSequence", &successSequence) == B_OK
        && successSequence > tab->loadSuccessSequence) {
        tab->loadSuccessSequence = successSequence;
#if SUMMIT_MODERN_WEBKIT
        RunSiteScript(*tab);
        if (fPageMinimap && !fMobile) ApplyPageMinimap(*tab);
#endif
        const char* successURL = nullptr;
        const char* successTitle = nullptr;
        if (message.FindString("loadSuccessURL", &successURL) == B_OK && successURL && *successURL
            && message.FindString("loadSuccessTitle", &successTitle) == B_OK && successTitle) {
            const auto stored = StoredURL(successURL);
            const bool errorDocument = message.GetInt32("loadSuccessHTTPStatus", 0) >= 400;
            const PageRecord visit { stored, errorDocument ? "" : successTitle };
            if (errorDocument) fTypedWatch.Closed(tab->id);
            else TypedAddressLanded(*tab, stored, successTitle, false);
            // Private windows leave no history. A navigation the window did
            // not start (a link, the page's own) is a link visit.
            const uint32 transition = std::exchange(tab->nextTransition, 0);
            if (!Unrecorded(*tab) && tab->readerURL != successURL) {
                // A link (not a typed address or a bookmark) came from the tab's last page.
                const uint32 type = transition ? transition : 1;
                const int64 recorded = RecordVisit(*tab, visit, type, type == 1 ? tab->lastVisit : 0);
                if (recorded) tab->lastVisit = recorded;
            }
            internalPageLoaded = stored == kHistoryPage || stored == kBookmarksPage || stored == kReadingListPage
                || stored == kPrivacyReportPage || stored == kFeedsPage || stored == kArchivePage;
        }
    }
    const char* successfulURL = nullptr;
    if (!Unrecorded(*tab) && !tab->readerActive && tab->loadOutcome == "succeeded"
        && message.FindString("loadSuccessURL", &successfulURL) == B_OK && successfulURL
        && tab->httpStatus < 400 && StoredURL(successfulURL) == tab->url
        // Every later state message of the page (progress, audio, a script's
        // title) came here and walked the whole history under the profile
        // lock: only a new address or title is looked up (#217).
        && tab->historyTitleKey != tab->url + '\n' + tab->title) {
        tab->historyTitleKey = tab->url + '\n' + tab->title;
        TitlePinOf(*tab);
        const std::string url = WithoutUserInfo(tab->url), title = tab->title; // as the history keeps it
        std::optional<PageRecord> retitled;
        fShared->ChangeHistory(HistoryContainer(*tab), [&](Profile& records) {
            bool changed = false;
            for (auto& page : records.history)
                if (page.url == url && page.title != title) {
                    // Not for the address shown until the page has a title.
                    if (!title.empty() && title != url && !retitled) retitled = page;
                    page.title = title;
                    changed = true;
                }
            return changed;
        }, BMessenger(this), true);
        // history.onTitleChanged (#386): pages set their title after the
        // visit is recorded, so it is sent from here, as Firefox does.
        if (retitled && !fShared->HasOwnHistory(HistoryContainer(*tab))) {
            retitled->title = title;
            const auto item = HistoryItemJSON(*retitled);
            fWebKitContext->NotifyHistoryChanged("titleChanged",
                nlohmann::json({{"id", item["id"]}, {"url", url}, {"title", title}}).dump().c_str());
        }
    }
    // The Back and Forward menus' entries, when what they list may have changed.
    std::string backForwardKey = tab->url + '\n' + tab->title + (tab->back ? "\nb" : "\n") + (tab->forward ? "f" : "")
        + (tab->loading ? "l" : "");
    if (backForwardKey != tab->backForwardKey) {
        tab->backForwardKey = std::move(backForwardKey);
        tab->view->GetBackForwardList(BMessenger(this), static_cast<uint64>(tab->id));
    }
    UpdateLoadErrorView(*tab);
    NoteHeldPageLoad(*tab);
    ReadingListTabUpdated(*tab);
    UpdateSafetyWarning(*tab);
    if (tab->id == fSelected) {
        // Also when it was stopped with Escape in the field: the address of
        // the page that stays, not that of the one that did not come.
        ShowPageAddress(tab->ShownURL());
        ShowTabStatus(*tab);
        if (tab->certificate && !tab->certificate->asked) AskAboutCertificate(*tab);
        ProbeReader(*tab);
        ProbeTranslation(*tab);
#if SUMMIT_MODERN_WEBKIT
        // It may show another tab's sign-in question, or not any longer.
        if (!fAuthentications.empty()) {
            PutAwaySheets();
            ShowAuthenticationPrompt();
        }
#endif
    }
#if SUMMIT_MODERN_WEBKIT
    ProbeFeeds(*tab);
#endif
    // Back or Forward to a built-in page shows the copy from when it was
    // written (or the page cache's); bring it up to date once it has loaded.
    // Only then: any other state change may be the start of a navigation away.
    if (internalPageLoaded && !tab->loading) RefreshInternalPage(*tab);
    UpdateStoreOffer(*tab);
    RefreshChrome();
    if (NavigationTraceEnabled() && tab->id == fSelected && NavigationTraceStart()
        && system_time() - NavigationTraceStart() < 60000000) {
        // Each change of what the tab shows while a traced navigation runs.
        static std::string last;
        char line[400];
        std::snprintf(line, sizeof(line), "loading=%d progress=%.2f outcome=%s url=%.200s", tab->loading, tab->progress,
            tab->loadOutcome.c_str(), tab->url.c_str());
        if (last != line) {
            last = line;
            NavigationTrace("tab state %s", line);
        }
    }
}

void BrowserWindow::ProbeReader(Tab& tab)
{
    if (fClosingWindow || tab.closeQueued || tab.closeRequested || tab.closeApproved
        || tab.loading || tab.processExited || !tab.loadError.empty() || tab.readerActive
        || tab.loadOutcome != "succeeded" || !tab.loadGeneration
        || tab.readerProbedGeneration == tab.loadGeneration
        || !(tab.url.starts_with("https://") || tab.url.starts_with("http://"))) return;
    tab.readerProbedGeneration = tab.loadGeneration;
    const auto& source = ReaderProbeScript();
    if (source.empty()) return;
    tab.readerRequest = ++fReaderRequest;
    tab.readerGeneration = tab.loadGeneration;
    tab.readerRequestURL = tab.url;
    tab.readerExtracting = false;
    tab.view->EvaluateJavaScriptIsolated(source.c_str(), BMessenger(this), tab.readerRequest, tab.readerGeneration);
}

void BrowserWindow::RefreshDownloadsButton()
{
    if (fDownloadsButton) fDownloadsButton->SetSummary(DownloadList::Default().Summarize(fPrivate, fTor));
}

void BrowserWindow::ToggleDownloadsPanel(bool open)
{
    if (fDownloadsPanel.IsValid()) {
        if (!open) CloseDownloadsPanel();
        return;
    }
    // A click on the button while the panel was open took the focus from the
    // panel, which closed; the click is done with.
    if (!open && fDownloadsPanelClosedAt && system_time() - fDownloadsPanelClosedAt < 500000) {
        fDownloadsPanelClosedAt = 0;
        return;
    }
    if (!fDownloadsButton) return;
    // Under the button, or at the window's corner while the toolbar is hidden.
    BRect anchor = fDownloadsButton->IsHidden(fDownloadsButton)
        ? BRect(Frame().right - 8, Frame().top + 8, Frame().right - 8, Frame().top + 8)
        : fDownloadsButton->ConvertToScreen(fDownloadsButton->Bounds());
    float width = 0;
    if (fMobile) {
        // The width of the window, under its top bar.
        const BRect frame = Frame();
        const float top = fMobileUI.top->ConvertToScreen(fMobileUI.top->Bounds()).bottom;
        anchor = BRect(frame.left, top, frame.right, top);
        width = frame.Width();
    }
    fDownloadsPanelMenus = std::make_shared<std::atomic<bool>>(false);
    auto* panel = new DownloadsPanel(this, fPrivate, anchor, fDownloadsPanelMenus, width, open);
    fDownloadsPanelByItself = open;
    fDownloadsPanel = BMessenger(panel);
    panel->Show();
}

void BrowserWindow::CloseDownloadsPanel(bool wait)
{
    if (fDownloadsPanelMenus) fDownloadsPanelMenus->store(true);
    if (wait) {
        if (fDownloadsPanel.LockTarget()) {
            BLooper* looper = nullptr;
            fDownloadsPanel.Target(&looper);
            looper->Quit();
        }
    } else if (fDownloadsPanel.IsValid()) fDownloadsPanel.SendMessage(B_QUIT_REQUESTED);
    fDownloadsPanel = {};
}

std::string BrowserWindow::StoreItemIdentifier(const ExtensionStoreItem& item)
{
    if (item.store == ExtensionStoreItem::Store::Chrome) return item.identifier;
    auto found = fStoreItems.find(item.identifier);
    return found == fStoreItems.end() ? std::string() : found->second.identifier;
}

std::string BrowserWindow::WindowZoomKey(const std::string& url) const
{
    auto key = ZoomKey(url);
    // A Tor window's zooms are its session's own (#462): neither the
    // profile's nor the private windows'.
    return fTor && !key.empty() ? SharedProfile::kTorZoomPrefix + key : key;
}

bool BrowserWindow::AppNetworkMatches(const Tab& tab) const
{
    if (fPrivate || fTor || tab.offTheRecord) return false;
    if (!tab.container) return true;
    return fShared->Read([&](const Profile& profile) { return !profile.containerProxies.contains(tab.container); });
}

void BrowserWindow::UpdateStoreOffer(Tab& tab)
{
    // A new document has no card; one is put in once it has loaded.
    if (tab.loading || tab.processExited) {
        tab.storeOffer.clear();
        return;
    }
    // No card in a Tor window, which has no extensions (docs/tor-windows.md).
    const auto item = fExtensionsEnabled && !fTor && tab.loadError.empty() && tab.storeOfferDismissed != tab.url
        ? ParseExtensionStoreURL(tab.url) : std::nullopt;
    std::optional<StoreOffer> offer;
    std::string wanted;
    if (item) {
        std::string name = StoreItemNameFromTitle(tab.title);
        bool known = true;
        if (item->store == ExtensionStoreItem::Store::Firefox) {
            auto& identity = fStoreItems[item->identifier];
            // Looked up over the profile's network: only for a tab whose own
            // requests go that way (a private window's card waits for one).
            if (!identity.asked && AppNetworkMatches(tab)) {
                identity.asked = true;
                std::thread([item = *item, target = BMessenger(this)] {
                    std::string identifier, name, error;
                    bool extension = true;
                    BMessage resolved(kStoreItemResolved);
                    resolved.AddString("slug", item.identifier.c_str());
                    if (ResolveFirefoxStoreItem(item, identifier, name, extension, error)) {
                        resolved.AddString("identifier", identifier.c_str());
                        resolved.AddString("name", name.c_str());
                        resolved.AddBool("extension", extension);
                    } else std::fprintf(stderr, "Summit: could not look up %s on Firefox Add-ons: %s\n",
                        item.identifier.c_str(), error.c_str());
                    target.SendMessage(&resolved);
                }).detach();
            }
            // Until Mozilla's API answers (or where it is not asked: private
            // windows), the page's title tells an extension from a theme, so
            // that the dialog comes up with the page. Not when an installed
            // extension has the same name: the API will tell whether it is it.
            const auto installed = fShared->InstalledExtensions();
            const bool installedName = std::any_of(installed.begin(), installed.end(),
                [&](const auto& entry) { return !name.empty() && entry.second.name == name; });
            if (identity.resolved && !identity.identifier.empty()) known = identity.extension;
            else known = StoreTitleShowsExtension(tab.title) && (!installedName || identity.resolved);
            if (!identity.name.empty()) name = identity.name;
        }
        if (known) {
            const auto installed = fShared->InstalledExtensions();
            const bool firefox = item->store == ExtensionStoreItem::Store::Firefox;
            offer = StoreOffer { name, false, false, fStoreOfferToken, item->identifier,
                firefox ? kFirefoxStoreName : kChromeStoreName };
            if (auto found = installed.find(StoreItemIdentifier(*item)); found != installed.end()) {
                offer->installed = true;
                offer->disabled = !found->second.enabled;
                if (offer->name.empty()) offer->name = found->second.name;
            }
            wanted = tab.url + '\n' + offer->name + '\n' + (offer->installed ? offer->disabled ? "off" : "on" : "-");
        }
    }
    if (wanted == tab.storeOffer) return;
    tab.storeOffer = wanted;
    const auto script = StoreOfferScript(offer ? &*offer : nullptr);
    tab.view->EvaluateJavaScriptIsolated(script.c_str(), BMessenger(this), ++fReaderRequest, tab.loadGeneration, true);
}

void BrowserWindow::StoreItemResolved(const BMessage& message)
{
    const std::string slug = message.GetString("slug", "");
    auto& identity = fStoreItems[slug];
    identity.resolved = true;
    identity.identifier = message.GetString("identifier", "");
    identity.name = message.GetString("name", "");
    identity.extension = message.GetBool("extension", true);
    for (auto& tab : fTabs) {
        const auto item = ParseExtensionStoreURL(tab.url);
        if (item && item->store == ExtensionStoreItem::Store::Firefox && item->identifier == slug) UpdateStoreOffer(tab);
    }
    RefreshChrome();
}

bool BrowserWindow::StoreOfferChosen(Tab& tab, const std::string& url)
{
    if (url.compare(0, std::strlen(kStoreOfferScheme) + 1, std::string(kStoreOfferScheme) + ":") != 0) return false;
    const auto choice = ParseStoreOfferLink(url);
    const auto item = ParseExtensionStoreURL(tab.url);
    // Only the card's own links, on the page it was put in.
    if (!choice || choice->token != fStoreOfferToken || !item || !fExtensionsEnabled || tab.storeOffer.empty()) return true;
    if (choice->action == "dismiss") {
        tab.storeOfferDismissed = tab.url;
        UpdateStoreOffer(tab);
    } else if (choice->action == "install") {
        BMessage request(kExtensionStoreInstall);
        request.AddMessenger("window", BMessenger(this));
        request.AddString("url", tab.url.c_str());
        be_app->PostMessage(&request);
    } else {
        BMessage show(kShowExtensions);
        show.AddString("extension_identifier", StoreItemIdentifier(*item).c_str());
        be_app->PostMessage(&show);
    }
    return true;
}

void BrowserWindow::ToggleReader()
{
    auto* tab = ActiveTab();
    if (!tab || tab->loading || tab->processExited || tab->readerExtracting) return;
    if (tab->readerActive) {
        Navigate(tab->readerSource);
        return;
    }
    if (!tab->readerAvailable || !PrepareNavigation()) return;
    const auto& source = ReaderExtractScript();
    if (source.empty()) { fStatus->SetText("Reader mode resources are unavailable."); return; }
    SettleTranslation(*tab);
    tab->readerRequest = ++fReaderRequest;
    tab->readerGeneration = tab->loadGeneration;
    tab->readerRequestURL = tab->url;
    tab->readerExtracting = true;
    tab->view->EvaluateJavaScriptIsolated(source.c_str(), BMessenger(this), tab->readerRequest, tab->readerGeneration);
    fStatus->SetText("Preparing Reader mode…");
    RefreshChrome();
}

void BrowserWindow::ReaderResult(const BMessage& message)
{
    BMessenger view;
    if (message.FindMessenger("view", &view) != B_OK) return;
    auto* tab = FindTab(view);
    if (!tab || !tab->readerRequest || tab->readerRequest != message.GetUInt64("identifier", 0)) return;
    const bool extracting = std::exchange(tab->readerExtracting, false);
    tab->readerRequest = 0;
    if (fClosingWindow || tab->closeQueued || tab->closeRequested || tab->closeApproved
        || tab->loading || tab->processExited || tab->readerGeneration != tab->loadGeneration
        || tab->readerGeneration != message.GetUInt64("generation", 0) || tab->readerRequestURL != tab->url) {
        RefreshChrome();
        return;
    }
    const std::string value = message.GetString("result", "");
    if (!extracting) {
        tab->readerAvailable = !message.HasString("error") && value == "true";
        // The first check answers openInReaderMode, article or not.
        if (std::exchange(tab->openInReader, false) && tab->readerAvailable && tab->id == fSelected && !tab->readerActive) {
            ToggleReader();
            return;
        }
        // Always Reader on this site (#639), once per page.
        if (tab->readerAutoShown != tab->url) tab->readerAutoShown.clear();
        if (tab->readerAvailable && tab->id == fSelected && !tab->readerActive && tab->readerAutoShown.empty()
            && ShieldChoicesFor(CrossSiteCookieSite(tab->url), Unrecorded(*tab)).shields.readerAlways) {
            ToggleReader();
            return;
        }
        RefreshChrome();
        return;
    }
    auto unavailable = [&] {
        tab->readerAvailable = false;
        if (tab->id == fSelected) fStatus->SetText("Reader mode could not find an article on this page.");
        RefreshChrome();
    };
    if (message.HasString("error") || value.empty() || value.size() > 4000000) { unavailable(); return; }
    const auto article = nlohmann::json::parse(value, nullptr, false);
    if (!article.is_object() || !article.contains("url") || !article["url"].is_string()
        || article["url"].get<std::string>() != tab->url || !article.contains("html") || !article["html"].is_string()) {
        unavailable(); return;
    }
    auto html = article["html"].get<std::string>();
    auto url = tab->readerSource == tab->url ? tab->readerURL : NewReaderURL();
    if (html.empty() || html.size() > 3500000 || url.empty()) { unavailable(); return; }
    // Keep one article per tab, in memory. Stale requests cannot retrieve a
    // previous tab's article, and private browsing creates no reader files.
    tab->readerSource = tab->url;
    // Not opened by itself again for this page (#639).
    tab->readerAutoShown = tab->url;
    tab->readerURL = std::move(url);
    tab->readerOriginals[tab->readerURL] = tab->readerSource;
    tab->readerHTML = std::move(html);
    tab->view->LoadURL(tab->readerURL.c_str());
}

void BrowserWindow::ReaderResource(const BMessage& message)
{
    const auto identifier = message.GetUInt64("identifier", 0);
    BMessenger view;
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    const char* url = message.GetString("url", "");
    if (!tab || !message.GetBool("main_frame", false) || std::strcmp(message.GetString("method", ""), "GET")) {
        BWebKitView::FailURLSchemeRequest(identifier, "This Reader article is no longer available.");
        return;
    }
    if (tab->readerHTML.empty() || tab->readerURL != url) {
        if (auto found = tab->readerOriginals.find(url); found != tab->readerOriginals.end())
            tab->view->LoadURL(found->second.c_str());
        BWebKitView::FailURLSchemeRequest(identifier, "Opening the original article.");
        return;
    }
    BMessage headers;
    for (auto [name, value] : { std::pair { "Cache-Control", "no-store" },
            { "Content-Security-Policy", "default-src 'none'; img-src https: http:; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'" },
            { "Referrer-Policy", "no-referrer" }, { "X-Content-Type-Options", "nosniff" } }) {
        headers.AddString("name", name);
        headers.AddString("value", value);
    }
    const auto html = WithReaderLook(tab->readerHTML, fReaderLook);
    BWebKitView::RespondToURLSchemeRequest(identifier, 200, "text/html; charset=utf-8", &headers, html.data(), html.size());
}

void BrowserWindow::ShowCertificate()
{
    auto* tab = ActiveTab();
    if (!tab || fCertificateButton->IsHidden(fCertificateButton)) return;
    if (InsecurePage(tab->url)) {
        auto* alert = new BAlert("Not secure", ("Your connection to " + DisplayText(AddressHost(tab->url), 120) + " is not secure.\n\n"
            "This page was sent without encryption (http). Others on the network can read and change it, and read what "
            "you type into it: don't enter passwords, card numbers or other private details. Summit does not save or fill "
            "in passwords on such pages.").c_str(), "OK");
        alert->SetFlags(alert->Flags() | B_CLOSE_ON_ESCAPE);
        alert->Go(nullptr);
        return;
    }
    if (fCertificateWindow.IsValid()) { fCertificateWindow.SendMessage(kShowCertificate); return; }
    auto* window = new CertificateInfoWindow(tab->connectionCertificate, Frame());
    fCertificateWindow = BMessenger(window);
    fCertificateTab = tab->id;
    fCertificateGeneration = tab->loadGeneration;
    fCertificateVerified = tab->connectionCertificate.GetBool("verified", false);
    fCertificateMixedContent = tab->connectionCertificate.GetBool("mixedContent", false);
    window->Show();
}

void BrowserWindow::AskAboutCertificate(Tab& tab)
{
    if (!tab.certificate || tab.certificate->asked) return;
    auto& problem = *tab.certificate;
    problem.asked = true;
    auto date = [](double seconds) {
        if (!(seconds > 0)) return std::string("?");
        const time_t time = static_cast<time_t>(seconds);
        struct tm local {};
        char text[64];
        if (!localtime_r(&time, &local) || !std::strftime(text, sizeof text, "%e %B %Y", &local)) return std::string("?");
        std::string result = text;
        return result.erase(0, result.find_first_not_of(' '));
    };
    std::string fingerprint;
    for (size_t i = 0; i + 1 < problem.sha256.size(); i += 2) {
        if (!fingerprint.empty()) fingerprint += i % 32 ? ":" : "\n    ";
        for (char digit : problem.sha256.substr(i, 2)) fingerprint += static_cast<char>(std::toupper(static_cast<unsigned char>(digit)));
    }
    // A host the user accepted another certificate for (#409): its identity
    // changed, as SSH says, which is more than a certificate it can't check.
    auto lower = [](std::string text) {
        for (auto& character : text) character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
        return text;
    };
    const bool changed = !fPrivate && fShared->Read([&](const Profile& profile) {
        for (const auto& saved : profile.trustedCertificates)
            if (saved.host == lower(problem.host) && saved.sha256 != lower(problem.sha256)
                && !TrustedCertificateExpired(saved, std::time(nullptr))) return true;
        return false;
    });
    std::string text;
    if (changed)
        text = "The identity of " + problem.host + " has changed.\n\n"
            "You accepted a different certificate for " + problem.host + " before. The device may have been reset "
            "or given a new certificate, or someone may be impersonating it to read what you send it.\n\n"
            "Continue only if you know why the certificate changed.\n\n";
    else {
        text = "This connection to " + problem.host + " is not private.\n\n"
            "Summit could not verify the server's certificate";
        text += problem.problem.empty() ? "." : ": " + problem.problem + ".";
        text += " Someone could be impersonating " + problem.host + " to read what you send it.\n\n"
            "Continue only if you know this device or site, such as your own router, and trust the network you "
            "are on. Summit will then remember this certificate for " + problem.host + " for a week, and not ask "
            "again unless the certificate changes.\n\n";
        // Tor windows: as Tor Browser, a temporary exception for the Tor
        // session only, in memory (#513).
        if (fTor)
            text.replace(text.find("for a week"), 10, "until the last Tor window closes");
        else if (fPrivate)
            text.replace(text.find("for a week"), 10, "until this window's session ends");
        else if (tab.offTheRecord)
            text.replace(text.find("for a week"), 10, "until this off-the-record visit ends");
    }
    // The certificate's names are the server's text (#440).
    if (!problem.subject.empty()) text += "Issued to: " + DisplayText(problem.subject, 200) + "\n";
    if (!problem.issuer.empty()) text += "Issued by: " + DisplayText(problem.issuer, 200) + "\n";
    if (!problem.names.empty()) text += "Valid for: " + DisplayText(problem.names, 400) + "\n";
    text += "Valid from " + date(problem.validFrom) + " to " + date(problem.validUntil) + "\n";
    if (!fingerprint.empty()) text += "SHA-256: " + fingerprint + "\n";
    auto* alert = new BAlert(changed ? "Certificate changed" : "Certificate not trusted", text.c_str(), "Go back",
        ("Continue to " + problem.host).c_str(), nullptr, B_WIDTH_FROM_LABEL, B_STOP_ALERT);
    alert->SetShortcut(0, B_ESCAPE);
    alert->SetDefaultButton(alert->ButtonAt(0));
    auto* reply = new BMessage(kCertificateDecision);
    reply->AddInt64("tab", tab.id);
    reply->AddUInt64("generation", problem.generation);
    alert->Go(new BInvoker(reply, this));
}

void BrowserWindow::CertificateDecision(const BMessage& message)
{
    const int64 id = message.GetInt64("tab", -1);
    auto* found = FindTabByID(id);
    if (!found || !found->certificate
        || found->certificate->generation != message.GetUInt64("generation", 0)) return;
    const auto problem = *found->certificate;
    if (message.GetInt32("which", 0) != 1) {
        if (found->id == fSelected) fStatus->SetText(("Did not continue to " + problem.host + ".").c_str());
        return;
    }
    // Trust it in this window's context before the page is asked for again
    // (both go to the engine's thread in this order), then everywhere else.
    if (found->offTheRecord) {
        // An off-the-record visit's choice stays in its session (#345).
        found->offTheRecord->context->AllowServerCertificate(problem.host.c_str(), problem.sha256.c_str());
        found->certificate.reset();
        found->loadError.clear();
        LoadForPage(*found, problem.url);
        if (found->id == fSelected) ShowTabStatus(*found);
        return;
    }
    fWebKitContext->AllowServerCertificate(problem.host.c_str(), problem.sha256.c_str());
    BMessage trust(kTrustCertificate);
    trust.AddString("host", problem.host.c_str());
    trust.AddString("sha256", problem.sha256.c_str());
    trust.AddString("subject", problem.subject.c_str());
    // A private or Tor window's choice stays in its own session (#409).
    trust.AddBool("private", fPrivate);
    be_app->PostMessage(&trust);
    found->certificate.reset();
    found->loadError.clear();
    LoadForPage(*found, problem.url);
    if (found->id == fSelected) ShowTabStatus(*found);
}

void BrowserWindow::ShowTabStatus(const Tab& tab)
{
    const bool noticed = !tab.notice.empty() && system_time() < tab.noticeUntil;
    const char* text = !fHoveredLink.empty() && tab.id == fSelected ? fHoveredLink.c_str()
        : tab.processExited ? tab.processError.c_str()
        : !tab.loadError.empty() ? tab.loadError.c_str()
        : noticed ? tab.notice.c_str()
        : tab.loading ? "Loading…" : "Ready";
    fStatus->SetText(text);
    fStatus->SetToolTip(tab.loadError.empty() && !tab.processExited && !noticed ? nullptr : text);
}
#else
void BrowserWindow::NavigationRequested(const BString& url, BWebView* view)
{
    // This is a notification for a navigation WebKit has already started.
    // Starting another load here would continually restart the same request.
    if (view == CurrentWebView() && !fAddress->TextView()->IsFocus())
        fAddress->SetText(DisplayURL(StoredURL(url)).c_str());
}
void BrowserWindow::NewWindowRequested(const BString& url, bool primary) { CreateTab(url.String(), primary); }
void BrowserWindow::NewPageCreated(BWebView* view, BRect, bool, bool, bool activate) { CreateTab("about:blank", activate, view); }
void BrowserWindow::CloseWindowRequested(BWebView* view) { if (auto* tab = FindTab(view)) CloseTab(tab->id); }
void BrowserWindow::LoadNegotiating(const BString& url, BWebView* view)
{
    if (auto* tab = FindTab(view)) { tab->loading = true; tab->progress = 0.03f; }
    (void)url;
    if (view == CurrentWebView()) fStatus->SetText("Connecting…");
    RefreshChrome();
}
void BrowserWindow::LoadCommitted(const BString& url, BWebView* view)
{
    if (auto* tab = FindTab(view)) { tab->url = StoredURL(url); UpdateBookmarkQueryLocation(*tab, url); }
    if (view == CurrentWebView() && !fAddress->TextView()->IsFocus())
        fAddress->SetText(DisplayURL(StoredURL(url)).c_str());
}
void BrowserWindow::LoadProgress(float progress, BWebView* view)
{
    if (auto* tab = FindTab(view)) {
        tab->progress = std::clamp(progress / 100.0f, 0.0f, 1.0f);
        if (tab->progress >= 1.0f) tab->loading = false;
    }
    if (progress >= 100 && view == CurrentWebView()) {
        if (auto* tab = FindTab(view)) ShowTabStatus(*tab);
        else fStatus->SetText("Ready");
    }
    RefreshChrome();
}
void BrowserWindow::LoadFailed(const BString&, BWebView* view)
{
    if (auto* tab = FindTab(view)) tab->loading = false;
    if (view == CurrentWebView()) fStatus->SetText("The page could not be loaded");
    RefreshChrome();
}
void BrowserWindow::LoadFinished(const BString& url, BWebView* view)
{
    if (auto* tab = FindTab(view)) {
        // BWebWindow calls this at DOM readiness, before images and other
        // resources finish. Completion arrives through LoadProgress(100).
        tab->url = StoredURL(url);
        UpdateBookmarkQueryLocation(*tab, url);
        const PageRecord visit { tab->url, tab->title };
        RecordVisit(*tab, visit);
        RefreshInternalPage(*tab);
    }
    RefreshChrome();
}
void BrowserWindow::MainDocumentError(const BString&, const BString& error, BWebView* view)
{
    if (view == CurrentWebView()) fStatus->SetText(error.String());
}
void BrowserWindow::TitleChanged(const BString& title, BWebView* view)
{
    if (auto* tab = FindTab(view)) {
        tab->title = title.String();
        const std::string url = WithoutUserInfo(tab->url), title = tab->title; // as the history keeps it
        fShared->Change([&](Profile& profile) -> uint32 {
            for (auto& page : profile.history) if (page.url == url) page.title = title;
            return 0;
        }, BMessenger(this), false);
    }
    RefreshChrome();
}
void BrowserWindow::StatusChanged(const BString& status, BWebView* view)
{
    if (view == CurrentWebView()) fStatus->SetText(status.String());
}
void BrowserWindow::NavigationCapabilitiesChanged(bool back, bool forward, bool, BWebView* view)
{
    // The loader can still report "can stop" while dispatching its final
    // progress notification. It is not a new loading transition.
    if (auto* tab = FindTab(view)) { tab->back = back; tab->forward = forward; }
    RefreshChrome();
}
#endif
}
