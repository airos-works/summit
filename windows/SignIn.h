#pragma once

#include "Browser.h"
#include "core/HttpSignIn.h"
#include <WebKit/WKAuthenticationChallenge.h>
#include <WebKit/WKCredential.h>
#include <functional>

namespace summit::win {

// Servers and proxies that ask for a name and password by HTTP (#800): the
// question is over the tab that loads from them, one at a time in a window.
// Every page that waits for an answer holds one of the engine's few
// connections to its server. When the tab in front gets none, it shows the
// question of another tab for the same server and session.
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
    // failed: no answer came in time, or no connection.
    void ended(int64_t tab, bool failed = false);
    void closed(int64_t tab);
    // A name and password that an address had, for the question of its server.
    void fill(const Tab&, httpsignin::AddressSignIn);

private:
    struct Waiting {
        int64_t tab;
        httpsignin::Request request;
        std::string origin; // of the page the tab goes to, or has
        Owned<WKAuthenticationChallengeRef> challenge;
    };
    // behind: the tab in front, when the question is another tab's.
    void ask(Window&, int64_t tab, httpsignin::Request, int64_t behind = 0);
    const Waiting* holding(Window&);
    void look();
    std::vector<Waiting> take(const std::function<bool(const Waiting&)>&);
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
    struct Tried {
        httpsignin::Request request;
        std::wstring name;
        // Until it is refused or the tab loads something else: when the page
        // comes, the other tabs of the server get it as well.
        Owned<WKCredentialRef> credential;
    };
    std::map<int64_t, Tried> fTried;
    // The open question.
    HWND fDialog = nullptr;
    int64_t fShown = 0, fBehind = 0;
    bool fWithdrawn = false; // it closed by itself: nobody said no
    bool fAgain = false; // the tab in front gave up in the meantime
    ULONGLONG fFreed = 0; // when another tab's question was cancelled (GetTickCount64)
    UINT_PTR fTimer = 0;
};

}
