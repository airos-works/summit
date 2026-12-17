// Copy Link with Highlight and Copy as Markdown (#644): the links they copy.
#include "core/PageLinks.h"
#include <iostream>

using namespace summit;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main()
{
    Expect(WithTextDirective("https://example.com/a", "text=Mount%20Everest,-is") == "https://example.com/a#:~:text=Mount%20Everest,-is",
        "a directive on an address without a fragment");
    Expect(WithTextDirective("https://example.com/a#History", "text=x") == "https://example.com/a#History:~:text=x",
        "the page's fragment stays");
    Expect(WithTextDirective("https://example.com/a#History:~:text=old", "text=new") == "https://example.com/a#History:~:text=new",
        "an old directive goes");
    Expect(WithTextDirective("https://example.com/a#:~:text=old&text=older", "text=new") == "https://example.com/a#:~:text=new",
        "all old directives go");
    Expect(WithTextDirective("https://example.com/#/route?x=1", "text=a%2Db") == "https://example.com/#/route?x=1:~:text=a%2Db",
        "hash routes stay");
    Expect(!WithTextDirective("https://example.com/", "text=a b"), "spaces are not a directive's");
    Expect(!WithTextDirective("https://example.com/", "text=a&text=b"), "one directive only");
    Expect(!WithTextDirective("https://example.com/", "javascript:alert(1)"), "not a text directive");
    Expect(!WithTextDirective("https://example.com/", "text="), "an empty directive");

    Expect(MarkdownLink("Mount Everest - Wikipedia", "https://en.wikipedia.org/wiki/Mount_Everest")
        == "[Mount Everest - Wikipedia](https://en.wikipedia.org/wiki/Mount_Everest)", "a plain link");
    Expect(MarkdownLink("  [Draft]  notes\\n\n", "https://example.com/a (1)") == "[\\[Draft\\] notes\\\\n](https://example.com/a%20%281%29)",
        "escaped title and address");
    Expect(MarkdownLink("", "https://example.com/") == "[https://example.com/](https://example.com/)", "the address for an empty title");
    Expect(MarkdownLink("x", "https://example.com/<b>") == "[x](https://example.com/%3Cb%3E)", "angle brackets");

    if (failures) return 1;
    std::cout << "page links: ok\n";
    return 0;
}
