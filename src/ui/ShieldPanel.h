#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Button.h>
#include <Window.h>
#include <set>
#include <string>

class BCheckBox;
class BGroupView;
class BListView;
class BMenuField;
class BScrollView;
class BStringView;

namespace summit {
// The shield button and its panel (#319). The button (and the mobile
// field's shield) sends kToggleShieldPanel to the window. The window sends
// the panel kShieldPanelState (BrowserWindow::ShieldState) when it opens and
// whenever the page's protections or the site's choices change; the panel
// sends the window kShieldChange ("permission", "state": a
// kSitePermissionChange for the site, after which the window reloads the
// page) and kShieldPanelClosed ("deactivated": it lost the focus).
constexpr uint32 kToggleShieldPanel = 'sdpn';
constexpr uint32 kShieldPanelClosed = 'sdpc';
constexpr uint32 kShieldChange = 'sdch';
constexpr uint32 kShieldPanelState = 'sdps';
// Forget This Site… (#328): the window asks, then the application forgets.
constexpr uint32 kForgetSiteRequested = 'sdfr';

// A shield, drawn in rect: filled, or only outlined with a slash when the
// site's shields are down.
void DrawShield(BView* view, BRect rect, rgb_color ink, bool down);
// The count on the button's corner ("99+" above 99); nothing for 0.
void DrawShieldBadge(BView* view, BRect bounds, size_t count, bool down);

// In the address field, before the lock: the page's count of requests
// stopped (blocked, served a stand-in, or cloaked trackers) as a badge, and
// a hollow shield while the site's shields are down.
class ShieldButton final : public BButton {
public:
    ShieldButton();
    void SetState(size_t count, bool down);
    void Draw(BRect update) override;
    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override;
    BSize MinSize() override;
    BSize MaxSize() override;
    BSize PreferredSize() override;
private:
    void UpdateToolTip();
    size_t fCount = 0;
    bool fDown = false;
    bool fHover = false;
};

// The panel: the site, the "Shields for this site" switch, what was blocked
// on the page by site and why, a hidden cookie notice with "Show it on this
// site", and the site's other choices under Advanced. A window of its own
// under the button, closed when it loses the focus, like the downloads
// panel. Each change reloads the page (the window does).
class ShieldPanel final : public BWindow {
public:
    // anchor: the button's frame on the screen; a width (the mobile view's)
    // makes the panel that wide, under the anchor's left edge. state: the
    // first kShieldPanelState.
    ShieldPanel(BWindow* owner, BRect anchor, const BMessage& state, float width = 0);
    void MessageReceived(BMessage*) override;
    void WindowActivated(bool active) override;
    bool QuitRequested() override;
private:
    void ShowState(const BMessage&);
    void Change(const char* permission, int32 state);
    void Place();
    BMessenger fOwner;
    BRect fAnchor;
    float fWidth = 0;
    BStringView* fSite;
    // Compatibility mode (#628): its switch, what it changes, and Reset.
    BCheckBox* fCompatibility;
    BStringView* fCompatibilityNote;
    BButton* fCompatibilityReset;
    BCheckBox* fSwitch;
    BStringView* fSummary;
    BListView* fList;
    BScrollView* fScroll;
    BGroupView* fCookieNotice;
    BCheckBox* fAdvancedToggle;
    BGroupView* fAdvanced;
    BMenuField* fBlocking;
    BMenuField* fCookies;
    BCheckBox* fScripts;
    BCheckBox* fFingerprinting;
    BCheckBox* fHttpsOnly;
    BStringView* fHttpsState;
    bool fHttpsEverywhere = false;
    BCheckBox* fHardened;
    bool fHardenedDefault = false;
    BCheckBox* fLinkTracking;
    BMenuField* fForget;
    // #639: the site's user agent and web fonts, and Reader view always.
    BMenuField* fUserAgent;
    BMenuField* fWebFonts;
    BCheckBox* fReader;
    BButton* fForgetSite;
    BStringView* fPrivateNote;
    // The state shown, so that unchanged updates leave the list (and where
    // it is scrolled) alone, and the menus' choices (a choice made again
    // changes nothing).
    std::string fShownRows;
    int32 fBlockingState = -1, fCookiesState = -1, fForgetState = -1, fUserAgentState = -1, fWebFontsState = -1;
    bool fWasActive = false;
    bool fDeactivated = false;
};
}
#endif
