#pragma once
// One GET of Summit's own with the cookies a page's session has for the
// address (HttpOnly ones too), through the profile's proxy and secure DNS:
// a page's search description (#721), live folders (#737). No redirects are
// followed, no answer is a question for a password, nothing is kept. A server
// whose certificate fails the check is asked only if the user accepted exactly
// that certificate for it on a page.
#include <Messenger.h>
#include <functional>
#include <string>
#include <vector>

class BWebKitView;

namespace summit {
struct SessionResponse {
    int status = 0;          // 0: no answer
    std::string body, error; // error in words, for status 0
};
// done runs once, in a thread of its own. The view's cookies are asked for
// before this returns, so the view may go afterwards. accepted: SHA-256 of the
// certificates accepted for the address's host (Profile::AcceptedCertificates).
void GetWithSession(BWebKitView* view, const std::string& url, const std::string& accept, size_t limit,
    std::vector<std::string> accepted, std::function<void(SessionResponse)> done);
}
