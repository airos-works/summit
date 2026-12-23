#include "BeforeContact.h"
#include <cctype>

namespace summit {
// The address as the engine reads it, when it is a web address: no white space
// around it or line breaks in it, and "https:/a.example" or "https:a.example"
// have their slashes. Empty for others.
static std::string WebAddress(std::string_view text)
{
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ') text.remove_prefix(1);
    while (!text.empty() && static_cast<unsigned char>(text.back()) <= ' ') text.remove_suffix(1);
    std::string address;
    for (const char c : text)
        if (c != '\t' && c != '\n' && c != '\r') address += c;
    const size_t colon = address.find(':');
    if (colon == std::string::npos) return {};
    std::string scheme = address.substr(0, colon);
    for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const size_t host = address.find_first_not_of("/\\", colon + 1);
    if ((scheme != "http" && scheme != "https") || host == std::string::npos) return {};
    return scheme + "://" + address.substr(host);
}

ContactQuestion QuestionBeforeContact(std::string_view address, const ContactFacts& facts)
{
    const std::string url = WebAddress(address);
    if (url.empty()) return ContactQuestion::None;
    if (facts.asksForOffTheRecord && facts.asksForOffTheRecord(url)) return ContactQuestion::OffTheRecord;
    if (facts.dangerous && facts.dangerous(url)) return ContactQuestion::Dangerous;
    if (facts.blockedPage && facts.blockedPage(url)) return ContactQuestion::BlockedPage;
    return ContactQuestion::None;
}
}
