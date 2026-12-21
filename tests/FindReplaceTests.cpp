// Find and Replace (#710): the request put into the script and the answers.
// The script itself runs in the engine only: docs/browser-ui.md says how it
// was checked there.
#include "core/FindReplace.h"
#include "core/PageScriptText.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

int main()
{
    using namespace summit::findreplace;
    Options options;
    options.find = "a\"b</script>\xe2\x80\xa8";
    options.replace = "\\n\n";
    options.wholeWord = true;
    const auto script = Script(Action::ReplaceAll, options);
    CHECK(script.front() == '(' && script.back() == ')');
    CHECK(script.find("</script>") == std::string::npos && script.find("\xe2\x80\xa8") == std::string::npos);
    CHECK(script.find("\"find\":\"a\\\"b\\u003c/script>\\u2028\"") != std::string::npos);
    CHECK(script.find("\"action\":\"replaceAll\"") != std::string::npos && script.find("\"wholeWord\":true") != std::string::npos);
    CHECK(Script(Action::End).find("\"action\":\"end\"") != std::string::npos);
    options.find.assign(kMaximumText - 1, 'x');
    options.find += "\xc3\xa9";
    CHECK(Script(Action::Count, options).find("x\",\"matchCase\"") != std::string::npos);
    options.find = "\xff bad";
    CHECK(!Script(Action::Count, options).empty());
    CHECK(summit::pagescript::Clipped("a\xc3\xa9", 2) == "a" && summit::pagescript::Clipped("a\xc3\xa9", 3) == "a\xc3\xa9");

    auto result = ParseResult(R"({"state":"ok","next":"continue","count":12,"current":3,"replaced":2,"more":false})");
    CHECK(result && result->state == Result::State::Ok && result->next == Result::Then::Continue && result->replaced == 2);
    CHECK(result && CountText(*result) == "3 of 12" && Message(*result).empty());
    result = ParseResult(R"({"state":"ok","next":"ask","count":5,"current":9,"seconds":40})");
    CHECK(result && result->next == Result::Then::AskWithoutUndo && result->secondsLeft == 40 && result->current == 5);
    result = ParseResult(R"({"state":"ok","next":"done","count":20000,"more":true,"current":1,"selection":"foo"})");
    CHECK(result && CountText(*result) == "More than 20000 matches" && result->selection == "foo");
    CHECK(CountText(*ParseResult(R"({"state":"ok","count":1})")) == "1 match" && CountText(*ParseResult(R"({"state":"ok"})")) == "No matches");
    for (const char* state : { "none", "password", "readonly", "frame", "refused", "toolong" }) {
        const auto answer = ParseResult(std::string("{\"state\":\"") + state + "\"}");
        CHECK(answer && !Message(*answer).empty());
    }
    CHECK(ParseResult(R"({"state":"ok","count":-4,"replaced":1e300,"current":"x"})")->count == 0);
    CHECK(!ParseResult("") && !ParseResult("[]") && !ParseResult("null") && !ParseResult(R"({"state":"what"})") && !ParseResult(R"({"state":5})"));
    if (!failures) std::puts("Find and Replace tests passed");
    return failures != 0;
}
