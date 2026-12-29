#include "core/BlockElement.h"

#include <iostream>

using namespace summit::blockelement;

static int failures = 0;
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::cerr << "FAIL " << __LINE__ << ": " #__VA_ARGS__ "\n"; ++failures; } } while (0)

int main()
{
    CHECK(RuleHost("https://user:pw@WWW.Example.com:8443/a?b#c") == "www.example.com" && RuleHost("https://example.com?x") == "example.com");
    CHECK(RuleHost("http://[2001:db8::1]:80/") == "2001:db8::1" && RuleHost("about:blank").empty());

    CHECK(Rule("example.com", ".ad") == "example.com##.ad" && Selector("example.com##  .ad ") == ".ad" && Selector("||ads.example^").empty());
    CHECK(Selector("example.com##img[src=\"a##b\"]") == "img[src=\"a##b\"]");

    CHECK(AppliesTo("example.com##.ad", "example.com") && AppliesTo("example.com##.ad", "www.example.com") && AppliesTo("##.ad", "a.test"));
    CHECK(!AppliesTo("example.com##.ad", "badexample.com") && !AppliesTo("www.example.com##.ad", "example.com") && !AppliesTo("||x^", "x"));
    CHECK(AppliesTo("a.test, example.com##.ad", "example.com") && !AppliesTo("~example.com##.ad", "www.example.com") && AppliesTo("~example.com##.ad", "a.test"));
    CHECK(!AppliesTo("example.com,~www.example.com##.ad", "www.example.com"));

    CHECK(Problem("  ") == "Enter a rule." && Problem("a.test##.x\nb.test##.y") == "A rule is one line." && Problem("example.com##.ad").empty());
    CHECK(Problem("example.com##+js(no-such-thing)").starts_with("Summit cannot apply this rule: "));

    CHECK(Started("true") && !Started("false") && !Started("") && !Started("{}"));
    auto state = ParseState(R"({"state":"picked","candidates":[{"selector":"#ad","count":1},{"selector":".ad\nevil.test##.x","count":1},{"selector":5},{"count":2},{"selector":".ad","count":-4}]})");
    CHECK(state.state == State::Picked && state.candidates.size() == 2 && state.candidates[0] == std::pair<std::string, int>("#ad", 1) && state.candidates[1].second == 0);
    CHECK(ParseState(R"({"state":"picking"})").state == State::Picking);
    for (const auto* wrong : { "", "null", "[]", "{}", R"({"state":1})", R"({"state":"cancelled"})", "{\"state\":" }) CHECK(ParseState(wrong).state == State::Cancelled);
    CHECK(ParsePreview("3") == 3 && ParsePreview("-1") == -1 && ParsePreview("\"3\"") == -1 && ParsePreview("") == -1);

    // What is typed cannot leave its string.
    CHECK(PreviewScript("a\"); alert(1); (\"") == "JSON.stringify(summitPicker.preview(\"a\\\"); alert(1); (\\\"\"))");
    CHECK(FinishScript("").find("preview") == std::string::npos && FinishScript(".ad").find("summitPicker.preview(\".ad\")") != std::string::npos);
    CHECK(StartScript("S", 10.26, 5).ends_with("summitPicker.start(10.3, 5.0))"));

    CHECK(PreviewText(-1).starts_with("That is not") && PreviewText(0).starts_with("The rule matches nothing") && PreviewText(1) == "Hides 1 element on this page." && CountText(2) == "2 elements");
    if (!failures) std::cout << "ok\n";
    return failures != 0;
}
