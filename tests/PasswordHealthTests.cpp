// Password health (#423), risky downloads (#436) and the built-in pages'
// policy (#438).
#include "core/PasswordHealth.h"
#include "core/DownloadText.h"
#include "core/InternalPages.h"
#include <iostream>
using namespace summit;
static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::cerr << __LINE__ << ": " #x "\n"; } } while (0)

int main()
{
    CHECK(WeakPassword("password"));
    CHECK(WeakPassword("123456789"));
    CHECK(WeakPassword("aaaaaaaaaaaa"));
    CHECK(WeakPassword("qwertyuiop"));
    CHECK(WeakPassword("abc12"));
    CHECK(WeakPassword("summer2024"));
    CHECK(!WeakPassword("correct horse battery staple"));
    CHECK(!WeakPassword("T7#qv!2mZp@9"));

    const std::vector<std::string> known { "paypal.com", "github.com", "example.org", "google.com" };
    CHECK(LookAlikeOf("www.paypa1.com", known) == "paypal.com");
    CHECK(LookAlikeOf("login.paypai.com", known) == "paypal.com");
    CHECK(LookAlikeOf("githb.com", known) == "github.com");
    CHECK(LookAlikeOf("g1thub.com", known) == "github.com");
    CHECK(LookAlikeOf("www.paypal.com", known).empty());
    CHECK(LookAlikeOf("google.de", known).empty());
    CHECK(LookAlikeOf("wikipedia.org", known).empty());
    CHECK(LookAlikeOf("ab.com", { "ac.com" }).empty());
    // Unicode look-alikes, as the engine gives hosts (IDNA, #423).
    CHECK(LookAlikeOf("www.xn--pypl-53dc.com", known) == "paypal.com");
    CHECK(LookAlikeOf("xn--paypl-uqa.com", known) == "paypal.com");
    CHECK(LookAlikeOf("xn--githu-10e.com", known) == "github.com");
    CHECK(LookAlikeOf("xn--ggle-55da.com", { "google.com" }) == "google.com");
    CHECK(LookAlikeOf("xn--pple-43d.com", { "apple.com" }) == "apple.com");
    CHECK(LookAlikeOf("xn--bcher-kva.com", { "apple.com", "github.com" }).empty());
    CHECK(LookAlikeOf("xn--invalid-.com", known).empty());

    // SHA-1 of "password": 5BAA6 1E4C9B93F3F0682250B6CF8331B7EE68FD8.
    const std::string answer = "003D68EB55068C33ACE09247EE4C639306B:3\r\n1E4C9B93F3F0682250B6CF8331B7EE68FD8:10434004\r\n"
                               "011053FD0102E94D6AE2F8B83D76FAF94F6:0\r\n";
    CHECK(BreachCount(answer, "5BAA61E4C9B93F3F0682250B6CF8331B7EE68FD8") == 10434004);
    CHECK(BreachCount(answer, "5BAA6011053FD0102E94D6AE2F8B83D76FAF94F6") == 0);
    CHECK(BreachCount(answer, "5BAA6FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF") == 0);

    CHECK(RiskyToOpen("setup.sh"));
    CHECK(RiskyToOpen("Invoice.PDF.exe"));
    CHECK(RiskyToOpen("thing.hpkg"));
    CHECK(!RiskyToOpen("photo.jpg"));
    CHECK(!RiskyToOpen("notes.txt"));

    const std::string page = WithPagePolicy("<!doctype html><meta charset=\"utf-8\"><title>t</title><script>go()</script>", { "<script>go()</script>" });
    CHECK(page.find("Content-Security-Policy") != std::string::npos);
    CHECK(page.find("script-src 'nonce-") != std::string::npos);
    CHECK(page.find("<script nonce=\"") != std::string::npos);
    CHECK(page.find("<script>go()") == std::string::npos);
    const std::string other = WithPagePolicy("<!doctype html><meta charset=\"utf-8\"><script>evil()</script>", {});
    CHECK(other.find("<script>evil()") != std::string::npos);

    std::cout << checks - failures << "/" << checks << " checks passed\n";
    return failures ? 1 : 0;
}
