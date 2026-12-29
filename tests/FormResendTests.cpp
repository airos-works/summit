#include "core/FormResend.h"
#include <iostream>

using namespace summit;

static int gFailures;
static void Expect(bool right, const std::string& what)
{
    if (!right) { ++gFailures; std::cerr << "FAILED: " << what << '\n'; }
}

int main()
{
    using enum FormResend;
    auto step = [](LoadStart start, bool onScreen = true, bool open = false, bool refused = false, bool driven = false) {
        return BeforeFormIsSentAgain({ start, onScreen, open, refused, driven });
    };
    Expect(step(LoadStart::Person) == Ask, "Back, Forward or Reload");
    Expect(step(LoadStart::Person, false) == ShowTabAndAsk, "Reload of another tab");
    Expect(step(LoadStart::Person, true, false, true) == Ask, "the person asks again after a no");
    Expect(step(LoadStart::Person, true, true) == Refuse, "one question at a time");
    Expect(step(LoadStart::Page) == Ask, "the page goes back itself");
    Expect(step(LoadStart::Page, false) == Refuse, "a page that is not on screen");
    Expect(step(LoadStart::Page, true, false, true) == Refuse, "the page tries again after a no");
    Expect(step(LoadStart::Page, true, true) == Refuse, "the page asks while a question is open");
    Expect(step(LoadStart::Person, false, true, true, true) == Send && step(LoadStart::Page, false, true, true, true) == Send, "WebDriver is not asked");
    for (int bits = 0; bits < 16; ++bits)
        Expect(step(LoadStart::Summit, bits & 1, bits & 2, bits & 4, bits & 8) == Refuse, "never by itself " + std::to_string(bits));
    Expect(BeforeFormIsSentAgain({}) == Refuse, "nothing known: not sent");

    Expect(FormSite("https://shop.example/pay?card=1") == "shop.example", "the site only: " + FormSite("https://shop.example/pay?card=1"));
    Expect(FormSite("http://shop.example:8080/pay") == "shop.example:8080", "with its port: " + FormSite("http://shop.example:8080/pay"));
    Expect(FormSite("https://bank.example@evil.example/") == "evil.example", "not the name in front of it: " + FormSite("https://bank.example@evil.example/"));
    Expect(FormSite("https://ann:secret@shop.example:8443/") == "shop.example:8443", "without a name and password: " + FormSite("https://ann:secret@shop.example:8443/"));
    Expect(FormSite("about:blank") == "this site", "no site: " + FormSite("about:blank"));
    const auto question = AskToSendFormAgain("https://shop.example/pay");
    Expect(question.title == "Send the form again?" && question.text.find(" shop.example.") != std::string::npos, "the question names the site");
    Expect(question.cancel == "Cancel" && question.confirm == "Send Again", "its buttons");
    Expect(FormNotSent("https://shop.example/pay").text.find("shop.example") != std::string::npos, "the page names the site");
    const auto plain = AskToSendFormOverHttp("http://ann@shop.example/pay?card=1");
    Expect(plain.text.find("http address of shop.example.") != std::string::npos && plain.text.find("card") == std::string::npos, "over http: names the site only");
    Expect(plain.confirm == "Send" && plain.cancel == "Cancel", "over http: its buttons");
    if (!gFailures) std::cout << "form resend tests passed\n";
    return gFailures ? 1 : 0;
}
