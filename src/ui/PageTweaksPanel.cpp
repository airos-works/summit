#include "PageTweaksPanel.h"
#if SUMMIT_MODERN_WEBKIT
#include <Button.h>
#include <CheckBox.h>
#include <Font.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MenuField.h>
#include <MenuItem.h>
#include <PopUpMenu.h>
#include <Screen.h>
#include <ScrollView.h>
#include <StringItem.h>
#include <StringView.h>
#include <String.h>
#include <TextView.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <vector>

namespace summit {
namespace {
constexpr uint32 kDarkToggled = 'ptdk', kFontChosen = 'ptfn', kSizeChosen = 'ptsz', kStickyToggled = 'ptsk',
    kCopyToggled = 'pwcp', kEditPressed = 'pted', kHiddenSelected = 'pths', kRemoveHiddenPressed = 'ptrh',
    kApplyCSSPressed = 'ptac', kApplyScriptPressed = 'ptjs', kResetPressed = 'ptrs';
constexpr int32 kSizes[] = { 80, 90, 100, 110, 125, 150, 175, 200 };

// A hidden element's row: its rule's line in My filters.
class HiddenItem final : public BStringItem {
public:
    HiddenItem(const char* text, int32 line) : BStringItem(text), fLine(line) { }
    int32 Line() const { return fLine; }
private:
    int32 fLine;
};

bool Mark(BMenuField* field, const char* label)
{
    BMenu* menu = field->Menu();
    for (int32 i = 0; i < menu->CountItems(); ++i) {
        BMenuItem* item = menu->ItemAt(i);
        if (item->Label() && !std::strcmp(item->Label(), label)) { item->SetMarked(true); return true; }
    }
    return false;
}
}

PageTweaksPanel::PageTweaksPanel(BWindow* owner, BRect anchor, const BMessage& state)
    : BWindow(BRect(0, 0, 100, 100), "Page tweaks", B_BORDERED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
        B_NOT_MOVABLE | B_NOT_CLOSABLE | B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE
            | B_WILL_ACCEPT_FIRST_CLICK | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fOwner(owner), fAnchor(anchor)
{
    AddToSubset(owner);
    const float em = be_plain_font->Size();
    fSite = new BStringView("tweaks-site", "");
    BFont siteFont(be_bold_font);
    siteFont.SetSize(std::ceil(be_bold_font->Size() * 1.15f));
    fSite->SetFont(&siteFont);
    fSite->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fDark = new BCheckBox("tweaks-dark", "Dark", new BMessage(kDarkToggled));
    fDarkNote = new BStringView("tweaks-dark-note", "");
    auto* fonts = new BPopUpMenu("font");
    auto addFont = [&](const char* label) {
        auto* message = new BMessage(kFontChosen);
        message->AddString("font", label);
        fonts->AddItem(new BMenuItem(label, message));
    };
    addFont("The page's own");
    fonts->AddSeparatorItem();
    // The system's fonts, the plain, serif and fixed families first.
    std::vector<std::string> families;
    for (int32 i = 0, count = count_font_families(); i < count && families.size() < 300; ++i) {
        font_family family;
        uint32 flags;
        if (get_font_family(i, &family, &flags) == B_OK) families.emplace_back(family);
    }
    std::sort(families.begin(), families.end());
    for (const auto& family : families) addFont(family.c_str());
    fFont = new BMenuField("tweaks-font", "Font:", fonts);
    auto* sizes = new BPopUpMenu("size");
    for (int32 size : kSizes) {
        auto* message = new BMessage(kSizeChosen);
        message->AddInt32("size", size);
        sizes->AddItem(new BMenuItem((std::to_string(size) + " %").c_str(), message));
    }
    fTextSize = new BMenuField("tweaks-size", "Text size:", sizes);
    fSticky = new BCheckBox("tweaks-sticky", "Hide sticky headers", new BMessage(kStickyToggled));
    fCopy = new BCheckBox("tweaks-copy", "Allow copy and paste", new BMessage(kCopyToggled));
    fEdit = new BButton("tweaks-edit", "Edit text", new BMessage(kEditPressed));
    fEdit->SetToolTip("Lets you change the text of this page (until it is loaded again)");
    fHidden = new BListView("tweaks-hidden", B_SINGLE_SELECTION_LIST);
    fHidden->SetSelectionMessage(new BMessage(kHiddenSelected));
    auto* hiddenScroll = new BScrollView("tweaks-hidden-scroll", fHidden, 0, false, true, B_FANCY_BORDER);
    hiddenScroll->SetExplicitPreferredSize(BSize(em * 22, em * 5));
    fRemoveHidden = new BButton("tweaks-remove-hidden", "Show again", new BMessage(kRemoveHiddenPressed));
    fRemoveHidden->SetEnabled(false);
    fCSS = new BTextView("tweaks-css");
    fCSS->SetStylable(false);
    BFont fixed(be_fixed_font);
    fCSS->SetFontAndColor(&fixed);
    auto* cssScroll = new BScrollView("tweaks-css-scroll", fCSS, 0, false, true, B_FANCY_BORDER);
    cssScroll->SetExplicitPreferredSize(BSize(em * 22, em * 5));
    fApplyCSS = new BButton("tweaks-apply-css", "Apply CSS", new BMessage(kApplyCSSPressed));
    fApplyCSS->SetToolTip("url(), @import and backslashes are left out");
    fScript = new BTextView("tweaks-js");
    fScript->SetStylable(false);
    fScript->SetFontAndColor(&fixed);
    auto* scriptScroll = new BScrollView("tweaks-js-scroll", fScript, 0, false, true, B_FANCY_BORDER);
    scriptScroll->SetExplicitPreferredSize(BSize(em * 23, em * 5));
    fApplyScript = new BButton("apply-script", "Apply script", new BMessage(kApplyScriptPressed));
    fRun = new BCheckBox("run-script", "Run on this device", nullptr);
    fPrivate = new BCheckBox("private-script", "Also in private", nullptr);
    fReset = new BButton("tweaks-reset", "Reset site", new BMessage(kResetPressed));
    fNote = new BStringView("tweaks-note", "");
    BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING)
        .SetInsets(B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING, B_USE_DEFAULT_SPACING, B_USE_SMALL_SPACING)
        .Add(fSite)
        .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING).Add(fDark).Add(fDarkNote).AddGlue().End()
        .Add(fFont)
        .Add(fTextSize)
        .Add(fSticky)
        .Add(fCopy)
        .AddGroup(B_HORIZONTAL).Add(fEdit).AddGlue().End()
        .Add(new BStringView("tweaks-hidden-title", "Hidden elements (Block element…):"))
        .Add(hiddenScroll)
        .AddGroup(B_HORIZONTAL).AddGlue().Add(fRemoveHidden).End()
        .AddGroup(B_HORIZONTAL)
            .AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
                .Add(new BStringView("tweaks-css-title", "Custom CSS"))
                .Add(cssScroll)
                .AddGroup(B_HORIZONTAL).Add(fReset).AddGlue().Add(fApplyCSS).End()
            .End()
            .AddGroup(B_VERTICAL, B_USE_SMALL_SPACING)
                .Add(new BStringView("script-title", "JavaScript for this site (only use code you trust)"))
                .Add(scriptScroll)
                .AddGroup(B_HORIZONTAL, B_USE_SMALL_SPACING).Add(fRun).Add(fPrivate).Add(fApplyScript).End()
            .End()
        .End()
        .Add(fNote);
    ShowState(state);
}

void PageTweaksPanel::ShowState(const BMessage& state)
{
    const bool saved = state.GetBool("saved", true);
    const std::string host = state.GetString("host", "");
    const bool changed = fHost != host;
    fHost = host;
    fSite->SetText(host.c_str());
    const bool dark = state.GetBool("dark", false), pageDark = state.GetBool("pageDark", false);
    fDark->SetValue(dark ? B_CONTROL_ON : B_CONTROL_OFF);
    // A page that is dark already keeps its colours (the tweak skips pages
    // that say they are dark; one that is dark without saying would turn light).
    fDark->SetEnabled(saved && (dark || !pageDark));
    fDarkNote->SetText(!dark && pageDark ? "(the page is dark already)" : "");
    const std::string font = state.GetString("font", "");
    if (!Mark(fFont, font.empty() ? "The page's own" : font.c_str())) {
        // A font this computer does not have (synced from another).
        auto* message = new BMessage(kFontChosen);
        message->AddString("font", font.c_str());
        fFont->Menu()->AddItem(new BMenuItem(font.c_str(), message));
        Mark(fFont, font.c_str());
    }
    const int32 size = state.GetInt32("textSize", 100);
    if (!Mark(fTextSize, (std::to_string(size) + " %").c_str())) {
        // A size from another device's list.
        auto* message = new BMessage(kSizeChosen);
        message->AddInt32("size", size);
        fTextSize->Menu()->AddItem(new BMenuItem((std::to_string(size) + " %").c_str(), message));
        Mark(fTextSize, (std::to_string(size) + " %").c_str());
    }
    fSticky->SetValue(state.GetBool("hideSticky", false) ? B_CONTROL_ON : B_CONTROL_OFF);
    fCopy->SetValue(state.GetBool("allowCopy", false) ? B_CONTROL_ON : B_CONTROL_OFF);
    fEdit->SetLabel(state.GetBool("editing", false) ? "Stop editing" : "Edit text");
    for (BControl* control : std::initializer_list<BControl*> { fSticky, fCopy, fApplyCSS, fReset, fRun, fPrivate, fApplyScript })
        control->SetEnabled(saved);
    // The same button takes it back: nothing has to be asked first.
    fCanUndoReset = saved && state.GetBool("canUndoReset", false);
    fReset->SetLabel(fCanUndoReset ? "Undo reset" : "Reset site");
    fFont->SetEnabled(saved);
    fTextSize->SetEnabled(saved);
    fCSS->MakeEditable(saved);
    const std::string css = state.GetString("css", "");
    fScript->MakeEditable(saved);
    const std::string script = state.GetString("script", "");
    const bool run = state.GetBool("runScript", false), inPrivate = state.GetBool("runInPrivate", false);
    if (changed || script != fShownScript || run != fShownRun || inPrivate != fShownPrivate) {
        fShownScript = script;
        fShownRun = run;
        fShownPrivate = inPrivate;
        fScript->SetText(script.c_str());
        fRun->SetValue(run);
        fPrivate->SetValue(inPrivate);
    }
    if (changed || css != fShownCSS) {
        fShownCSS = css;
        fCSS->SetText(css.c_str());
    }
    std::string hidden;
    const char* row = nullptr;
    for (int32 i = 0; state.FindString("hidden", i, &row) == B_OK; ++i) hidden += std::string(row) + "\n";
    if (hidden != fShownHidden) {
        fShownHidden = hidden;
        for (int32 i = fHidden->CountItems() - 1; i >= 0; --i) delete fHidden->RemoveItem(i);
        for (int32 i = 0; state.FindString("hidden", i, &row) == B_OK; ++i) {
            const std::string text = row;
            const size_t first = text.find('\t'), second = text.find('\t', first + 1);
            if (first == std::string::npos || second == std::string::npos) continue;
            const std::string selector = text.substr(first + 1, second - first - 1), count = text.substr(second + 1);
            const std::string label = selector + (count.empty() ? "" : count == "-1" ? "  (not valid here)"
                : "  (" + count + (count == "1" ? " element)" : " elements)"));
            fHidden->AddItem(new HiddenItem(label.c_str(), std::atoi(text.substr(0, first).c_str())));
        }
        if (fHidden->IsEmpty()) {
            auto* none = new HiddenItem("None: Block element… in the page's menu hides one", 0);
            none->SetEnabled(false);
            fHidden->AddItem(none);
        }
        fRemoveHidden->SetEnabled(false);
    }
    BString error(state.GetString("error", ""));
    fNote->SetToolTip(error.String());
    fNote->TruncateString(&error, B_TRUNCATE_END, 530);
    fNote->SetText(error.Length() || saved ? error.String() : "Tweaks are not changed from private windows.");
    if (!IsHidden()) return;
    Place();
}

void PageTweaksPanel::Place()
{
    const BSize size = GetLayout()->PreferredSize();
    ResizeTo(size.width, size.height);
    const BRect screen = BScreen(this).Frame();
    float left = std::round(fAnchor.right - size.width);
    left = std::clamp(left, screen.left + 4, std::max(screen.left + 4, screen.right - size.width - 4));
    float top = std::round(fAnchor.bottom + 3);
    if (top + size.height > screen.bottom - 4) top = std::max(screen.top + 4, std::round(fAnchor.top - size.height - 3));
    MoveTo(left, top);
}

void PageTweaksPanel::Send(const char* field, BMessage& change)
{
    change.what = kPageTweakChange;
    change.AddString("field", field);
    // What the panel shows: a change for another site is dropped.
    change.AddString("host", fHost.c_str());
    fOwner.SendMessage(&change);
}

void PageTweaksPanel::MessageReceived(BMessage* message)
{
    BMessage change;
    switch (message->what) {
    case kPageTweaksState: ShowState(*message); break;
    case kDarkToggled: change.AddBool("value", fDark->Value() == B_CONTROL_ON); Send("dark", change); break;
    case kStickyToggled: change.AddBool("value", fSticky->Value() == B_CONTROL_ON); Send("hideSticky", change); break;
    case kCopyToggled: change.AddBool("value", fCopy->Value() == B_CONTROL_ON); Send("allowCopy", change); break;
    case kFontChosen: {
        const std::string font = message->GetString("font", "");
        change.AddString("value", font == "The page's own" ? "" : font.c_str());
        Send("font", change);
        break;
    }
    case kSizeChosen: change.AddInt32("value", message->GetInt32("size", 100)); Send("textSize", change); break;
    case kEditPressed: Send("editText", change); break;
    case kHiddenSelected: {
        auto* item = dynamic_cast<HiddenItem*>(fHidden->ItemAt(fHidden->CurrentSelection()));
        fRemoveHidden->SetEnabled(item && item->Line() > 0 && fApplyCSS->IsEnabled());
        break;
    }
    case kRemoveHiddenPressed: {
        auto* item = dynamic_cast<HiddenItem*>(fHidden->ItemAt(fHidden->CurrentSelection()));
        if (!item || item->Line() <= 0) break;
        change.AddInt32("line", item->Line());
        Send("removeHidden", change);
        break;
    }
    case kApplyScriptPressed:
        change.AddString("value", fScript->Text());
        change.AddBool("runScript", fRun->Value() == B_CONTROL_ON);
        change.AddBool("runInPrivate", fPrivate->Value() == B_CONTROL_ON);
        Send("script", change);
        break;
    case kApplyCSSPressed: change.AddString("value", fCSS->Text()); Send("css", change); break;
    case kResetPressed: Send(fCanUndoReset ? "undoReset" : "reset", change); break;
    default: BWindow::MessageReceived(message);
    }
}

void PageTweaksPanel::WindowActivated(bool active)
{
    BWindow::WindowActivated(active);
    if (active) fWasActive = true;
    else if (fWasActive && !fDeactivated) {
        fDeactivated = true;
        PostMessage(B_QUIT_REQUESTED);
    }
}

bool PageTweaksPanel::QuitRequested()
{
    BMessage closed(kPageTweaksClosed);
    closed.AddMessenger("panel", BMessenger(this));
    closed.AddBool("deactivated", fDeactivated);
    fOwner.SendMessage(&closed, static_cast<BHandler*>(nullptr), 0);
    return true;
}
}
#endif
