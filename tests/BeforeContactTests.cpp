#include "core/BeforeContact.h"
#include <iostream>
#include <set>

using namespace summit;

static int gFailures;
static void Expect(bool right, const std::string& what)
{
    if (!right) { ++gFailures; std::cerr << "FAILED: " << what << '\n'; }
}

int main()
{
    std::set<std::string> asks { "https://quiet.example/", "https://both.example/" }, bad { "https://bad.example/", "http://bad.example/", "https://both.example/" },
        blocked { "http://ads.example/" };
    int asked = 0;
    auto in = [&asked](const std::set<std::string>& set) { return [&asked, &set](const std::string& url) { ++asked; return set.contains(url); }; };
    ContactFacts facts { in(asks), in(bad), in(blocked) };
    using Q = ContactQuestion;
    Expect(QuestionBeforeContact("https://quiet.example/", facts) == Q::OffTheRecord, "a site on the off-the-record list");
    Expect(QuestionBeforeContact("https://bad.example/", facts) == Q::Dangerous, "a dangerous site");
    Expect(QuestionBeforeContact("http://ads.example/", facts) == Q::BlockedPage, "a blocked page");
    Expect(QuestionBeforeContact("https://good.example/", facts) == Q::None, "an ordinary site");
    Expect(QuestionBeforeContact("HTTP://bad.example/", facts) == Q::Dangerous, "a scheme in capitals");
    Expect(QuestionBeforeContact(" \thttps://bad.example/\n", facts) == Q::Dangerous, "white space around the address");
    for (const char* url : { "https:/bad.example/", "https:bad.example/", "https:\\\\bad.example/", "https:///bad.example/" })
        Expect(QuestionBeforeContact(url, facts) == Q::Dangerous, std::string("as the engine reads it: ") + url);
    Expect(QuestionBeforeContact("https://bad.exa\tmple/", facts) == Q::Dangerous, "a tab within the address");
    // Off the record first: "normally" then brings the warning.
    Expect(QuestionBeforeContact("https://both.example/", facts) == Q::OffTheRecord, "both: the first question");
    asks.erase("https://both.example/");
    Expect(QuestionBeforeContact("https://both.example/", facts) == Q::Dangerous, "both: after the first answer");
    bad.erase("https://both.example/");
    Expect(QuestionBeforeContact("https://both.example/", facts) == Q::None, "both: after the second answer");
    // A private window asks no off-the-record question, and still warns.
    Expect(QuestionBeforeContact("https://quiet.example/", { {}, facts.dangerous, facts.blockedPage }) == Q::None, "private: no off-the-record question");
    Expect(QuestionBeforeContact("https://bad.example/", { {}, facts.dangerous, facts.blockedPage }) == Q::Dangerous, "private: the warning");
    Expect(QuestionBeforeContact("https://bad.example/", {}) == Q::None, "nothing known");
    // Not contacted: nothing is looked up for them.
    asked = 0;
    for (const char* url : { "", "about:blank", "about:blank#off-the-record", "summit:history", "file:///tmp/a.html", "data:text/html,https://bad.example/",
             "https:", "https://", "mailto:a@bad.example" })
        Expect(QuestionBeforeContact(url, facts) == Q::None, url);
    Expect(asked == 0, "addresses that are not web addresses are not looked up");
    if (!gFailures) std::cout << "passed\n";
    return gFailures;
}
