#if SUMMIT_MODERN_WEBKIT
// Before a sent form is sent again (#912): Back, Forward and Reload to the
// answer of a form (POST) ask first, when the answer is not kept any more. The
// engine holds the load (B_WEBKIT_FORM_RESEND_REQUESTED); when to ask, and the
// words, are core/FormResend.h's.

#include "BrowserWindow.h"

#include "core/Address.h"
#include "core/FormResend.h"
#include "core/Wording.h"
#include "Messages.h"
#include "PromptGuard.h"

#include <Alert.h>
#include <Invoker.h>
#include <cstdio>

namespace summit {

void BrowserWindow::LoadStarts(Tab& tab, LoadStart start)
{
    tab.loadStart = start;
    tab.byForgetting.Starts(start != LoadStart::Summit);
    tab.loadStartGeneration = tab.loadGeneration;
}

#ifdef B_WEBKIT_HAS_FORM_RESEND
void BrowserWindow::FormResendRequested(const BMessage& message)
{
    const uint64 identifier = message.GetUInt64("identifier", 0);
    if (!identifier) return;
    if (message.GetBool("withdrawn", false)) {
        // The tab went elsewhere, or its page closed or crashed.
        if (fFormQuestion.identifier == identifier) DropFormQuestion(fFormQuestion.tab);
        return;
    }
    BMessenger view;
    auto* tab = message.FindMessenger("view", &view) == B_OK ? FindTab(view) : nullptr;
    if (!tab) {
        BWebKitView::AnswerFormResend(identifier, false);
        return;
    }
    const std::string url = message.GetString("url", "");
    const bool mainFrame = message.GetBool("main_frame", true);
    FormResendFacts facts;
    facts.start = tab->loadStart;
    facts.onScreen = TabOnScreen(tab->id);
    facts.questionOpen = fFormQuestion.identifier != 0;
    facts.refused = tab->formRefused;
    auto what = BeforeFormIsSentAgain(facts);
    if (what == FormResend::ShowTabAndAsk) {
        const int64 id = tab->id;
        SelectTab(id);
        tab = FindTabByID(id);
        if (!tab || !TabOnScreen(id)) what = FormResend::Refuse;
    }
    if (what == FormResend::Refuse) {
        BWebKitView::AnswerFormResend(identifier, false);
        if (!tab) return;
        std::fprintf(stderr, "Summit: a form is not sent again: %s\n", LogAddress(url, Unrecorded(*tab) || tab->container).c_str());
        if (!mainFrame) return;
        tab->loadStart = LoadStart::Page;
        if (tab->hasPage && !tab->processExited && !tab->crashView) return;
        // A tab that returned: its list, with the form, for the person's Reload.
        if (tab->unsentForm.empty()) tab->unsentForm = tab->sessionState;
        ShowSafetyWarning(*tab, url, "form-not-sent");
        return;
    }
    const auto words = AskToSendFormAgain(url);
    // A page can bring the question up (history.back()): it takes no input in
    // its first moments, and Return and Escape send nothing.
    auto* alert = new GuardedAlert(words.title.c_str(), (words.title + "\n\n" + words.text).c_str(), words.cancel.c_str(), PlatformCase(words.confirm).c_str(),
        nullptr, B_WIDTH_AS_USUAL, B_WARNING_ALERT);
    alert->SetShortcut(0, B_ESCAPE);
    alert->SetDefaultButton(alert->ButtonAt(0));
    alert->SetFeel(B_FLOATING_SUBSET_WINDOW_FEEL);
    alert->AddToSubset(this);
    alert->CenterIn(Frame());
    fFormQuestion = { identifier, tab->id, BMessenger(alert) };
    auto* answer = new BMessage(kFormResendAnswer);
    answer->AddUInt64("identifier", identifier);
    alert->Go(new BInvoker(answer, this));
}

void BrowserWindow::AnswerFormQuestion(uint64 identifier, bool send)
{
    if (!identifier || fFormQuestion.identifier != identifier) return;
    const auto question = std::exchange(fFormQuestion, {});
    auto* tab = FindTabByID(question.tab);
    send = send && tab && TabOnScreen(question.tab);
    BWebKitView::AnswerFormResend(identifier, send);
    if (!tab) return;
    tab->formRefused = !send;
    if (send) return;
    tab->loadStart = LoadStart::Page;
    std::fprintf(stderr, "Summit: a form is not sent again: cancelled\n");
}
#endif

void BrowserWindow::DropFormQuestion(int64 id)
{
#ifdef B_WEBKIT_HAS_FORM_RESEND
    if (!fFormQuestion.identifier || fFormQuestion.tab != id) return;
    const auto question = std::exchange(fFormQuestion, {});
    BWebKitView::AnswerFormResend(question.identifier, false);
    if (auto* tab = FindTabByID(id)) tab->formRefused = true;
    question.alert.SendMessage(B_QUIT_REQUESTED);
#else
    (void)id;
#endif
}

bool BrowserWindow::SendUnsentForm(Tab& tab)
{
#if defined(B_WEBKIT_HAS_FORM_RESEND) && defined(B_WEBKIT_HAS_SESSION_STATE)
    if (tab.unsentForm.empty() || !tab.view) return false;
    // The question comes first (FormResendRequested).
    LoadStarts(tab, LoadStart::Person);
    return tab.view->RestoreSessionState(tab.unsentForm.data(), tab.unsentForm.size()) == B_OK;
#else
    (void)tab;
    return false;
#endif
}

}
#endif
