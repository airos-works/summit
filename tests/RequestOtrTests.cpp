// Request-OTR (#345): Brave's list format and the site of a visit.
#include "core/RequestOtr.h"
#include <fstream>
#include <iostream>
#include <sstream>

using namespace summit::requestotr;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}

bool Has(const std::vector<std::string>& hosts, const std::string& host)
{
    for (const auto& entry : hosts) if (entry == host) return true;
    return false;
}
}

int main(int argc, char** argv)
{
    const auto hosts = ParseList(R"([
        {"include": ["https://www.Example.org/*", "*://*.example.net/help/*"], "exclude": []},
        {"include": ["http://plain.example.com:8080/*"]},
        {"include": ["https://*/*", "https://a*b.example.com/*", "no-scheme.example.com/*", "ftp://ftp.example.com/*"]},
        {"include": ["https://excluded.example.com/*"], "exclude": ["https://excluded.example.com/public/*"]},
        {"include": ["https://www.example.org/again/*"]},
        "junk", {"include": "not a list"}
    ])");
    Expect(hosts.size() == 3, "three hosts (" + std::to_string(hosts.size()) + ")");
    Expect(Has(hosts, "www.example.org") && Has(hosts, "example.net") && Has(hosts, "plain.example.com"), "hosts read");
    Expect(!Has(hosts, "excluded.example.com"), "rules with exclusions skipped");
    Expect(ParseList("{}").empty() && ParseList("not json").empty(), "not a list");

    Expect(VisitSite("https://help.example.org/page?x") == "example.org", "registrable domain");
    Expect(VisitSite("https://news.bbc.co.uk/") == "bbc.co.uk", "two-label suffix");
    Expect(VisitSite("http://localhost:8931/otr") == "localhost", "single label");
    Expect(VisitSite("http://192.168.1.219:8931/") == "192.168.1.219", "IP address");
    Expect(VisitSite("about:blank").empty() && VisitSite("summit:home").empty(), "only http(s)");
    Expect(OnSite("https://www.example.org/x", "example.org") && OnSite("https://EXAMPLE.org", "example.org"), "on site");
    Expect(!OnSite("https://notexample.org/", "example.org") && !OnSite("https://example.org.evil.com/", "example.org")
        && !OnSite("https://example.org/", ""), "not on site");

    // The bundled list (Brave's request-otr.json).
    if (argc > 1) {
        std::ifstream file(std::string(argv[1]) + "/request-otr.json");
        std::stringstream text;
        text << file.rdbuf();
        const auto bundled = ParseList(text.str());
        Expect(bundled.size() >= 5, "bundled list read (" + std::to_string(bundled.size()) + " hosts)");
        Expect(Has(bundled, "www.loveisrespect.org") && Has(bundled, "nnedv.org"), "bundled hosts");
    }
    if (failures) return 1;
    std::cout << "request-otr: ok\n";
    return 0;
}
