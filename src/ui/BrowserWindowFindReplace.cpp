// Find and Replace in the page's text fields (#710; the rules and the page's
// side are core/FindReplace.h), and the small commands about the selection
// and the page's address (#740).
#include "BrowserWindow.h"
#if SUMMIT_MODERN_WEBKIT
#include "Messages.h"
#include "ProtocolHandlers.h"
#include "SharedProfile.h"
#include "core/FindReplace.h"
#include "core/Profile.h"
#include "core/PageSelection.h"
#include <Alert.h>
#include <Beep.h>
#include <Button.h>
#include <CheckBox.h>
#include <GroupView.h>
#include <LayoutBuilder.h>
#include <MessageFilter.h>
#include <MessageRunner.h>
#include <StringView.h>
#include <TextControl.h>
#include <TextView.h>
#include <WebKit/WebKitView.h>
#include <utility>

namespace summit {
namespace {
using findreplace::Action;
using findreplace::Result;
constexpr uint64 kReplaceQuery = 0x5265706c61636521ULL, kJumpQuery = 0x4a756d7053656c21ULL, kFindSelectionQuery = 0x46696e6453656c21ULL;
constexpr bigtime_t kContinueAfter = 20000;

// Enter, Shift+Enter and Escape in the bars' fields (0: the field's own). A
// BTextControl's message is also sent when the focus leaves a changed field,
// which must not replace.
class FieldKeys final : public BMessageFilter {
public:
    FieldKeys(uint32 enter, uint32 shiftEnter, uint32 escape)
        : BMessageFilter(B_ANY_DELIVERY, B_ANY_SOURCE, B_KEY_DOWN), fEnter(enter), fShiftEnter(shiftEnter), fEscape(escape) { }
    filter_result Filter(BMessage* message, BHandler**) override
    {
        const char key = message->GetString("bytes", "")[0];
        const int32 keys = message->GetInt32("modifiers", 0);
        if (keys & (B_COMMAND_KEY | B_CONTROL_KEY | B_OPTION_KEY)) return B_DISPATCH_MESSAGE;
        const uint32 what = key == B_ESCAPE ? fEscape : key != B_ENTER ? 0 : keys & B_SHIFT_KEY ? fShiftEnter : fEnter;
        if (!what) return B_DISPATCH_MESSAGE;
        Looper()->PostMessage(what);
        return B_SKIP_MESSAGE;
    }

private:
    uint32 fEnter, fShiftEnter, fEscape;
};
}

BView* BrowserWindow::BuildReplaceBar()
{
    auto& bar = fReplace;
    bar.find = new BTextControl("replace-find", "Find:", "", nullptr);
    bar.with = new BTextControl("replace-with", "Replace with:", "", nullptr);
    for (auto* field : { bar.find, bar.with }) {
        field->SetModificationMessage(field == bar.find ? new BMessage(kReplaceEdited) : nullptr);
        field->TextView()->AddFilter(field == bar.with ? new FieldKeys(kReplaceOne, kReplaceOne, kCloseFindReplace)
            : new FieldKeys(kReplaceNext, kReplacePrevious, kCloseFindReplace));
        field->TextView()->SetMaxBytes(findreplace::kMaximumText);
        field->SetExplicitMinSize(BSize(140, B_SIZE_UNSET));
    }
    // Find in Page's bar too.
    fFindText->TextView()->AddFilter(new FieldKeys(0, kFindPrevious, kCloseFind));
    bar.matchCase = new BCheckBox("replace-case", "Match case", new BMessage(kReplaceEdited));
    bar.wholeWords = new BCheckBox("replace-words", "Whole words", new BMessage(kReplaceEdited));
    bar.count = new BStringView("replace-count", "");
    bar.count->SetExplicitMinSize(BSize(40, B_SIZE_UNSET));
    bar.count->SetExplicitMaxSize(BSize(B_SIZE_UNLIMITED, B_SIZE_UNSET));
    bar.count->SetTruncation(B_TRUNCATE_END);
    bar.previous = new BButton("replace-previous", "Previous", new BMessage(kReplacePrevious));
    bar.next = new BButton("replace-next", "Next", new BMessage(kReplaceNext));
    bar.one = new BButton("replace-one", "Replace", new BMessage(kReplaceOne));
    bar.all = new BButton("replace-all", "Replace All", new BMessage(kReplaceAll));
    bar.undo = new BButton("replace-undo", "Undo", new BMessage(kReplaceUndo));
    auto* done = new BButton("replace-done", "Done", new BMessage(kCloseFindReplace));
    // As high as text needs, in the middle of the higher buttons' rows.
    BLayoutItem *findText = bar.find->CreateTextViewLayoutItem(), *withText = bar.with->CreateTextViewLayoutItem();
    for (auto* item : { findText, withText }) item->SetExplicitAlignment(BAlignment(B_ALIGN_USE_FULL_WIDTH, B_ALIGN_VERTICAL_CENTER));
    bar.view = new BGroupView("find-replace", B_VERTICAL, 4);
    BLayoutBuilder::Group<>(bar.view).SetInsets(8, 5, 8, 5)
        .AddGroup(B_HORIZONTAL, 8)
            .AddGrid(6, 4, 1)
                .Add(bar.find->CreateLabelLayoutItem(), 0, 0).Add(findText, 1, 0)
                .Add(bar.with->CreateLabelLayoutItem(), 0, 1).Add(withText, 1, 1)
                .SetColumnWeight(0, 0).SetColumnWeight(1, 1)
            .End()
            .AddGrid(6, 4, 0)
                .Add(bar.previous, 0, 0).Add(bar.next, 1, 0).Add(done, 2, 0)
                .Add(bar.one, 0, 1).Add(bar.all, 1, 1).Add(bar.undo, 2, 1)
            .End()
        .End()
        .AddGroup(B_HORIZONTAL, 12)
            .Add(bar.matchCase).Add(bar.wholeWords).Add(bar.count, 1)
        .End();
    bar.view->Hide();
    return bar.view;
}

bool BrowserWindow::ReplaceBarShown() const
{
    return fReplace.view && !fReplace.view->IsHidden(fReplace.view);
}

// The page or tab under the bar is another one now.
void BrowserWindow::ReplacePageChanged()
{
    if (ReplaceBarShown()) StartReplace();
}

void BrowserWindow::StartReplace()
{
    auto& bar = fReplace;
    bar.waiting = false;
    bar.queued.reset();
    bar.going = false;
    bar.replaced = 0;
    bar.withoutUndo = false;
    auto* tab = ActiveTab();
    bar.tab = tab ? tab->id : 0;
    bar.generation = tab ? tab->loadGeneration : 0;
    ++bar.serial;
    ReplaceStep(Action::Start);
}

void BrowserWindow::ReplaceStep(Action action)
{
    auto& bar = fReplace;
    auto* tab = FindTabByID(bar.tab);
    if (!tab || !tab->view || tab->processExited || tab->loadGeneration != bar.generation) {
        ShowReplaceState(false, "There is no text field here.");
        return;
    }
    if (bar.waiting) {
        bar.queued = action;
        return;
    }
    findreplace::Options options;
    options.find = bar.find->Text();
    options.replace = bar.with->Text();
    options.matchCase = bar.matchCase->Value() == B_CONTROL_ON;
    options.wholeWord = bar.wholeWords->Value() == B_CONTROL_ON;
    options.withoutUndo = bar.withoutUndo;
    bar.action = action;
    bar.waiting = true;
    tab->view->EvaluateJavaScriptIsolated(findreplace::Script(action, options).c_str(), BMessenger(this), kReplaceQuery, bar.generation, true);
}

void BrowserWindow::ShowReplaceState(bool usable, const std::string& text)
{
    auto& bar = fReplace;
    const bool search = usable && *bar.find->Text();
    for (auto* button : { bar.previous, bar.next, bar.one, bar.all }) button->SetEnabled(search && !bar.going);
    bar.undo->SetEnabled(usable && bar.replaced > 0 && !bar.going);
    if (text != bar.count->Text()) bar.count->SetText(text.c_str());
    bar.count->SetToolTip(text.c_str());
}

bool BrowserWindow::ReplaceResult(const BMessage& message)
{
    if (message.GetUInt64("identifier", 0) != kReplaceQuery) return false;
    auto& bar = fReplace;
    BMessenger view;
    auto* tab = FindTabByID(bar.tab);
    // An answer of the page before, or of the tab before.
    if (!tab || !tab->view || message.FindMessenger("view", &view) != B_OK || view != BMessenger(tab->view)
        || message.GetUInt64("generation", 0) != bar.generation) return true;
    bar.waiting = false;
    if (!ReplaceBarShown()) return true;
    const auto result = findreplace::ParseResult(message.GetString("result", ""));
    if (!result) {
        bar.going = false;
        ShowReplaceState(false, "This page cannot be searched for text fields.");
        return true;
    }
    if (bar.action == Action::Start) {
        if (!result->selection.empty() && !*bar.find->Text()) bar.find->SetText(result->selection.c_str());
        if (result->state == Result::State::Ok && *bar.find->Text() && !bar.queued) bar.queued = Action::Count;
    }
    if (bar.action == Action::UndoAll) bar.replaced = 0;
    else bar.replaced += result->replaced;
    // An answer on its way when something else was asked for.
    const auto queued = std::exchange(bar.queued, std::nullopt);
    bar.going = !queued && result->next == Result::Then::Continue;
    std::string text;
    if (result->state != Result::State::Ok) text = findreplace::Message(*result);
    else if (*bar.find->Text() || bar.replaced) text = findreplace::CountText(*result);
    if (bar.replaced > 0) text = "Replaced " + std::to_string(bar.replaced) + (text.empty() ? "" : " · " + text);
    ShowReplaceState(result->state == Result::State::Ok || result->state == Result::State::TooLong
        || result->state == Result::State::Refused, text);
    if (queued) {
        ReplaceStep(*queued);
        return true;
    }
    if (result->next == Result::Then::Continue) {
        BMessage more(kReplaceContinue);
        more.AddUInt32("serial", bar.serial);
        BMessageRunner::StartSending(BMessenger(this), &more, kContinueAfter, 1);
    } else if (result->next == Result::Then::AskWithoutUndo) {
        const std::string question = "This text is so long that replacing with Undo would take about "
            + std::to_string(result->secondsLeft) + " seconds. Replace without Undo instead?";
        auto* alert = new BAlert("Replace All", question.c_str(), "Cancel", "Keep Undo", "Replace Without Undo", B_WIDTH_AS_USUAL, B_WARNING_ALERT);
        alert->SetShortcut(0, B_ESCAPE);
        auto* reply = new BMessage(kReplaceAnswer);
        reply->AddUInt32("serial", bar.serial);
        alert->Go(new BInvoker(reply, this));
    }
    return true;
}

void BrowserWindow::FindReplaceCommand(BMessage& message)
{
    auto& bar = fReplace;
    switch (message.what) {
    case kFindReplace:
        if (!fFindBar->IsHidden(fFindBar)) {
            fFindBar->Hide();
            if (auto* tab = ActiveTab(); tab && tab->view) tab->view->HideFindUI();
        }
        PageToolsLeavePage();
        if (!ReplaceBarShown()) bar.view->Show();
        StartReplace();
        bar.find->MakeFocus();
        bar.find->TextView()->SelectAll();
        break;
    case kCloseFindReplace: {
        if (!ReplaceBarShown()) break;
        ++bar.serial;
        bar.waiting = bar.going = false;
        bar.queued.reset();
        bar.view->Hide();
        auto* tab = ActiveTab();
        if (tab && tab->view) tab->view->MakeFocus();
        // The field has the focus back, its last match selected.
        if (tab && tab->id == bar.tab) ReplaceStep(Action::End);
        bar.waiting = false;
        break;
    }
    case kReplaceEdited:
        if (!ReplaceBarShown()) break;
        bar.replaced = 0;
        ReplaceStep(Action::Count);
        break;
    case kReplaceNext: ReplaceStep(Action::Next); break;
    case kReplacePrevious: ReplaceStep(Action::Previous); break;
    case kReplaceOne: bar.withoutUndo = false; ReplaceStep(Action::Replace); break;
    case kReplaceAll:
        bar.replaced = 0;
        bar.withoutUndo = false;
        ReplaceStep(Action::ReplaceAll);
        break;
    case kReplaceUndo: ReplaceStep(Action::UndoAll); break;
    case kReplaceContinue:
        if (ReplaceBarShown() && message.GetUInt32("serial", 0) == bar.serial && bar.going) ReplaceStep(bar.action);
        break;
    case kReplaceAnswer: {
        const int32 which = message.GetInt32("which", 0);
        if (which == 0 || !ReplaceBarShown() || message.GetUInt32("serial", 0) != bar.serial) break;
        bar.withoutUndo = which == 2;
        ReplaceStep(Action::ReplaceAll);
        break;
    }
    }
}

void BrowserWindow::SelectionCommand(uint32 what)
{
    auto* tab = ActiveTab();
    if (!tab || !tab->view || tab->processExited) return;
    const bool jump = what == kJumpToSelection;
    tab->view->EvaluateJavaScriptIsolated(jump ? pageselection::kJumpToSelectionScript : pageselection::kSelectionForFindScript,
        BMessenger(this), jump ? kJumpQuery : kFindSelectionQuery, tab->loadGeneration);
}

bool BrowserWindow::SelectionResult(const BMessage& message)
{
    const auto identifier = message.GetUInt64("identifier", 0);
    if (identifier != kJumpQuery && identifier != kFindSelectionQuery) return false;
    BMessenger view;
    auto* tab = ActiveTab();
    if (!tab || !tab->view || message.FindMessenger("view", &view) != B_OK || view != BMessenger(tab->view)) return true;
    const std::string result = message.GetString("result", "");
    if (identifier == kJumpQuery) {
        if (result == "true") return true;
    } else if (const auto text = pageselection::FindText(result); !text.empty()) {
        // This window's only, like what is typed there.
        fFindText->SetText(text.c_str());
        fStatus->SetText("Find Next looks for the selected text.");
        return true;
    }
    beep();
    fStatus->SetText("Nothing is selected on this page.");
    return true;
}

void BrowserWindow::EmailPageAddress()
{
    auto* tab = ActiveTab();
    const auto address = tab ? SharingAddress(*tab, true) : std::string();
    if (address.empty()) {
        fStatus->SetText("This page has no address to send.");
        return;
    }
    // A private page's address is only given away when asked for, as here.
    fProtocolHandlers->OpenOwn("mailto:?subject=" + MailtoEncode(tab->ShownTitle()) + "&body=" + MailtoEncode(address), tab->id, tab->url);
}

} // namespace summit
#endif
