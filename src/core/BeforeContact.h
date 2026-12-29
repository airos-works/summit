#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace summit {
// What has to be asked before a tab may contact an address. The engine
// connects to an address it is given to load before it asks the application
// about the navigation, so an application asks this where its tabs load an
// address, and again for each navigation, for links and redirects.
enum class ContactQuestion {
    None,
    OffTheRecord, // the site is on the list of those that ask for such visits (#345)
    Dangerous, // on the lists of fraudulent and malicious sites (#483)
    BlockedPage, // a page that the filter lists block (#636)
};
// What the application knows, asked only when it matters. One that is not set
// does not apply: no off-the-record question in private windows and web apps.
struct ContactFacts {
    std::function<bool(const std::string& url)> asksForOffTheRecord, dangerous, blockedPage;
};
// None for everything but http and https addresses, which are not contacted.
// An answer (visit anyway, visit normally) has to show in the facts, or the
// question comes again.
ContactQuestion QuestionBeforeContact(std::string_view url, const ContactFacts&);
}
