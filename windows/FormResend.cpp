// The answer to a sent form (POST) again (#912): Back, Forward and Reload ask
// before the form is sent a second time, and Summit never sends one by itself.
// The rules and the words are src/core/FormResend.
#include "Browser.h"
#include "DialogLook.h"
#include "MainThread.h"
#include "Script.h"
#include "SiteWarnings.h"
#include "core/FormResend.h"

#include <WebKit/WKFrameInfoRef.h>
#include <WebKit/WKFramePolicyListener.h>
#include <WebKit/WKNavigationActionRef.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKURLRequest.h>
#include <commctrl.h>

namespace summit::win {
namespace {
// A decision that the engine waits for while the person is asked.
struct Question {
    int64_t tab = 0;
    const Window* window = nullptr;
    WKPageRef page = nullptr;
    WKNavigationActionRef action = nullptr;
    WKFramePolicyListenerRef listener = nullptr;
    std::string url;
    bool mainFrame = false;
    HWND dialog = nullptr;

    Question(Tab& from, WKPageRef page, WKNavigationActionRef action, WKFramePolicyListenerRef listener, std::string url, bool mainFrame)
        : tab(from.id), window(&from.window), page(page), action(action), listener(listener), url(std::move(url)), mainFrame(mainFrame)
    {
        WKRetain(page);
        WKRetain(action);
        WKRetain(listener);
    }
    ~Question()
    {
        WKRelease(listener);
        WKRelease(action);
        WKRelease(page);
    }
    Question(const Question&) = delete;
};
// Main thread only.
std::vector<std::shared_ptr<Question>> questions;

// Nothing is sent, and the page that is there stays.
void giveUp(WKFramePolicyListenerRef listener)
{
    WKFramePolicyListenerIgnore(listener);
}

Tab* tabOf(const Question& question)
{
    auto* tab = tabWithID(question.tab);
    return tab && tab->page == question.page && !tab->window.closing ? tab : nullptr;
}

HRESULT CALLBACK dialogEvent(HWND window, UINT event, WPARAM elapsed, LPARAM, LONG_PTR data)
{
    auto& question = *reinterpret_cast<Question*>(data);
    if (event == TDN_CREATED) question.dialog = window;
    if (event == TDN_DESTROYED) question.dialog = nullptr;
    // A click that a page timed to land here is not an answer.
    if (event == TDN_CREATED || event == TDN_TIMER) SendMessageW(window, TDM_ENABLE_BUTTON, IDYES, event == TDN_TIMER && elapsed >= 700);
    // The tab went, or another one is shown.
    if (event == TDN_TIMER)
        if (auto* tab = tabOf(question); !tab || !tab->window.onScreen(*tab)) SendMessageW(window, WM_CLOSE, 0, 0);
    return S_OK;
}

bool ask(HWND parent, Question& question)
{
    const auto words = AskToSendFormAgain(question.url);
    const auto title = wide(words.title), text = wide(words.text), confirm = wide(words.confirm), cancel = wide(words.cancel);
    const TASKDIALOG_BUTTON buttons[] = { { IDYES, confirm.c_str() }, { IDCANCEL, cancel.c_str() } };
    TASKDIALOGCONFIG config { sizeof(config) };
    config.hwndParent = parent;
    config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER | TDF_POSITION_RELATIVE_TO_WINDOW;
    config.pszWindowTitle = L"Summit";
    config.pszMainIcon = TD_WARNING_ICON;
    config.pszMainInstruction = title.c_str();
    config.pszContent = text.c_str();
    config.cButtons = 2;
    config.pButtons = buttons;
    config.nDefaultButton = IDCANCEL;
    config.pfCallback = dialogEvent;
    config.lpCallbackData = LONG_PTR(&question);
    int button = 0;
    return SUCCEEDED(showTaskDialog(&config, &button, nullptr, nullptr)) && button == IDYES;
}

// A tab without its page says so and offers to send the form.
void warnUnsent(Tab& tab, const std::string& url)
{
    SiteWarning found;
    found.url = url;
    found.form = true;
    tab.warn(found);
}

void notSent(const Question& question)
{
    auto* tab = tabOf(question);
    if (!tab) return giveUp(question.listener);
    tab->formRefused = true;
    tab->loadStart = LoadStart::Page;
    if (question.mainFrame && tab->arrivedURL().empty() && !tab->record.sessionState.empty()) {
        giveUp(question.listener);
        warnUnsent(*tab, question.url);
    } else tab->refuse(question.action, question.listener);
}

void askNow(const std::shared_ptr<Question>& question)
{
    if (std::ranges::find(questions, question) == questions.end()) return;
    auto* tab = tabOf(*question);
    if (tab && !tab->window.onScreen(*tab)) tab->window.selectTab(tab->id);
    const bool can = tab && tab->window.onScreen(*tab) && IsWindowEnabled(tab->window.hwnd);
    // The question runs the message loop.
    const bool send = can && ask(tab->window.hwnd, *question);
    if (!std::erase(questions, question)) return; // given up meanwhile
    tab = tabOf(*question);
    if (!send || !tab) return notSent(*question);
    tab->formRefused = false;
    if (question->mainFrame) tab->noteMethod(question->action);
    auto& app = tab->window.app;
    if (!app.holdNavigation(question->page, question->action, question->listener)) app.letNavigationGo(question->page, question->action, question->listener);
}
}

bool Tab::holdsForm(WKNavigationActionRef action, WKFramePolicyListenerRef listener)
{
    if (WKNavigationActionGetNavigationType(action) != kWKFrameNavigationTypeFormResubmitted) return false;
    const auto frame = adopt(WKNavigationActionCopyTargetFrameInfo(action));
    const bool mainFrame = !frame || WKFrameInfoGetIsMainFrame(frame.get());
    const auto url = urlString(adopt(WKURLRequestCopyURL(adopt(WKNavigationActionCopyRequest(action)).get())).get());
    // The same step once more, while the question about it is open: it takes
    // the place of the one the engine has given up.
    for (auto& open : questions)
        if (open->tab == id && open->page == page && open->mainFrame == mainFrame && open->url == url) {
            WKRetain(action);
            WKRetain(listener);
            const auto oldAction = std::exchange(open->action, action);
            const auto oldListener = std::exchange(open->listener, listener);
            giveUp(oldListener);
            WKRelease(oldListener);
            WKRelease(oldAction);
            return true;
        }
    FormResendFacts facts;
    facts.start = loadStart;
    facts.onScreen = window.onScreen(*this) && !window.minimized;
    facts.refused = formRefused;
    facts.questionOpen = std::ranges::any_of(questions, [this](auto& open) { return open->window == &window; });
    const auto what = BeforeFormIsSentAgain(facts);
    if (what == FormResend::Send) return false;
    auto question = std::make_shared<Question>(*this, page, action, listener, url, mainFrame);
    if (what == FormResend::Refuse) {
        // Not from inside the engine's call.
        onMain([question] { notSent(*question); });
        return true;
    }
    questions.push_back(question);
    onMain([question] { askNow(question); });
    return true;
}

// The tab stops or goes elsewhere: its question ends, and nothing is sent.
void Tab::dropForm()
{
    for (const auto& open : std::vector(questions))
        if (open->tab == id && std::erase(questions, open)) {
            formRefused = true;
            giveUp(open->listener);
            if (open->dialog) PostMessageW(open->dialog, WM_CLOSE, 0, 0);
        }
}

// The button of the page that a tab shows which came back without its page.
void Tab::resendForm()
{
    if (!warning || !warning->form) return;
    warning.reset();
    release();
    failed = false;
    error.clear();
    loadStart = LoadStart::Person;
    load();
    window.noticeChanged(*this);
}

void Tab::reloadByItself()
{
    if (!page) return;
    loadStart = LoadStart::Summit;
    WKPageReload(page);
}
}
