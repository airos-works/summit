// #443, #446, #447: developer mode, site access helpers, the blocklist and
// the stores' verdicts.
#include "core/ExtensionBlocklist.h"
#include "core/ExtensionIdentity.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionUpdate.h"
#include <cstdio>
#include <filesystem>
#include <string>

static int checks, failures;
static void check(bool okay, const char* label)
{
    ++checks;
    if (!okay) ++failures;
    std::printf("%s %s\n", okay ? "PASS" : "FAIL", label);
}

int main()
{
    const std::string a(32, 'a'), b(32, 'b'), c(32, 'c');
    auto list = summit::ParseExtensionBlocklist("# comment\n" + a + "  # Bad VPN [adware]\r\n" + b + "\n" + c
        + "  # Maybe [divergent]\nnot-an-id\n" + std::string(32, 'z') + "\n");
    check(list.size() == 2, "the blocklist keeps valid IDs only, without [divergent] ones");
    check(list[a] == "Bad VPN [adware]" && list[b].empty(), "the blocklist keeps each entry's label");
    const auto root = std::filesystem::temp_directory_path() / "summit-blocklist-test";
    std::filesystem::remove_all(root);
    std::string error;
    check(!summit::SaveExtensionBlocklist(root, "<html>error</html>", error), "an error page is not saved as the blocklist");
    check(summit::ExtensionBlocklistDue(root, 1000), "a missing blocklist is due");
    check(summit::SaveExtensionBlocklist(root, a + "\n", error) && summit::LoadExtensionBlocklist(root).contains(a), "a list is saved and read");
    check(!summit::ExtensionBlocklistDue(root, std::time(nullptr)), "a fresh list is not due");
    std::filesystem::remove_all(root);

    const std::string id = "abcdefghijklmnopabcdefghijklmnop";
    check(summit::ChromeUpdateCheckVerdict("<gupdate><app appid=\"" + id + "\" status=\"ok\"><updatecheck status=\"noupdate\" _malware=\"true\"/></app></gupdate>", id)
        == "malware", "_malware marks malware");
    check(summit::ChromeUpdateCheckVerdict("<gupdate><app appid=\"" + id + "\" status=\"error-unknownApplication\"/></gupdate>", id) == "removed",
        "an unknown application was removed");
    check(summit::ChromeUpdateCheckVerdict("<gupdate><app appid=\"" + id + "\" status=\"ok\"><updatecheck status=\"noupdate\"/></app></gupdate>", id).empty(),
        "a listed extension has no verdict");

    summit::ExtensionPackageFacts facts;
    facts.identity = id;
    facts.storeSignatureRequired = true;
    check(!summit::ExtensionPackageProblem(facts).empty(), "an unsigned package needs developer mode");
    facts.xpiSignature = "verified";
    facts.xpiSigner = id;
    check(summit::ExtensionPackageProblem(facts).empty(), "a Mozilla-signed package installs without developer mode");
    facts.xpiSignature.clear();
    facts.storeSignatureRequired = false;
    check(summit::ExtensionPackageProblem(facts).empty(), "developer mode installs an unsigned package");

    using V = std::vector<std::string>;
    check(summit::ExtensionSiteGrantPatterns(V { "<all_urls>" }, "example.com") == V { "https://example.com/*", "http://example.com/*" },
        "all URLs cover both schemes of a site");
    check(summit::ExtensionSiteGrantPatterns(V { "https://*.example.com/*" }, "www.example.com") == V { "https://www.example.com/*" },
        "a subdomain pattern covers its scheme only");
    check(summit::ExtensionSiteGrantPatterns(V { "https://other.org/*" }, "example.com").empty(), "a site it does not ask for");
    check(summit::ExtensionSiteGrantPatterns(V { "<all_urls>" }, "a/b").empty(), "a malformed host");
    check(summit::ExtensionSiteAccessMode(V { "<all_urls>" }, V { }) == "click", "nothing granted is on click");
    check(summit::ExtensionSiteAccessMode(V { "<all_urls>" }, V { "<all_urls>" }) == "all", "all URLs granted");
    check(summit::ExtensionSiteAccessMode(V { "<all_urls>" }, V { "https://example.com/*" }) == "sites", "one site granted");
    check(summit::ExtensionSiteAccessMode(V { "https://a.com/x/*", "https://b.com/*" }, V { "https://a.com/*", "https://b.com/*" }) == "all",
        "every requested origin granted");

    const auto warnings = summit::ExtensionPermissionWarnings(nlohmann::json::parse(
        R"({"manifest_version":3,"permissions":["tabs","debugger","nativeMessaging"],"host_permissions":["<all_urls>"]})"));
    check(warnings.size() == 4 && warnings[0].find("all websites") != std::string::npos && warnings[1].find("Control pages") == 0
        && warnings[2].find("installed applications") != std::string::npos, "the riskiest permissions come first");
    check(summit::ExtensionPublisher(nlohmann::json::parse(R"({"author":{"email":"dev@example.com"}})")) == "dev@example.com", "the publisher");
    std::printf("EXTENSION_SAFETY_RESULT checks=%d failures=%d\n", checks, failures);
    return failures ? 1 : 0;
}
