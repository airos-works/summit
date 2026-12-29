#include "ShieldPanel.h"
#include "FontSize.h"
#if SUMMIT_MODERN_WEBKIT
#include "Chrome.h"
#include "Messages.h"
#include "core/Profile.h"
#include <Application.h>
#include <CheckBox.h>
#include <ControlLook.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <ListItem.h>
#include <StringItem.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Screen.h>
#include <ScrollBar.h>
#include <ScrollView.h>
#include <Shape.h>
#include <String.h>
#include <StringView.h>
#include <algorithm>
#include <cmath>
#include <tuple>
#include <vector>

namespace summit {
namespace {
// The panel's own controls (to the panel).
constexpr uint32 kSwitchToggled = 'sdsw', kAdvancedToggled = 'sdad', kBlockingChosen = 'sdbl', kCookiesChosen = 'sdck',
    kScriptsToggled = 'sdjs', kFingerprintingToggled = 'sdfp', kHttpsOnlyToggled = 'sdhs', kHardenedToggled = 'sdhd', kShowCookieNotice = 'sdcn',
    kPrivacySettings = 'sdpv', kLinkTrackingToggled = 'sdlt', kForgetChosen = 'sdfc', kForgetSiteAsked = 'sdfs',
    kUserAgentChosen = 'sdua', kWebFontsChosen = 'sdwf', kReaderToggled = 'sdrd', kCompatibilityToggled = 'sdcm',
    kCompatibilityReset = 'sdcr';
// What Compatibility mode changes (#628).
constexpr const char* kCompatibilityChanges = "Blocking, cross-site cookie and fingerprinting protection, "
    "the site's own user agent and web font choices, and extensions are off for this site.";
// The list shows this many rows before it scrolls.
constexpr int kShownRows = 9;
// Advanced stays open once opened, until Summit quits.
bool sAdvancedShown = false;

rgb_color Mix(rgb_color a, rgb_color b, float amount)
{
    auto channel = [&](uint8 x, uint8 y) { return static_cast<uint8>(x + (y - x) * amount); };
    return make_color(channel(a.red, b.red), channel(a.green, b.green), channel(a.blue, b.blue));
}

// A row of the list: a site (bold) with how many of its requests were
// stopped, or one of its reasons, indented, with its own count. A string
// item so that screen readers have every row's text, drawn or not.
class ProtectionRow final : public BStringItem {
public:
    ProtectionRow(std::string text, int32 count, bool site)
        : BStringItem(count > 0 ? (text + ", " + std::to_string(count)).c_str() : text.c_str(), site ? 0 : 1),
          fText(std::move(text)), fCount(count), fSite(site) { }
    void Update(BView* owner, const BFont* font) override
    {
        BStringItem::Update(owner, font);
        font_height height;
        font->GetHeight(&height);
        SetHeight(std::ceil(height.ascent + height.descent + height.leading) + 5);
    }
    void DrawItem(BView* owner, BRect frame, bool) override
    {
        const rgb_color background = ui_color(B_LIST_BACKGROUND_COLOR);
        const rgb_color text = ui_color(B_LIST_ITEM_TEXT_COLOR);
        owner->SetHighColor(background);
        owner->FillRect(frame);
        owner->SetFont(fSite ? be_bold_font : be_plain_font);
        font_height height;
        owner->GetFontHeight(&height);
        const float baseline = std::floor(frame.top + (frame.Height() + 1 - (height.ascent + height.descent)) / 2 + height.ascent);
        const float inset = be_control_look->DefaultLabelSpacing();
        const float indent = fSite ? inset : inset * 3;
        const std::string count = fCount > 0 ? std::to_string(fCount) : std::string();
        const float countWidth = count.empty() ? 0 : owner->StringWidth(count.c_str()) + inset;
        BString label(fText.c_str());
        owner->TruncateString(&label, fSite ? B_TRUNCATE_MIDDLE : B_TRUNCATE_END,
            std::max(10.0f, frame.Width() - indent - inset - countWidth));
        owner->SetLowColor(background);
        owner->SetHighColor(fSite ? text : Mix(text, background, 0.15f));
        owner->DrawString(label.String(), BPoint(frame.left + indent, baseline));
        if (!count.empty()) {
            owner->SetHighColor(Mix(text, background, 0.35f));
            owner->DrawString(count.c_str(), BPoint(frame.right - inset - owner->StringWidth(count.c_str()), baseline));
        }
        owner->SetFont(be_plain_font);
    }
private:
    std::string fText;
    int32 fCount;
    bool fSite;
};

void SetShown(BView* view, bool shown)
{
    if (shown == view->IsHidden(view)) {
        if (shown) view->Show();
        else view->Hide();
    }
}

BMenuItem* ChoiceItem(const char* label, uint32 what, int32 state)
{
    auto* message = new BMessage(what);
    message->AddInt32("state", state);
    return new BMenuItem(label, message);
}

void MarkChoice(BMenuField* field, int32 state)
{
    BMenu* menu = field->Menu();
    for (int32 i = 0; i < menu->CountItems(); ++i) {
        BMenuItem* item = menu->ItemAt(i);
        if (item->Message() && item->Message()->GetInt32("state", -100) == state) item->SetMarked(true);
    }
}
}

void DrawShield(BView* view, BRect rect, rgb_color ink, bool down)
{
    // A shield as tall as rect and five sixths as wide, in its middle.
    const float height = rect.Height();
    const float width = std::floor(height * 5 / 6);
    const float left = std::floor(rect.left + (rect.Width() - width) / 2), right = left + width;
    const float top = rect.top, bottom = rect.bottom;
    const float middle = (left + right) / 2;
    const float shoulder = top + height * 0.16f, side = top + height * 0.48f;
    // BShape::BezierTo takes its control points as BPoint*.
    BShape shape;
    shape.MoveTo(BPoint(middle, top));
    BPoint toRight[3] = { BPoint(middle + width * 0.22f, top + height * 0.1f), BPoint(right - width * 0.12f, shoulder),
        BPoint(right, shoulder) };
    shape.BezierTo(toRight);
    shape.LineTo(BPoint(right, side));
    BPoint toBottom[3] = { BPoint(right, top + height * 0.76f), BPoint(middle + width * 0.22f, top + height * 0.92f),
        BPoint(middle, bottom) };
    shape.BezierTo(toBottom);
    BPoint toLeft[3] = { BPoint(middle - width * 0.22f, top + height * 0.92f), BPoint(left, top + height * 0.76f),
        BPoint(left, side) };
    shape.BezierTo(toLeft);
    shape.LineTo(BPoint(left, shoulder));
    BPoint toTop[3] = { BPoint(left + width * 0.12f, shoulder), BPoint(middle - width * 0.22f, top + height * 0.1f),
        BPoint(middle, top) };
    shape.BezierTo(toTop);
    shape.Close();
    const drawing_mode mode = view->DrawingMode();
    const float pen = view->PenSize();
    view->SetDrawingMode(B_OP_ALPHA);
    view->SetHighColor(ink);
    // app_server draws a shape where the pen is: rect is in view coordinates.
    view->MovePenTo(B_ORIGIN);
    if (down) {
        // Hollow and struck through: the site's protections are off.
        view->SetPenSize(std::max(1.0f, height / 12));
        view->StrokeShape(&shape);
        view->StrokeLine(BPoint(left - width * 0.1f, top + height * 0.1f), BPoint(right + width * 0.1f, bottom - height * 0.05f));
    } else {
        view->FillShape(&shape);
        // The right half lighter, as shields are drawn: it reads as one at
        // small sizes, not as a blot.
        BShape half;
        half.MoveTo(BPoint(middle, top + height * 0.14f));
        BPoint halfRight[3] = { BPoint(middle + width * 0.18f, top + height * 0.2f), BPoint(right - width * 0.2f, shoulder + height * 0.06f),
            BPoint(right - width * 0.12f, shoulder + height * 0.07f) };
        half.BezierTo(halfRight);
        half.LineTo(BPoint(right - width * 0.12f, side));
        BPoint halfBottom[3] = { BPoint(right - width * 0.12f, top + height * 0.72f), BPoint(middle + width * 0.16f, top + height * 0.84f),
            BPoint(middle, top + height * 0.88f) };
        half.BezierTo(halfBottom);
        half.Close();
        view->SetHighColor(Mix(ink, view->LowColor(), 0.45f));
        view->MovePenTo(B_ORIGIN);
        view->FillShape(&half);
    }
    view->SetPenSize(pen);
    view->SetDrawingMode(mode);
}

void DrawShieldBadge(BView* view, BRect bounds, size_t count, bool down)
{
    if (!count || down) return;
    const std::string text = count > 99 ? "99+" : std::to_string(count);
    BFont font(be_bold_font);
    font.SetSize(9 * FontScale());
    view->SetFont(&font);
    const float width = std::max(Scaled(12), view->StringWidth(text.c_str()) + 4);
    const BRect rect(bounds.right - width, bounds.top + 1, bounds.right, bounds.top + Scaled(12));
    const drawing_mode mode = view->DrawingMode();
    view->SetDrawingMode(B_OP_ALPHA);
    view->SetHighColor(196, 64, 28);
    view->FillRoundRect(rect, 3, 3);
    view->SetHighColor(255, 255, 255);
    view->SetLowColor(196, 64, 28);
    view->DrawString(text.c_str(), BPoint(rect.left + std::floor((rect.Width() + 1 - view->StringWidth(text.c_str())) / 2), rect.top + Scaled(9)));
    view->SetDrawingMode(mode);
    view->SetFont(be_plain_font);
}

ShieldButton::ShieldButton() : BButton("shield", "", new BMessage(kToggleShieldPanel))
{
    UpdateToolTip();
}

void ShieldButton::SetState(size_t count, bool down)
{
    if (count == fCount && down == fDown) return;
    fCount = count;
    fDown = down;
    UpdateToolTip();
    Invalidate();
}

void ShieldButton::UpdateToolTip()
{
    if (fDown) SetToolTip("Shields are down for this site");
    else if (!fCount) SetToolTip("Shields — nothing blocked on this page");
    else SetToolTip(("Shields — " + std::to_string(fCount) + (fCount == 1 ? " request" : " requests") + " blocked on this page").c_str());
}

void ShieldButton::Draw(BRect update)
{
    const auto colors = ChromeColorsFor(this);
    rgb_color ink;
    if (HaikuInterfaceStyle()) {
        // As ToolButton draws its frame: a real Haiku push button.
        BRect rect = Bounds();
        uint32 flags = be_control_look->Flags(this);
        if (fHover && IsEnabled()) flags |= BControlLook::B_HOVER;
        be_control_look->DrawButtonFrame(this, rect, update, colors.control, colors.panel, flags);
        be_control_look->DrawButtonBackground(this, rect, update, colors.control, flags);
        SetLowColor(colors.control);
        ink = colors.controlText;
    } else {
        if (!ThemeBehind(this)) {
            SetHighColor(colors.panel);
            FillRect(Bounds());
        }
        if (Value() || IsFocus() || fHover) {
            SetHighColor(Mix(colors.panel, colors.text, Value() ? 0.16f : 0.09f));
            FillRoundRect(Bounds().InsetByCopy(2, 2), 5, 5);
        }
        SetLowColor(colors.panel);
        ink = colors.text;
    }
    // Down: the colour of a disabled control's label.
    if (fDown) ink = Mix(ink, LowColor(), 0.55f);
    const float size = std::min(Scaled(16), std::floor(Bounds().Height() - 8));
    const BPoint offset = Value() ? BPoint(1, 1) : BPoint(0, 0);
    const float x = std::floor((Bounds().Width() + 1 - size) / 2) - (fCount && !fDown ? 2 : 0);
    const float y = std::floor((Bounds().Height() + 1 - size) / 2);
    DrawShield(this, BRect(x, y, x + size, y + size).OffsetByCopy(offset), ink, fDown);
    DrawShieldBadge(this, Bounds(), fCount, fDown);
}

void ShieldButton::MouseMoved(BPoint where, uint32 transit, const BMessage* drag)
{
    const bool hover = transit == B_ENTERED_VIEW || transit == B_INSIDE_VIEW;
    if (hover != fHover) {
        fHover = hover;
        Invalidate();
    }
    BButton::MouseMoved(where, transit, drag);
}

// The address field sizes it (as its other buttons).
BSize ShieldButton::MinSize() { return BSize(Scaled(28), 20); }
BSize ShieldButton::MaxSize() { return BSize(Scaled(28), B_SIZE_UNLIMITED); }
BSize ShieldButton::PreferredSize() { return BSize(Scaled(28), Scaled(26)); }

ShieldPanel::ShieldPanel(BWindow* owner, BRect anchor, const BMessage& state, float width)
    : BWindow(BRect(0, 0, 100, 100), "Shields", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
        B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE
            | B_WILL_ACCEPT_FIRST_CLICK | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fOwner(owner), fAnchor(anchor), fWidth(width)
{
    const float em = be_plain_font->Size();
    fSite = new BStringView("shield-site", "");
    BFont siteFont(be_bold_font);
    siteFont.SetSize(std::ceil(be_bold_font->Size() * 1.15f));
    fSite->SetFont(&siteFont);
    fSite->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fCompatibility = new BCheckBox("shield-compatibility", "Compatibility mode for this site", new BMessage(kCompatibilityToggled));
    fCompatibility->SetToolTip(kCompatibilityChanges);
    fCompatibilityNote = new BStringView("shield-compatibility-note", "Cookie and fingerprinting protection and the site's user agent and font choices are off too.");
    fCompatibilityNote->SetToolTip(kCompatibilityChanges);
    fCompatibilityReset = new BButton("shield-compatibility-reset", "Reset", new BMessage(kCompatibilityReset));
    fSwitch = new BCheckBox("shield-switch", "Shields for this site", new BMessage(kSwitchToggled));
    fSummary = new BStringView("shield-summary", "");
    fSummary->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fList = new BListView("shield-list", B_SINGLE_SELECTION_LIST, B_WILL_DRAW | B_NAVIGABLE | B_FRAME_EVENTS);
    fScroll = new BScrollView("shield-scroll", fList, 0, false, true, B_FANCY_BORDER);
    auto* noticeLabel = new BStringView("shield-cookie-notice", "A cookie notice was hidden.");
    auto* noticeButton = new BButton("shield-show-notice", "Show it on this site", new BMessage(kShowCookieNotice));
    fCookieNotice = new BGroupView(B_HORIZONTAL, B_USE_SMALL_SPACING);
    BLayoutBuilder::Group<>(fCookieNotice).Add(noticeLabel).AddGlue().Add(noticeButton);

    fAdvancedToggle = new BCheckBox("shield-advanced-toggle", "Advanced controls", new BMessage(kAdvancedToggled));
    auto* blockingMenu = new BPopUpMenu("blocking");
    blockingMenu->AddItem(ChoiceItem("Default", kBlockingChosen, -1));
    blockingMenu->AddItem(ChoiceItem("Standard", kBlockingChosen, 1));
    blockingMenu->AddItem(ChoiceItem("Aggressive", kBlockingChosen, 2));
    blockingMenu->AddItem(ChoiceItem("Off", kBlockingChosen, 0));
    fBlocking = new BMenuField("shield-blocking", "Trackers and ads:", blockingMenu);
    auto* cookiesMenu = new BPopUpMenu("cookies");
    cookiesMenu->AddItem(ChoiceItem("Block", kCookiesChosen, -1));
    cookiesMenu->AddItem(ChoiceItem("Allow", kCookiesChosen, 1));
    fCookies = new BMenuField("shield-cookies", "Cross-site cookies:", cookiesMenu);
    fScripts = new BCheckBox("shield-scripts", "Block scripts", new BMessage(kScriptsToggled));
    fFingerprinting = new BCheckBox("shield-fingerprinting", "Fingerprinting protection", new BMessage(kFingerprintingToggled));
    fHttpsOnly = new BCheckBox("shield-https-only", "Only HTTPS", new BMessage(kHttpsOnlyToggled));
    // #343: what this page's connection is, under the switch.
    fHttpsState = new BStringView("shield-https-state", "");
    fHardened = new BCheckBox("shield-hardened", "Hardened mode (no JIT, WebAssembly, WebGL)", new BMessage(kHardenedToggled));
    fHardened->SetToolTip("Limits scripts, graphics and fonts on this site. "
        "After changing this setting, close any sign-in pop-up and try again.");
    fLinkTracking = new BCheckBox("shield-link-tracking", "Remove tracking parameters from links", new BMessage(kLinkTrackingToggled));
    auto* forgetMenu = new BPopUpMenu("forget");
    forgetMenu->AddItem(ChoiceItem("Default", kForgetChosen, -1));
    forgetMenu->AddItem(ChoiceItem("Forget this site", kForgetChosen, 1));
    forgetMenu->AddItem(ChoiceItem("Keep it (stay signed in)", kForgetChosen, 0));
    fForget = new BMenuField("shield-forget", "When its tabs close:", forgetMenu);
    // #639: by the index of their choices (SiteUserAgentChoices(),
    // WebFontChoices()); -1 the default.
    auto* agentMenu = new BPopUpMenu("user-agent");
    for (int32 i = 0; const auto& choice : SiteUserAgentChoices()) {
        agentMenu->AddItem(ChoiceItem(choice.label, kUserAgentChosen, i ? i : -1));
        ++i;
    }
    fUserAgent = new BMenuField("shield-user-agent", "User agent:", agentMenu);
    fUserAgent->SetToolTip("What this site is told the browser is, in its requests and to its scripts.");
    auto* fontsMenu = new BPopUpMenu("web-fonts");
    fontsMenu->AddItem(ChoiceItem("Default", kWebFontsChosen, -1));
    for (int32 i = 0; const auto& choice : WebFontChoices()) fontsMenu->AddItem(ChoiceItem(choice.label, kWebFontsChosen, i++));
    fWebFonts = new BMenuField("shield-web-fonts", "Web fonts:", fontsMenu);
    fWebFonts->SetToolTip("Icons drawn with a font may show as boxes when web fonts are blocked.");
    fReader = new BCheckBox("shield-reader", "Always use Reader on this site", new BMessage(kReaderToggled));
    fReader->SetToolTip("Its articles open in Reader view.");
    fForgetSite = new BButton("shield-forget-site", "Forget this site…", new BMessage(kForgetSiteAsked));
    fAdvanced = new BGroupView(B_VERTICAL, B_USE_SMALL_SPACING);
    BLayoutBuilder::Group<>(fAdvanced)
        .SetInsets(B_USE_DEFAULT_SPACING, 0, 0, 0)
        .AddGrid(B_USE_SMALL_SPACING, B_USE_SMALL_SPACING)
            .AddMenuField(fBlocking, 0, 0)
            .AddMenuField(fCookies, 0, 1)
            .AddMenuField(fForget, 0, 2)
            .AddMenuField(fUserAgent, 0, 3)
            .AddMenuField(fWebFonts, 0, 4)
        .End()
        .Add(fScripts)
        .Add(fFingerprinting)
        .Add(fHttpsOnly)
        .Add(fHttpsState)
        .Add(fLinkTracking)
        .Add(fReader);
    fPrivateNote = new BStringView("shield-private", "Changes here last until the private windows close.");
    BFont small(be_plain_font);
    small.SetSize(std::ceil(be_plain_font->Size() * 0.9f));
    fPrivateNote->SetFont(&small);
    fCompatibilityNote->SetFont(&small);
    fCompatibilityNote->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    fCompatibilityNote->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fCompatibilityNote->SetExplicitMinSize(BSize(0, B_SIZE_UNSET));
    fHttpsState->SetFont(&small);
    fHttpsState->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    auto* settings = new BButton("shield-settings", "Privacy settings…", new BMessage(kPrivacySettings));

    BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
        .SetInsets(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING, B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
        .Add(fSite)
        .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING)
            .Add(fCompatibility)
            .AddGlue()
            .Add(fCompatibilityReset)
        .End()
        .Add(fCompatibilityNote)
        .Add(fSwitch)
        .Add(fSummary)
        .Add(fScroll)
        .Add(fCookieNotice)
        .Add(fHardened)
        .Add(fAdvancedToggle)
        .Add(fAdvanced)
        .Add(fPrivateNote)
        .AddGroup(B_HORIZONTAL)
            .Add(fForgetSite)
            .AddGlue()
            .Add(settings)
        .End();
    fScroll->SetExplicitMinSize(BSize(std::ceil(em * 24), B_SIZE_UNSET));
    fAdvancedToggle->SetValue(sAdvancedShown ? B_CONTROL_ON : B_CONTROL_OFF);
    if (!sAdvancedShown) fAdvanced->Hide();
    AddToSubset(owner);
    ShowState(state);
}

void ShieldPanel::Place()
{
    BSize size = GetLayout()->PreferredSize();
    if (fWidth > 0) size.width = fWidth;
    ResizeTo(size.width, size.height);
    // Hanging from the button's left edge (the shield is at the field's start).
    const BRect screen = BScreen(this).Frame();
    float left = std::round(fAnchor.left);
    left = std::clamp(left, screen.left + 4, std::max(screen.left + 4, screen.right - size.width - 4));
    float top = std::round(fAnchor.bottom + 3);
    if (top + size.height > screen.bottom - 4) top = std::max(screen.top + 4, std::round(fAnchor.top - size.height - 3));
    MoveTo(left, top);
}

void ShieldPanel::ShowState(const BMessage& state)
{
    // Compatibility mode (#628) takes the shields down with the rest.
    const bool compatibility = state.GetBool("compatibility", false);
    const bool down = state.GetBool("down", false) || compatibility;
    fSite->SetText(state.GetString("site", ""));
    fCompatibility->SetValue(compatibility ? B_CONTROL_ON : B_CONTROL_OFF);
    SetShown(fCompatibilityNote, compatibility);
    SetShown(fCompatibilityReset, compatibility);
    fSwitch->SetValue(down ? B_CONTROL_OFF : B_CONTROL_ON);
    fSwitch->SetEnabled(!compatibility);
    const int32 stopped = state.GetInt32("stopped", 0);
    std::string summary;
    if (compatibility) summary = "Compatibility mode: nothing is blocked and no extension runs on this site.";
    else if (down) summary = "Shields are down: nothing is blocked on this site.";
    else if (state.GetBool("level_off", false) && state.GetInt32("blocking", -1) < 0)
        summary = "Blocking trackers and ads is off in Privacy settings.";
    else if (!stopped) summary = "Nothing was blocked on this page.";
    else summary = std::to_string(stopped) + (stopped == 1 ? " request" : " requests") + " blocked on this page.";
    fSummary->SetText(summary.c_str());

    // The rows by site, then their reasons; rebuilt only when they changed.
    std::vector<std::tuple<std::string, int32, bool>> rows;
    std::string key;
    BMessage site;
    for (int32 i = 0; state.FindMessage("row", i, &site) == B_OK; ++i) {
        rows.emplace_back(site.GetString("site", ""), site.GetInt32("count", 0), true);
        const char* reason = nullptr;
        for (int32 j = 0; site.FindString("reason", j, &reason) == B_OK; ++j)
            rows.emplace_back(reason, site.GetInt32("reason_count", j, 0), false);
    }
    for (const auto& [text, count, isSite] : rows) key += text + '\t' + std::to_string(count) + (isSite ? "\n" : "\r");
    if (key != fShownRows) {
        fShownRows = key;
        BScrollBar* bar = fScroll->ScrollBar(B_VERTICAL);
        const float scrolled = bar ? bar->Value() : 0;
        for (int32 i = fList->CountItems() - 1; i >= 0; --i) delete fList->RemoveItem(i);
        for (const auto& [text, count, isSite] : rows) fList->AddItem(new ProtectionRow(text, count, isSite));
        const float rowHeight = fList->CountItems() ? fList->ItemAt(0)->Height() + 1 : 0;
        const float height = std::ceil(rowHeight * std::min<int32>(kShownRows, fList->CountItems())) + 4;
        fScroll->SetExplicitPreferredSize(BSize(B_SIZE_UNSET, height));
        fScroll->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, height));
        fScroll->SetExplicitMinSize(BSize(std::ceil(be_plain_font->Size() * 24), height));
        if (bar) bar->SetValue(scrolled);
    }
    SetShown(fScroll, !rows.empty());
    SetShown(fCookieNotice, !down && state.GetBool("cookie_notice_hidden", false) && !state.GetBool("cookie_notices_shown", false));

    // Advanced: what the site chose, the default level named.
    const std::string level = state.GetString("default_level", "Standard");
    if (BMenuItem* item = fBlocking->Menu()->ItemAt(0)) item->SetLabel(("Default (" + level + ")").c_str());
    fBlockingState = state.GetInt32("blocking", -1);
    fCookiesState = state.GetBool("cross_site_cookies", false) ? 1 : -1;
    MarkChoice(fBlocking, fBlockingState);
    MarkChoice(fCookies, fCookiesState);
    fScripts->SetValue(state.GetBool("scripts_off", false) ? B_CONTROL_ON : B_CONTROL_OFF);
    fFingerprinting->SetValue(state.GetBool("fingerprinting_off", false) ? B_CONTROL_OFF : B_CONTROL_ON);
    // #343: the site's choice, else every site's (always on in Tor windows).
    fHttpsEverywhere = state.GetBool("https_everywhere", false);
    const int32 httpsOnly = state.GetInt32("https_only_state", state.GetBool("https_only", false) ? 1 : -1);
    const bool continued = state.GetBool("https_continued", false);
    fHttpsOnly->SetValue(!continued && (httpsOnly == 1 || (httpsOnly == -1 && fHttpsEverywhere)) ? B_CONTROL_ON : B_CONTROL_OFF);
    fHttpsState->SetText(state.GetBool("secure", false) ? "This page came over a secure connection (HTTPS)."
        : continued ? "Not secure: http allowed for this site until Summit quits."
        : "Not secure: this page came over http.");
    fHardenedDefault = state.GetBool("hardened_default", false);
    fHardened->SetLabel(state.GetBool("unfamiliar", false)
        ? "Hardened for an unfamiliar site (uncheck to trust)" : "Hardened mode (no JIT, WebAssembly, WebGL)");
    const int32 hardened = state.GetInt32("hardened", -1);
    fHardened->SetValue(hardened == 1 || (hardened == -1 && fHardenedDefault) ? B_CONTROL_ON : B_CONTROL_OFF);
    // #324: on unless the site keeps its parameters; off everywhere in
    // Privacy settings is shown as such.
    const bool linkOff = state.GetBool("link_tracking_off", false);
    fLinkTracking->SetValue(!linkOff && !state.GetBool("link_tracking_kept", false) ? B_CONTROL_ON : B_CONTROL_OFF);
    fLinkTracking->SetEnabled(!down && !linkOff);
    // #328: the site's choice, the default named.
    if (BMenuItem* item = fForget->Menu()->ItemAt(0))
        item->SetLabel(state.GetBool("forget_all_on_close", false) ? "Default (forget it)" : "Default (keep it)");
    fForgetState = state.GetInt32("forget_on_close", -1);
    MarkChoice(fForget, fForgetState);
    // #639.
    fUserAgentState = state.GetInt32("user_agent", -1);
    MarkChoice(fUserAgent, fUserAgentState);
    if (BMenuItem* item = fWebFonts->Menu()->ItemAt(0))
        item->SetLabel((std::string("Default (") + state.GetString("web_fonts_default", "Allow") + ")").c_str());
    fWebFontsState = state.GetInt32("web_fonts", -1);
    MarkChoice(fWebFonts, fWebFontsState);
    fReader->SetValue(state.GetBool("reader_always", false) ? B_CONTROL_ON : B_CONTROL_OFF);
    const bool privateWindow = state.GetBool("private", false);
    // The blocker's font rules are every window's: chosen in normal windows.
    SetShown(fWebFonts, !privateWindow);
    SetShown(fForget, !privateWindow);
    SetShown(fForgetSite, !privateWindow);
    // Shields down turn these off whatever they say; scripts and HTTPS keep
    // the site's choice.
    fBlocking->SetEnabled(!down);
    fCookies->SetEnabled(!down);
    fFingerprinting->SetEnabled(!down);
    fUserAgent->SetEnabled(!compatibility);
    fWebFonts->SetEnabled(!compatibility);
    SetShown(fFingerprinting, state.GetBool("fingerprinting_choices", true));
    SetShown(fPrivateNote, state.GetBool("private", false));
    Place();
}

void ShieldPanel::Change(const char* permission, int32 state)
{
    BMessage change(kShieldChange);
    change.AddString("permission", permission);
    change.AddInt32("state", state);
    fOwner.SendMessage(&change);
}

void ShieldPanel::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kShieldPanelState:
        ShowState(*message);
        break;
    case kSwitchToggled:
        Change("shields", fSwitch->Value() == B_CONTROL_ON ? -1 : 0);
        break;
    case kCompatibilityToggled:
        Change("compatibility", fCompatibility->Value() == B_CONTROL_ON ? 1 : -1);
        break;
    case kCompatibilityReset:
        // The site's own choices again.
        Change("compatibility", -1);
        break;
    case kAdvancedToggled:
        sAdvancedShown = fAdvancedToggle->Value() == B_CONTROL_ON;
        SetShown(fAdvanced, sAdvancedShown);
        Place();
        break;
    case kBlockingChosen:
    case kCookiesChosen: {
        const int32 state = message->GetInt32("state", -1);
        int32& current = message->what == kBlockingChosen ? fBlockingState : fCookiesState;
        if (state == current) break;
        current = state;
        Change(message->what == kBlockingChosen ? "content-blocker" : "cross-site-cookies", state);
        break;
    }
    case kScriptsToggled:
        Change("javascript", fScripts->Value() == B_CONTROL_ON ? 0 : -1);
        break;
    case kFingerprintingToggled:
        Change("fingerprinting", fFingerprinting->Value() == B_CONTROL_ON ? -1 : 0);
        break;
    case kLinkTrackingToggled:
        Change("link-tracking", fLinkTracking->Value() == B_CONTROL_ON ? -1 : 0);
        break;
    case kForgetChosen: {
        const int32 state = message->GetInt32("state", -1);
        if (state == fForgetState) break;
        fForgetState = state;
        Change("forget-on-close", state);
        break;
    }
    case kUserAgentChosen:
    case kWebFontsChosen: {
        const int32 state = message->GetInt32("state", -1);
        int32& current = message->what == kUserAgentChosen ? fUserAgentState : fWebFontsState;
        if (state == current) break;
        current = state;
        Change(message->what == kUserAgentChosen ? "user-agent" : "web-fonts", state);
        break;
    }
    case kReaderToggled:
        Change("reader", fReader->Value() == B_CONTROL_ON ? 1 : -1);
        break;
    case kForgetSiteAsked: {
        // The window asks first (the panel closes as the alert opens).
        BMessage ask(kForgetSiteRequested);
        fOwner.SendMessage(&ask);
        PostMessage(B_QUIT_REQUESTED);
        break;
    }
    case kHttpsOnlyToggled:
        // Back to the default where that is what was asked for.
        if (fHttpsOnly->Value() == B_CONTROL_ON) Change("https-only", fHttpsEverywhere ? -1 : 1);
        else Change("https-only", fHttpsEverywhere ? 0 : -1);
        break;
    case kHardenedToggled:
        // Back to the default where that is what was asked for.
        if (fHardened->Value() == B_CONTROL_ON) Change("hardened", fHardenedDefault ? -1 : 1);
        else Change("hardened", fHardenedDefault ? 0 : -1);
        break;
    case kShowCookieNotice:
        Change("cookie-notices", 0);
        SetShown(fCookieNotice, false);
        Place();
        break;
    case kPrivacySettings: {
        BMessage show(kShowPreferences);
        show.AddString("tab", "privacy");
        be_app->PostMessage(&show);
        PostMessage(B_QUIT_REQUESTED);
        break;
    }
    default:
        BWindow::MessageReceived(message);
    }
}

void ShieldPanel::WindowActivated(bool active)
{
    BWindow::WindowActivated(active);
    if (active) fWasActive = true;
    else if (fWasActive && !fDeactivated) {
        // Like a menu: a click anywhere else closes it.
        fDeactivated = true;
        PostMessage(B_QUIT_REQUESTED);
    }
}

bool ShieldPanel::QuitRequested()
{
    BMessage closed(kShieldPanelClosed);
    closed.AddMessenger("panel", BMessenger(this));
    closed.AddBool("deactivated", fDeactivated);
    // The window may be waiting for this one to quit.
    fOwner.SendMessage(&closed, static_cast<BHandler*>(nullptr), 0);
    return true;
}
}
#endif
