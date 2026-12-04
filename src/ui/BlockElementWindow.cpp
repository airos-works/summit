#if SUMMIT_MODERN_WEBKIT
#include "BlockElementWindow.h"
#include "core/ContentBlockerService.h"
#include <Button.h>
#include <LayoutBuilder.h>
#include <ListView.h>
#include <MessageRunner.h>
#include <ScrollView.h>
#include <StringView.h>
#include <TextControl.h>
#include <algorithm>

namespace summit {
namespace {
constexpr uint32 kCandidateChosen = 'cbec', kRuleEdited = 'cbee', kPreviewToggled = 'cbep', kCreate = 'cbeo', kCancel = 'cbex',
    kWatch = 'cbew';

std::string Elements(int32 count)
{
    return count == 1 ? "1 element" : std::to_string(count) + " elements";
}
} // namespace

BlockElementWindow::BlockElementWindow(BWindow* browser, uint64 session, const std::string& host,
    const std::vector<Candidate>& candidates)
    : BWindow(BRect(0, 0, 440, 300), "Block Element", B_TITLED_WINDOW_LOOK, B_FLOATING_SUBSET_WINDOW_FEEL,
        B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    , fBrowser(browser)
    , fSession(session)
    , fHost(host)
    , fCandidates(candidates)
{
    fList = new BListView("block-element-candidates");
    for (const auto& candidate : fCandidates)
        fList->AddItem(new BStringItem((candidate.selector + "   (" + Elements(candidate.count) + ")").c_str()));
    fList->SetSelectionMessage(new BMessage(kCandidateChosen));
    auto* scroll = new BScrollView("block-element-candidates-scroll", fList, 0, true, true);
    scroll->SetExplicitMinSize(BSize(380, 110));
    // Enter is the default button's (Create).
    fRule = new BTextControl("block-element-rule", "Rule:", "", nullptr);
    fRule->SetModificationMessage(new BMessage(kRuleEdited));
    fNote = new BStringView("block-element-note", "");
    fNote->SetTruncation(B_TRUNCATE_END);
    fNote->SetExplicitMinSize(BSize(100, B_SIZE_UNSET));
    fNote->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    fPreview = new BButton("block-element-preview", "Preview", new BMessage(kPreviewToggled));
    fCreate = new BButton("block-element-create", "Create", new BMessage(kCreate));
    auto* cancel = new BButton("block-element-cancel", "Cancel", new BMessage(kCancel));
    auto* hint = new BStringView("block-element-hint", "The rule goes to My filters (Preferences › Privacy › Filter Lists…).");
    hint->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    const std::string title = "Choose what to hide on " + (fHost.empty() ? std::string("this site") : fHost) + ":";
    BLayoutBuilder::Group<>(this, B_VERTICAL, 6)
        .SetInsets(B_USE_WINDOW_SPACING)
        .Add(new BStringView("block-element-title", title.c_str()))
        .Add(scroll, 1)
        .Add(fRule)
        .Add(fNote)
        .AddGroup(B_HORIZONTAL, 8)
            .Add(fPreview)
            .AddGlue()
            .Add(cancel)
            .Add(fCreate)
        .End()
        .Add(hint);
    fCreate->MakeDefault(true);
    if (!fCandidates.empty()) {
        fRule->SetText((fHost + "##" + fCandidates.front().selector).c_str());
        fList->Select(0);
    }
    RuleChanged();
    // Next to the page, below the browser's toolbar.
    if (browser) {
        AddToSubset(browser);
        const BRect frame = browser->Frame();
        ResizeToPreferred();
        MoveTo(std::max(frame.left + 20, frame.right - Bounds().Width() - 24), frame.top + 110);
        MoveOnScreen();
    }
    fRule->MakeFocus(true);
    // The browser window may close first: this one goes with it.
    BMessage watch(kWatch);
    fWatch = std::make_unique<BMessageRunner>(BMessenger(this), &watch, 1000000);
}

BlockElementWindow::~BlockElementWindow() = default;

std::string BlockElementWindow::Selector() const
{
    const std::string rule = fRule->Text();
    const size_t separator = rule.find("##");
    if (separator == std::string::npos) return { };
    std::string selector = rule.substr(separator + 2);
    selector.erase(0, selector.find_first_not_of(" \t"));
    selector.erase(selector.find_last_not_of(" \t") + 1);
    return selector;
}

void BlockElementWindow::RuleChanged()
{
    const std::string rule = fRule->Text();
    std::string note;
    bool usable = rule.find_first_not_of(" \t") != std::string::npos;
    if (usable) {
        const auto problems = ContentBlockerService::Problems(rule);
        if (!problems.empty()) {
            note = "Summit cannot apply this rule: " + problems.front().second;
            usable = false;
        }
    }
    fCreate->SetEnabled(usable);
    fPreview->SetEnabled(!Selector().empty() || fPreviewing);
    if (!note.empty()) fNote->SetText(note.c_str());
    else if (fPreviewing && Selector() != fPreviewed) Preview(true);
    else if (!fPreviewing) fNote->SetText(IdleNote());
}

const char* BlockElementWindow::IdleNote() const
{
    return ContentBlockerService::Shared().CurrentLevel() == contentblocker::Level::Off
        ? "Blocking is off (Preferences › Privacy): the rule applies once it is on." : "";
}

void BlockElementWindow::Preview(bool on)
{
    fPreviewing = on && !Selector().empty();
    fPreviewed = fPreviewing ? Selector() : std::string();
    fPreview->SetLabel(fPreviewing ? "Show Again" : "Preview");
    fPreview->SetEnabled(fPreviewing || !Selector().empty());
    BMessage preview(kElementPickerPreview);
    preview.AddUInt64("session", fSession);
    preview.AddString("selector", fPreviewed.c_str());
    fBrowser.SendMessage(&preview);
    if (!fPreviewing) fNote->SetText(IdleNote());
}

void BlockElementWindow::Finish()
{
    if (fFinished) return;
    fFinished = true;
    BMessage finish(kElementPickerFinish);
    finish.AddUInt64("session", fSession);
    if (!fKeep.empty()) finish.AddString("keep", fKeep.c_str());
    fBrowser.SendMessage(&finish);
}

bool BlockElementWindow::QuitRequested()
{
    Finish();
    fWatch.reset();
    return true;
}

void BlockElementWindow::MessageReceived(BMessage* message)
{
    switch (message->what) {
    case kCandidateChosen: {
        const int32 index = fList->CurrentSelection();
        if (index < 0 || size_t(index) >= fCandidates.size()) break;
        fRule->SetText((fHost + "##" + fCandidates[index].selector).c_str());
        RuleChanged();
        break;
    }
    case kRuleEdited:
        RuleChanged();
        break;
    case kPreviewToggled:
        Preview(!fPreviewing);
        break;
    case kElementPickerPreviewed: {
        if (!fPreviewing || message->GetString("selector", "") != fPreviewed) break;
        const int32 count = message->GetInt32("count", -1);
        fNote->SetText(count < 0 ? "That is not a selector the page understands."
            : count == 0 ? "The rule matches nothing on this page."
            : ("Hides " + Elements(count) + " on this page.").c_str());
        break;
    }
    case kCreate: {
        if (!fCreate->IsEnabled()) break;
        std::string rule = fRule->Text();
        rule.erase(0, rule.find_first_not_of(" \t"));
        rule.erase(rule.find_last_not_of(" \t") + 1);
        if (rule.empty()) break;
        ContentBlockerService::Shared().AddMyFilter(rule);
        // The page keeps hiding what the rule hides when the rule is for
        // its site ("example.com##.ad" on www.example.com, or every site).
        const size_t separator = rule.find("##");
        if (separator != std::string::npos) {
            bool here = separator == 0;
            const std::string domains = rule.substr(0, separator);
            for (size_t start = 0; start < domains.size() && !here;) {
                const size_t end = std::min(domains.find(',', start), domains.size());
                const std::string domain = domains.substr(start, end - start);
                here = !domain.empty() && domain.front() != '~' && (fHost == domain
                    || (fHost.size() > domain.size() && fHost.ends_with("." + domain)));
                start = end + 1;
            }
            if (here) fKeep = Selector();
        }
        PostMessage(B_QUIT_REQUESTED);
        break;
    }
    case kCancel:
        PostMessage(B_QUIT_REQUESTED);
        break;
    case kWatch:
        if (!fBrowser.IsValid()) {
            fFinished = true;
            PostMessage(B_QUIT_REQUESTED);
        }
        break;
    default:
        BWindow::MessageReceived(message);
    }
}
} // namespace summit
#endif
