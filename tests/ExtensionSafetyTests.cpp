// #443, #446, #447: developer mode, site access helpers, the blocklist and
// the stores' verdicts.
#include "core/ExtensionBlocklist.h"
#include "core/ExtensionIdentity.h"
#include "core/ExtensionManagement.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionUpdateCheck.h"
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

    // Updates never widen what the user allowed.
    using Sites = std::vector<std::pair<std::string, double>>;
    auto update = [](V oldPermissions, V oldOrigins, V permissions, V origins, Sites granted, bool files = false) {
        summit::InstalledExtension replaced;
        replaced.permissions = oldPermissions;
        replaced.origins = oldOrigins;
        replaced.allowFileURLs = files;
        return summit::ExtensionGrantsForUpdate(replaced, permissions, origins, granted);
    };
    const V all { "<all_urls>" }, web { "*://*/*" };
    const double later = 4e12;
    auto g = update({ "storage" }, all, { "storage" }, all, { });
    check(g.permissions.empty() && g.origins.empty(), "a silent update leaves withheld sites withheld");
    g = update({ "storage" }, all, { "storage", "tabs" }, all, { { "http://127.0.0.1/*", later }, { "https://127.0.0.1/*", later } });
    check(g.permissions == V { "tabs" } && g.origins.empty(), "approving a permission grants no site over a day grant");
    g = update({ }, all, { }, all, { { "https://a.com/*", 0 } });
    check(g.origins.empty(), "specific sites stay specific");
    g = update({ }, all, { }, { "<all_urls>", "https://bank.com/*" }, { { "https://a.com/*", 0 } });
    check(g.origins.empty(), "a new site under a withheld pattern stays withheld");
    g = update({ "storage", "userScripts" }, { }, { "storage", "userScripts" }, { }, { });
    check(g.permissions.empty(), "userScripts stays off");
    g = update({ "storage" }, { }, { "storage", "userScripts", "tabs" }, { }, { });
    check(g.permissions == V { "tabs" }, "a new userScripts permission starts off, as at installation");
    const std::string first = "https://one.example/", second = "https://two.example/";
    check(summit::ExtensionAccessBeyond({}, {}, {}, {}, first) == V { "Open " + first + " when Summit starts" }, "update adds a startup page");
    check(summit::ExtensionAccessBeyond({}, {}, {}, first, second) == V { "Open " + second + " when Summit starts" }, "update changes the startup page");
    check(summit::ExtensionAccessBeyond({}, {}, {}, first, first).empty(), "update keeps the startup page");
    check(summit::ExtensionAccessBeyond({}, {}, {}, first, {}).empty(), "update removes the startup page");
    check(summit::ExtensionStartupPermissions({ "tabs", "userScripts" }) == V { "tabs" }, "starting does not turn userScripts on");
    check(update({ }, all, { }, all, { { "<all_urls>", 0 } }).origins.empty(), "all sites carry over by themselves");
    check(update({ }, all, { }, web, { { "<all_urls>", 0 } }).origins == web, "all sites stay all sites when the pattern narrows");
    check(update({ }, all, { }, web, { }).origins.empty(), "a narrowed pattern stays withheld");
    check(update({ }, all, { }, { "https://*.a.com/x*", "https://b.com/*" }, { { "<all_urls>", 0 } }).origins == V { "https://*.a.com/x*", "https://b.com/*" },
        "all sites become the sites the new version asks for");
    check(update({ }, all, { }, web, { { "<all_urls>", later } }).origins.empty(), "a day grant is not made lasting");
    check(update({ }, web, { }, all, { { "*://*/*", 0 } }).origins == all, "approved <all_urls> over granted *://*/*");
    check(update({ }, web, { }, all, { { "https://a.com/*", 0 } }).origins.empty(), "approved <all_urls> does not give withheld sites");
    check(update({ }, { "https://a.com/*" }, { }, { "https://a.com/*", "https://b.com/*" }, { }).origins == V { "https://b.com/*" },
        "a new approved site is granted, the withheld one is not");
    check(update({ }, { "https://a.com/*" }, { }, { "https://a.com/*", "https://b.com/*" }, { { "https://a.com/*", later } }).origins == V { "https://b.com/*" },
        "a day grant stays as it is beside a new approved site");
    check(update({ }, { "https://*.a.com/*" }, { }, { "https://www.a.com/*" }, { }).origins.empty(), "a part of a withheld pattern is not new");
    check(update({ }, { "https://a.com/x/*" }, { }, { "https://a.com/y/*" }, { }).origins.empty(), "another path of a withheld site is not new");
    check(update({ }, { }, { }, all, { }).origins == all, "the first sites, approved, are granted");
    check(update({ }, { }, { }, { "file:///*" }, { }).origins.empty(), "no file access without the switch");
    check(update({ }, { }, { }, { "file:///*" }, { }, true).origins == V { "file:///*" }, "approved file access with the switch");
    check(update({ }, { "https://a.com/*" }, { }, { "https://a.com.evil.org/*", "https://nota.com/*" }, { { "https://*.a.com/*", 0 } }).origins.size() == 2,
        "look-alike hosts are other sites");
    check(summit::ExtensionGrantedSites(R"({"granted":[{"origin":"https://a.com/*","expires":5},{"origin":"<all_urls>"},3]})")
        == Sites { { "https://a.com/*", 5 }, { "<all_urls>", 0 } }, "the engine's answer is read");
    check(summit::ExtensionGrantedSites("").empty() && summit::ExtensionGrantedSites(R"({"granted":{}})").empty(), "no answer means no sites");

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
