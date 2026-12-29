// Mouse gestures and the extra mouse buttons (#717; the rules are
// core/MouseGestures.h). The window sees the mouse before the page does: a
// right press is held back until it is a drawing, which the page never
// hears of, or a click, which the page then gets as it was.
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/Commands.h"
#include "core/Profile.h"
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <WebKit/WebKitView.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

namespace summit {
namespace {
// On messages given back to the page.
constexpr const char* kGivenBack = "summit:gesture-passed";
constexpr const char* kLineScript = R"js((() => {
    const W = %.1f, points = [%s];
    let trail = window.__summitTrail;
    if (!trail) {
        const host = document.createElement('div');
        host.setAttribute('aria-hidden', 'true');
        host.style.cssText = 'all:initial;position:fixed;inset:0;width:100vw;height:100vh;margin:0;padding:0;border:0;'
            + 'overflow:hidden;background:none;pointer-events:none;z-index:2147483647';
        const make = name => document.createElementNS('http://www.w3.org/2000/svg', name);
        const svg = make('svg'), lines = [['#fff', 7], ['#2a78d6', 4]].map(([color, width]) => {
            const line = make('polyline');
            for (const [key, value] of Object.entries({ fill: 'none', stroke: color, 'stroke-width': width, 'stroke-linecap': 'round', 'stroke-linejoin': 'round' }))
                line.setAttribute(key, value);
            svg.append(line);
            return line;
        });
        svg.setAttribute('width', '100%%');
        svg.setAttribute('height', '100%%');
        host.attachShadow({ mode: 'closed' }).append(svg);
        document.documentElement.append(host);
        try { host.popover = 'manual'; host.showPopover(); } catch { }
        trail = window.__summitTrail = { host, lines };
    }
    const scale = innerWidth / W;
    const text = points.map(([x, y]) => (x * scale).toFixed(1) + ',' + (y * scale).toFixed(1)).join(' ');
    for (const line of trail.lines) line.setAttribute('points', text);
})())js";
constexpr const char* kEndScript = "window.__summitTrail?.host.remove(); delete window.__summitTrail;";

double LogicalScale() { return std::max(1.0, be_plain_font->Size() / 12.0); }

// The strokes and what they do, over the bottom of the page.
class GestureLabel final : public BWindow {
public:
    explicit GestureLabel(BWindow* owner)
        : BWindow(BRect(0, 0, 60, 20), "Mouse gesture", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
            B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_AVOID_FRONT | B_AVOID_FOCUS | B_AUTO_UPDATE_SIZE_LIMITS)
    {
        AddToSubset(owner);
        fText = new BStringView("gesture", "");
        fText->SetFont(be_bold_font);
        fText->SetAlignment(B_ALIGN_CENTER);
        BLayoutBuilder::Group<>(this).SetInsets(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING).Add(fText);
    }
    void ShowText(const std::string& text, BRect page)
    {
        fText->SetText(text.c_str());
        const BSize size = GetLayout()->PreferredSize();
        ResizeTo(size.width, size.height);
        MoveTo(std::floor(page.left + (page.Width() - size.width) / 2), std::floor(page.bottom - size.height - 24 * LogicalScale()));
        if (IsHidden()) Show();
    }
    // Its owner quits it.
    bool QuitRequested() override { return false; }

private:
    BStringView* fText;
};
}

// Middle-click autoscroll (#718) is the engine's, which has it off by itself.
// A message of its own: an engine that does not know a setting refuses the
// others that come with it.
void BrowserWindow::ApplyAutoscroll(BWebKitView* view)
{
    if (!view) return;
    BMessage settings;
    settings.AddBool("middleClickAutoscroll", mouse::Autoscrolls(fMouse, false));
    view->SetPageSettings(settings);
}

void BrowserWindow::ReadMousePreferences()
{
#ifdef B_WEBKIT_HAS_WHEEL_OBSERVER
    const bool swipe = fMouse.historySwipe;
#endif
    const bool scrolled = mouse::Autoscrolls(fMouse, false);
    fMouse = fShared->Read([](const Profile& profile) { return profile.mouse; });
#ifdef B_WEBKIT_HAS_WHEEL_OBSERVER
    if (swipe != fMouse.historySwipe) {
        FinishSwipe(false);
        for (auto& tab : fTabs)
            if (tab.view && tab.extensionViewOrigin.empty()) tab.view->SetWheelObserver(fMouse.historySwipe);
    }
#endif
    if (mouse::Autoscrolls(fMouse, false) != scrolled) {
        for (auto& tab : fTabs) ApplyAutoscroll(tab.view);
        ApplyAutoscroll(fSidebarView);
    }
}

void BrowserWindow::WheelResult(const BMessage& result)
{
    BMessenger view;
    Tab* tab = result.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    if (!tab || tab != ActiveTab() || !tab->view || result.GetUInt64("generation", 0) != tab->loadGeneration) return;
    if (!IsActive() || !fMouse.historySwipe || !result.GetBool("fingers", false)) {
        FinishSwipe(false);
        return;
    }
    fSwipeOwner = tab->id;
    fHistorySwipe.Result(result.GetDouble("dx", 0), result.GetDouble("dy", 0), true,
        result.GetBool("handled", true), result.GetBool("pending", true), tab->back, tab->forward, false, system_time() / 1000);
    const auto text = fHistorySwipe.Label();
    if (!text.empty() && !fSwipeLabel) fSwipeLabel = new GestureLabel(this);
    if (fSwipeLabel && fSwipeLabel->Lock()) {
        if (!text.empty()) static_cast<GestureLabel*>(fSwipeLabel)->ShowText(text, tab->view->ConvertToScreen(tab->view->Bounds()));
        else if (!fSwipeLabel->IsHidden()) fSwipeLabel->Hide();
        fSwipeLabel->Unlock();
    }
    BMessage done(kFinishHistorySwipe);
    done.AddUInt64("serial", ++fSwipeSerial);
    if (!result.GetBool("pending", true))
        BMessageRunner::StartSending(BMessenger(this), &done, result.GetBool("end", false) ? 1 : HistorySwipe::kPause * 1000, 1);
}

void BrowserWindow::FinishSwipe(bool commit)
{
    const int direction = fHistorySwipe.End();
    ++fSwipeSerial;
    if (fSwipeLabel && fSwipeLabel->Lock()) {
        if (!fSwipeLabel->IsHidden()) fSwipeLabel->Hide();
        fSwipeLabel->Unlock();
    }
    if (direction && commit && IsActive() && fMouse.historySwipe && ActiveTab() && ActiveTab()->id == fSwipeOwner)
        PostMessage(direction < 0 ? kBack : kForward);
    fSwipeOwner = 0;
}

void BrowserWindow::DrawGesture(bool more)
{
    auto* tab = FindTabByID(fGestureTab);
    if (!tab || !tab->view) return;
    if (!more) {
        if (fGestureDrawn) tab->view->EvaluateJavaScriptIsolated(kEndScript, BMessenger(), 0, tab->loadGeneration, true);
        fGestureDrawn = 0;
        fGestureShown.clear();
        if (fGestureLabel && fGestureLabel->Lock()) {
            if (!fGestureLabel->IsHidden()) fGestureLabel->Hide();
            fGestureLabel->Unlock();
        }
        return;
    }
    if (const auto strokes = fGesture.Strokes(); strokes != fGestureShown) {
        fGestureShown = strokes;
        const auto* command = commands::Find(fGesture.Action(fMouse));
        const std::string text = (strokes == "?" ? "" : mouse::StrokeArrows(strokes) + "  ") + (command ? std::string(command->label) : "No command");
        if (!fGestureLabel) fGestureLabel = new GestureLabel(this);
        if (fGestureLabel->Lock()) {
            static_cast<GestureLabel*>(fGestureLabel)->ShowText(text, tab->view->ConvertToScreen(tab->view->Bounds()));
            fGestureLabel->Unlock();
        }
    }
    // The trail is drawn by the page's process, a frame at a time.
    const bigtime_t now = system_time();
    if (now - fGestureDrawn < 16000) return;
    fGestureDrawn = now;
    std::string points;
    const double scale = LogicalScale();
    char point[48];
    for (const auto& [x, y] : fGesture.Points()) {
        std::snprintf(point, sizeof point, "[%.0f,%.0f],", x * scale, y * scale);
        points += point;
    }
    std::vector<char> script(std::strlen(kLineScript) + points.size() + 32);
    std::snprintf(script.data(), script.size(), kLineScript, tab->view->Bounds().Width() + 1, points.c_str());
    tab->view->EvaluateJavaScriptIsolated(script.data(), BMessenger(), 0, tab->loadGeneration, true);
}

void BrowserWindow::QuitGestureLabel()
{
    if (auto* label = std::exchange(fSwipeLabel, nullptr); label && label->Lock()) label->Quit();
    if (auto* label = std::exchange(fGestureLabel, nullptr); label && label->Lock()) label->Quit();
}

void BrowserWindow::CancelGesture()
{
    if (!fGesture.Active()) return;
    fGesture.Cancel();
    DrawGesture(false);
    // The page hears nothing of this press, its release included.
    fGestureOver = true;
}

bool BrowserWindow::GestureMouse(BMessage& message, BHandler* handler)
{
    const bool active = fGesture.Active();
    if (active && message.what == B_KEY_DOWN && message.GetString("bytes", "")[0] == B_ESCAPE) {
        CancelGesture();
        return true;
    }
    if (active && message.what == B_MOUSE_WHEEL_CHANGED) {
        CancelGesture();
        return true;
    }
    if (message.what != B_MOUSE_DOWN && message.what != B_MOUSE_MOVED && message.what != B_MOUSE_UP) return false;
    if (message.GetBool(kGivenBack, false)) return false;
    const uint32 buttons = uint32(message.GetInt32("buttons", 0));
    if (fGestureOver) {
        // Until every button is up; a press without the others is a new one.
        if (message.what == B_MOUSE_UP && !buttons) { fGestureOver = false; return true; }
        if (message.what != B_MOUSE_DOWN || (buttons & (buttons - 1))) return true;
        fGestureOver = false;
    }
    auto* view = dynamic_cast<BWebKitView*>(handler);
    if (message.what == B_MOUSE_DOWN) {
        if (active) {
            // Another button while drawing.
            CancelGesture();
            return true;
        }
        Tab* tab = nullptr;
        for (auto& candidate : fTabs) if (view && candidate.view == view) tab = &candidate;
        if (!tab || fMobile || tab->id == fPreview.source) return false;
        // The buttons past the third: 4 and 5 are usually back and forward.
        for (int button = 4; button <= 8; ++button) {
            if (buttons != 1u << (button - 1)) continue;
            const auto command = mouse::CommandForButton(fMouse, button);
            if (command.empty() || fPointerLocked) return false;
            FocusTileUnder(handler);
            fGestureOver = true;
            PerformCommand(command);
            return true;
        }
        if (!fMouse.gestures || buttons != B_SECONDARY_MOUSE_BUTTON || fPointerLocked || fFullScreenTab
            || (message.GetInt32("modifiers", 0) & (B_SHIFT_KEY | B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY))) return false;
        BPoint where;
        if (message.FindPoint("be:view_where", &where) != B_OK) return false;
        FocusTileUnder(handler);
        fLastMouseDown = system_time();
        fGestureTab = tab->id;
        fGesturePress = message;
        fGesture.Begin(where.x / LogicalScale(), where.y / LogicalScale());
        // The moves outside the page as well.
        view->SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
        return true;
    }
    if (!active) return false;
    auto* tab = FindTabByID(fGestureTab);
    if (!tab || !tab->view) {
        CancelGesture();
        return true;
    }
    if (message.what == B_MOUSE_MOVED) {
        // The button went up where no message came from (see DispatchMessage
        // for the first moments after a click that activates the window).
        if (!(buttons & B_SECONDARY_MOUSE_BUTTON) && system_time() - fLastMouseDown > 1000000) {
            CancelGesture();
            fGestureOver = false;
            return true;
        }
        BPoint where;
        if (message.FindPoint("screen_where", &where) != B_OK) return true;
        tab->view->ConvertFromScreen(&where);
        if (fGesture.Move(where.x / LogicalScale(), where.y / LogicalScale())) DrawGesture(true);
        return true;
    }
    // The button is up.
    const auto command = fGesture.End(fMouse);
    DrawGesture(false);
    if (command) {
        PerformCommand(*command);
        return true;
    }
    if (fGesture.WasGesture()) return true;
    // A right click: the page gets it now, where it was made.
    BMessage release(message);
    for (BMessage* event : { &fGesturePress, &release }) event->AddBool(kGivenBack, true);
    PostMessage(&fGesturePress, tab->view);
    // The engine drops mouse events that wait while a menu is being made; a
    // hand leaves a moment between the two as well.
    BMessageRunner::StartSending(BMessenger(tab->view), &release, 80000, 1);
    return true;
}

} // namespace summit
#endif
