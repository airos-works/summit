#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Messenger.h>
#include <Window.h>
#include <string>

class BButton;
class BCheckBox;
class BListView;
class BMenuField;
class BSlider;
class BStringView;
class BTextView;

namespace summit {
// Page Tweaks (#637, docs/page-tweaks.md): the paintbrush's panel, under
// the button like the shield panel. The window sends kPageTweaksState when
// it opens and when the site's tweaks or the page change:
//   "host", "dark", "font", "textSize" (int32 percent), "hideSticky",
//   "allowCopy", "css", "editing" (Edit Text on), "pageDark" (the page is
//   dark without the tweak), "saved" (false: a private window, where
//   changes are not kept), "canUndoReset" (Reset Site was the last
//   change), and "hidden" (strings "line\tselector\tcount"). Since #1362 also
//   "off", "any" (there are tweaks), "tint", "tintStrength", "contrast",
//   "brightness", "saturation" (int32 percent) and "letterCase".
// The panel sends kPageTweakChange: "field" ("dark", "font", "textSize",
// "hideSticky", "allowCopy", "css", "editText", "removeHidden" with
// "line", "reset", "undoReset", "export", "import" and those of #1362) and "value" (bool, string or int32 as fits), and
// kPageTweaksClosed ("deactivated").
constexpr uint32 kTogglePageTweaks = 'ptgl';
constexpr uint32 kPageTweaksState = 'pwst';
constexpr uint32 kPageTweakChange = 'ptch';
constexpr uint32 kPageTweaksClosed = 'ptcl';
// The answers of the file panels of Export… and Import…, and the "text" read.
constexpr uint32 kPageTweaksExport = 'ptxf', kPageTweaksImport = 'ptmf';

class PageTweaksPanel final : public BWindow {
public:
    PageTweaksPanel(BWindow* owner, BRect anchor, const BMessage& state);
    void MessageReceived(BMessage*) override;
    void WindowActivated(bool active) override;
    bool QuitRequested() override;
private:
    void ShowState(const BMessage&);
    void Send(const char* field, BMessage& change);
    void Place();
    BMessenger fOwner;
    BRect fAnchor;
    BStringView* fSite;
    BCheckBox* fOn;
    BMenuField* fTint;
    BSlider *fTintStrength, *fContrast, *fBrightness, *fSaturation;
    BMenuField* fCase;
    BButton *fExport, *fImport;
    BCheckBox* fDark;
    BStringView* fDarkNote;
    BMenuField* fFont;
    BMenuField* fTextSize;
    BCheckBox* fSticky;
    BCheckBox* fCopy;
    BButton* fEdit;
    BListView* fHidden;
    BButton* fRemoveHidden;
    BTextView* fCSS;
    BTextView* fScript;
    BButton* fApplyScript;
    BCheckBox *fRun, *fPrivate;
    std::string fShownScript;
    bool fShownRun = false, fShownPrivate = false;
    BButton* fApplyCSS;
    BButton* fReset;
    BStringView* fNote;
    std::string fHost, fShownCSS, fShownHidden = "\n\n";
    bool fWasActive = false, fDeactivated = false, fCanUndoReset = false;
};
}
#endif
