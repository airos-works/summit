#pragma once
#if SUMMIT_MODERN_WEBKIT
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <string>
#include <vector>

class BButton;
class BListView;
class BMessageRunner;
class BStringView;
class BTextControl;

namespace summit {
// Block Element… (#320, BrowserWindowElementPicker.cpp).
// kBlockElement: the page menu's item, to its window ("tab", and "where": the
// point in the page view). kElementPickerTick: the window's look at the
// picker in the page.
// From a BlockElementWindow to its browser window, with "session" (the
// picker it is for): kElementPickerPreview ("selector": the page hides what
// it matches; empty shows it again) and kElementPickerFinish (the picker
// leaves the page; Create added the rule to My filters before, and "keep" is
// the selector the page goes on hiding until it is loaded again).
// To a BlockElementWindow: kElementPickerPreviewed ("count": how many
// elements the preview hid, -1 when the selector is not valid).
constexpr uint32 kBlockElement = 'cbpk';
constexpr uint32 kElementPickerTick = 'cbpt';
constexpr uint32 kElementPickerPreview = 'cbpp';
constexpr uint32 kElementPickerPreviewed = 'cbpd';
constexpr uint32 kElementPickerFinish = 'cbpf';

// The small window over a browser window that turns the element picked in
// its page into a rule of My filters: the picker's candidate selectors (the
// most specific first, with how many elements of the page each matches), the
// rule "host##selector" to edit, Preview (the page hides what the rule
// matches) and Create. Escape, Cancel and closing it leave the page as it
// was.
class BlockElementWindow final : public BWindow {
public:
    struct Candidate {
        std::string selector;
        int32 count = 0;
    };
    BlockElementWindow(BWindow* browser, uint64 session, const std::string& host, const std::vector<Candidate>& candidates);
    ~BlockElementWindow() override;
    bool QuitRequested() override;
    void MessageReceived(BMessage*) override;

private:
    // The CSS selector of the rule being edited ("" when it hides nothing).
    std::string Selector() const;
    void RuleChanged();
    // What the note says when there is nothing else to say.
    const char* IdleNote() const;
    void Preview(bool on);
    void Finish();
    BMessenger fBrowser;
    uint64 fSession;
    std::string fHost;
    std::vector<Candidate> fCandidates;
    BListView* fList = nullptr;
    BTextControl* fRule = nullptr;
    BStringView* fNote = nullptr;
    BButton* fPreview = nullptr;
    BButton* fCreate = nullptr;
    bool fPreviewing = false, fFinished = false;
    std::string fPreviewed;
    // Create's selector, which the page keeps hiding.
    std::string fKeep;
    std::unique_ptr<BMessageRunner> fWatch;
};
} // namespace summit
#endif
