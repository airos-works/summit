#pragma once

#include "Browser.h"
#include "core/HttpSignIn.h"
#include <WebKit/WKAuthenticationChallenge.h>

namespace summit::win {

// Servers and proxies that ask for a name and password by HTTP (#800): the
// question is over the tab that loads from them, one at a time in a window.
// Nothing is saved: the engine keeps an answer in memory for its session.
class SignIns {
public:
    void asked(Tab&, WKAuthenticationChallengeRef);
    // A tab is shown, or its window can take a question.
    void show(Window&);
    // The tab's load began, brought its page or ended; the tab is closed. What
    // still waits then gets no answer.
    void started(const Tab&);
    void arrived(int64_t tab);
    void ended(int64_t tab);
    void closed(int64_t tab);
    // A name and password that an address had, for the question of its server.
    void fill(const Tab&, httpsignin::AddressSignIn);

private:
    struct Waiting {
        int64_t tab;
        httpsignin::Request request;
        Owned<WKAuthenticationChallengeRef> challenge;
    };
    void ask(Window&, int64_t tab, httpsignin::Request);
    std::vector<Waiting> fWaiting;
    // What was cancelled in a tab, until it loads a page after another key or
    // click: neither the http try after an https one nor a page that loads
    // itself again asks once more.
    struct Refused {
        int64_t tab;
        httpsignin::Request request;
        ULONGLONG at; // GetTickCount64
    };
    std::vector<Refused> fRefused;
    std::map<int64_t, httpsignin::AddressSignIn> fAddress;
    // The name last tried in a tab, for the question after a refusal.
    std::map<int64_t, std::pair<httpsignin::Request, std::wstring>> fTried;
    // The open question.
    HWND fDialog = nullptr;
    int64_t fShown = 0;
};

}
