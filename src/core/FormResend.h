#pragma once
// Showing the answer to a sent form (POST) again (#912): when it is not kept
// any more, Back, Forward and Reload send the form a second time, and an order
// or a payment may happen twice. Every front end asks here first.
//
// The engine names such a load itself: a navigation of the type "form
// resubmitted", for Reload too. The method alone is not enough: Back tries the
// kept copy first, with a POST that never leaves this computer.
//
// The front end holds the engine's decision while the question is open and
// refuses it when the tab closes, is unloaded, stops or goes elsewhere. A new
// try for the same address, while the question is open, takes the old one's
// place without a new question.

#include "Address.h"
#include "Protocol.h"

#include <string>
#include <string_view>

namespace summit {

// Who wanted the load.
enum class LoadStart {
    Page, // the page, an extension, a connected program, or not known
    Person, // Back, Forward or Reload in Summit's own interface
    // Nobody: a tab that returns after a restart, is woken or reopened, or a
    // reload Summit does itself (another tab's, after a crash, a changed
    // setting or a change of network).
    Summit,
};

enum class FormResend {
    Refuse, // nothing is sent, the page stays; a tab without a page shows FormNotSent
    Ask,
    ShowTabAndAsk, // the person reloads a tab that is not on screen
    Send, // without a question: only for WebDriver
};

struct FormResendFacts {
    LoadStart start = LoadStart::Page;
    bool onScreen = false; // the tab is, in a window or a tile
    bool questionOpen = false; // another one in this window
    // The person said no, or the page went on by itself while it was asked
    // about, and no other document has shown since: only the person asks again.
    bool refused = false;
    bool driven = false; // by WebDriver: nobody is there to answer
};

inline FormResend BeforeFormIsSentAgain(const FormResendFacts& facts)
{
    if (facts.start == LoadStart::Summit)
        return FormResend::Refuse;
    if (facts.driven)
        return FormResend::Send;
    if (facts.questionOpen)
        return FormResend::Refuse;
    if (facts.start == LoadStart::Person)
        return facts.onScreen ? FormResend::Ask : FormResend::ShowTabAndAsk;
    return facts.onScreen && !facts.refused ? FormResend::Ask : FormResend::Refuse;
}

// The host (and port) the form goes to, without a name and password in it.
inline std::string FormSite(std::string_view url)
{
    const auto origin = DisplayAddress(ProtocolOrigin(WithoutUserInfo(url)));
    const auto scheme = origin.find("://");
    return scheme == std::string::npos ? std::string("this site") : origin.substr(scheme + 3);
}

// The question. Cancel is the default button and what Escape and closing it mean.
struct FormResendQuestion {
    std::string title, text, confirm, cancel;
};
inline FormResendQuestion AskToSendFormAgain(std::string_view url)
{
    return { "Send the form again?",
        "This page is the answer to a form that was sent to " + FormSite(url)
            + ". To show it, Summit has to send the form once more. An order or a payment may then happen twice.",
        "Send Again", "Cancel" };
}

// With HTTPS-Only, and always in a Tor window: a form to an http address. Asked
// before anything is sent, with the engine's decision held in the same way, as
// the form's data is only in it. After the yes https is still tried first.
inline FormResendQuestion AskToSendFormOverHttp(std::string_view url)
{
    return { "Send this form without a secure connection?",
        "The page sends this form to an http address of " + FormSite(url) + ". Summit tries a secure connection first. If "
            + FormSite(url) + " has none, others on the network can read and change what you entered.",
        "Send", "Cancel" };
}

// What a tab shows that returned without its page. `confirm` opens the question.
struct FormNotSentPage {
    std::string title, text, confirm;
};
inline FormNotSentPage FormNotSent(std::string_view url)
{
    return { "The form was not sent again",
        "This page was the answer to a form that was sent to " + FormSite(url)
            + ". Summit does not send a form again by itself.",
        "Send the Form Again…" };
}

} // namespace summit
