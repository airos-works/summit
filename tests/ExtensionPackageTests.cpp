#include "core/BlockingRules.h"
#include "core/ExtensionPackage.h"
#ifdef SUMMIT_STORE_VERIFIER
#include "core/SignedExtensionFolder.h"
#endif
#include "TestPosix.h"
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>

// ExtensionPackageTests FIXTURES [PACKAGE...]: FIXTURES is
// tests/fixtures/extensions/package-icons. Extra packages (real CRX, ZIP or
// XPI downloads) only need a readable manifest and icon.
int main(int argc, char** argv)
{
    using namespace summit;
    if (argc < 2) { std::cerr << "usage: " << argv[0] << " FIXTURES [PACKAGE...]\n"; return 2; }
    const std::filesystem::path fixtures = argv[1];
    unsigned checks = 0;
    auto check = [&](bool value, const std::string& label) {
        ++checks;
        if (!value) { std::cerr << "FAIL: " << label << '\n'; std::exit(1); }
    };
    auto file = [&](const std::string& name) {
        std::ifstream input(fixtures / "unpacked" / name, std::ios::binary);
        std::ostringstream contents;
        contents << input.rdbuf();
        return contents.str();
    };
    nlohmann::json theme = {
        { "baseURL", "moz-extension://fixture/" },
        { "theme", { { "images", { { "theme_frame", "icons/48.png" } } } } }
    };
    check(ExtensionThemeFramePath(theme) == "icons/48.png", "relative frame image");
    auto& frame = theme["theme"]["images"]["theme_frame"];
    frame = "moz-extension://fixture/images/header%20+%20tabs.png?rev=2";
    check(ExtensionThemeFramePath(theme) == "images/header + tabs.png", "extension URL frame image");
    frame = "https://example.org/image.png";
    check(ExtensionThemeFramePath(theme).empty(), "external frame image ignored");
    frame = nullptr;
    check(ExtensionThemeFramePath(theme).empty(), "missing frame image");
    for (const char* package : { "unpacked", "package.zip", "package.crx", "stored.xpi" }) {
#ifdef _WIN32
        if (std::string(package) == "unpacked") continue; // Archives only, on Windows.
#endif
        const auto path = fixtures / package;
        const std::string label = package;
        check(ReadExtensionPackageFile(path, "manifest.json") == file("manifest.json"), label + " manifest");
        check(ReadExtensionPackageFile(path, "/icons/48.png") == file("icons/48.png"), label + " leading slash");
        check(!ReadExtensionPackageFile(path, "icons/../manifest.json"), label + " no parent paths");
        check(!ReadExtensionPackageFile(path, "icons/missing.png"), label + " missing file");
        check(!ReadExtensionPackageFile(path, "icons/128.png", 100), label + " size limit");
        // Exact sizes, the next larger one, the largest for a larger screen;
        // SVG icons are skipped.
        check(ExtensionIconData(path, 16) == file("icons/16.png"), label + " 16");
        check(ExtensionIconData(path, 32) == file("icons/48.png"), label + " 32");
        check(ExtensionIconData(path, 64) == file("icons/128.png"), label + " 64");
        check(ExtensionIconData(path, 256) == file("icons/128.png"), label + " 256");
    }
    // Dynamic Huffman blocks and long matches.
    for (const char* package : { "package.zip", "package.crx" })
        check(ReadExtensionPackageFile(fixtures / package, "background.js") == file("background.js"),
            std::string(package) + " deflated text");
#ifndef _WIN32
    check(ReadExtensionPackageFile(fixtures / "unpacked", "background.js") == file("background.js"), "unpacked text");
#endif
    // A corrupted member fails its CRC instead of returning damaged bytes.
    {
        std::ifstream input(fixtures / "stored.xpi", std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const auto png = bytes.find("\x89PNG");
        check(png != std::string::npos, "stored icon found");
        bytes[png + 20] ^= 0x55;
        const auto damaged = std::filesystem::temp_directory_path() / "summit-damaged-package.xpi";
        std::ofstream(damaged, std::ios::binary) << bytes;
        check(!ReadExtensionPackageFile(damaged, "icons/16.png"), "damaged member rejected");
        std::filesystem::remove(damaged);
    }
#ifdef _WIN32
    // The rest is about folders and Safari's apps, which Summit reads elsewhere only.
    std::cout << checks << " extension package checks passed\n";
    return 0;
#endif
    check(ExtensionIconData(fixtures / "action-only", 16) == [&] {
        std::ifstream input(fixtures / "action-only/images/32.png", std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    }(), "action icon by size, skipping a missing one");
    check(ExtensionIconData(fixtures / "missing-package", 32).empty(), "no package");
    for (int i = 2; i < argc; ++i) {
        const auto icon = ExtensionIconData(argv[i], 32);
        check(icon.size() > 8 && icon.compare(0, 4, "\x89PNG") == 0, std::string("icon of ") + argv[i]);
    }
    // A Safari web extension's app: the web extension in its .appex's
    // Resources; an app extension without one (a share extension, first in
    // name order) is passed over; anything else is not a Safari extension.
    {
        namespace fs = std::filesystem;
        const auto root = fs::temp_directory_path() / ("summit-safari-" + std::to_string(::getpid()));
        fs::remove_all(root);
        const auto app = root / "Example.app";
        const auto web = app / "Contents/PlugIns/Example Extension.appex/Contents/Resources";
        fs::create_directories(web / "images");
        std::ofstream(web / "images/header.txt") << "header";
        fs::create_directory_symlink("images", web / "artwork");
        check(ReadExtensionPackageFile(web, "artwork/header.txt") == "header", "internal package directory link");
        fs::create_directories(app / "Contents/PlugIns/A Share.appex/Contents/Resources");
        std::ofstream(web / "manifest.json") << "{\"manifest_version\": 3, \"name\": \"Example\", \"version\": \"1.0\"}";
        check(SafariWebExtensionResources(app) == web, "Safari app");
        check(SafariWebExtensionResources(app / "Contents/PlugIns/Example Extension.appex") == web, "Safari appex");
        check(!SafariWebExtensionResources(app / "Contents/PlugIns/A Share.appex"), "app extension without a web extension");
        check(!SafariWebExtensionResources(fixtures / "unpacked"), "unpacked extension");
        check(!SafariWebExtensionResources(fixtures / "package.zip"), "archive");
        check(ReadExtensionPackageFile(*SafariWebExtensionResources(app), "manifest.json").has_value(), "Safari manifest readable");
        fs::remove_all(root);
    }
    // The same in archives (a zipped app in a folder, with macOS's resource
    // forks; an iOS .ipa; a zipped .appex), extracted; extension archives are
    // not Safari apps; unsafe paths and links are refused.
    {
        namespace fs = std::filesystem;
        const auto root = fs::temp_directory_path() / ("summit-safari-archive-" + std::to_string(::getpid()));
        fs::remove_all(root);
        fs::create_directories(root);
        check(SafariWebExtensionArchiveFolder(fixtures / "safari-app.zip")
                == "Example/Example.app/Contents/PlugIns/Example Extension.appex/Contents/Resources/", "zipped Safari app");
        check(SafariWebExtensionArchiveFolder(fixtures / "safari.ipa") == "Payload/Example.app/PlugIns/Example Extension.appex/",
            "iOS app");
        check(SafariWebExtensionArchiveFolder(fixtures / "safari-appex.zip") == "Example Extension.appex/Contents/Resources/",
            "zipped appex");
        for (const char* package : { "package.zip", "package.crx", "stored.xpi" })
            check(!SafariWebExtensionArchiveFolder(fixtures / package), std::string(package) + " is not a Safari app");
        check(!SafariWebExtensionArchiveFolder(fixtures / "unpacked"), "directory is not an archive");
        const auto folder = root / "review";
        auto refusedBase = [&](uint64_t offset) {
            try {
                ExtractArchiveFolder(fixtures / "package.zip", "", folder, 1 << 20, offset);
            } catch (const std::runtime_error&) { return true; }
            return false;
        };
        check(refusedBase(8) && !fs::exists(folder), "reject an unexpected ZIP offset before writing files");
        check(!refusedBase(0) && fs::exists(folder / "manifest.json"), "unpack a complete ZIP");
        check(refusedBase(0), "never overwrite a previous review folder");
#ifdef SUMMIT_STORE_VERIFIER
        InstalledExtension previous;
        previous.identifier = "a@example.org";
        previous.version = "2.10";
        previous.source = "firefox";
        previous.enabled = false;
        auto accepts = [&](std::string id, std::string source, std::string version) {
            InstalledExtension next;
            next.identifier = id;
            next.source = source;
            next.version = version;
            next.enabled = true;
            try { PrepareStoreReplacement(next, previous); }
            catch (const std::runtime_error&) { return false; }
            check(!next.enabled, "updating a disabled extension leaves it disabled");
            return true;
        };
        check(accepts(previous.identifier, "firefox", "2.11"), "accept a newer release");
        check(!accepts(previous.identifier, "firefox", "2.9") && !accepts(previous.identifier, "firefox", "2.10.0"),
            "no downgrade or reinstall");
        check(!accepts(previous.identifier, "chrome", "3") && !accepts("b@example.org", "firefox", "3"),
            "an update cannot switch extension or store");
        const auto catalog = root / "catalog";
        FirefoxStoreFile metadata { "", previous.identifier, "sha256:" + std::string(64, '0'), fs::file_size(fixtures / "stored.xpi") };
        bool badDigest = false;
        try { StageSignedExtension(catalog, fixtures / "stored.xpi", "firefox", previous.identifier, nullptr, &metadata); }
        catch (const std::runtime_error& error) { badDigest = std::string(error.what()).find("hash") != std::string::npos; }
        check(badDigest && fs::is_empty(catalog / "packages"), "check Mozilla hash before unpacking");

        for (const char* package : { "package.zip", "package.crx", "stored.xpi", "safari.ipa" }) {
            bool rejected = false;
            try { StageSignedExtension(catalog, fixtures / package, "", ""); }
            catch (const std::runtime_error&) { rejected = true; }
            check(rejected && !fs::exists(catalog / "catalog.json") && fs::is_empty(catalog / "packages"),
                std::string(package) + " must have a valid store signature before review");
        }
#endif
        for (const char* package : { "safari-app.zip", "safari.ipa" }) {
            const auto out = root / package;
            ExtractArchiveFolder(fixtures / package, *SafariWebExtensionArchiveFolder(fixtures / package), out, 1 << 20);
            check(ReadExtensionPackageFile(out, "manifest.json") == file("manifest.json"), std::string(package) + " manifest");
            check(ReadExtensionPackageFile(out, "background.js") == file("background.js"), std::string(package) + " deflated script");
            check(ExtensionIconData(out, 48) == file("icons/48.png"), std::string(package) + " icon");
            // (An iOS .appex is flat: its Info.plist sits beside the extension.)
            check(!fs::exists(out / "Contents") && !fs::exists(out / "MacOS") && !fs::exists(out / "._manifest.json"),
                std::string(package) + " only the extension");
        }
        auto refused = [&](const char* package, uint64_t limit) {
            try {
                ExtractArchiveFolder(fixtures / package, *SafariWebExtensionArchiveFolder(fixtures / package), root / package, limit);
            } catch (const std::runtime_error&) {
                return true;
            }
            return false;
        };
        check(refused("safari-unsafe.zip", 1 << 20) && !fs::exists(root / "escape.txt") && !fs::exists(fixtures / "escape.txt"),
            "parent paths refused");
        check(refused("safari-link.zip", 1 << 20) && !fs::exists(root / "safari-link.zip/link"), "links refused");
        check(refused("safari-appex.zip", 100), "size limit");
        fs::remove_all(root);
    }
    // Manifest keys the browser hands over to an extension (#379).
    {
        for (auto name : { "navbar", "menupanel", "tabstrip", "personaltoolbar" }) {
            check(ExtensionDefaultActionArea({{"manifest_version", 2}, {"browser_action", {{"default_area", name}}}}) == name, "MV2 action area");
            check(ExtensionDefaultActionArea({{"manifest_version", 3}, {"action", {{"default_area", name}}}}) == name, "MV3 action area");
        }
        check(ExtensionDefaultActionArea({{"manifest_version", 3}, {"action", {{"default_area", 7}}}}) == "navbar", "invalid area uses navigation");
        check(ExtensionDefaultActionArea({{"manifest_version", 2}, {"page_action", {{"default_area", "menupanel"}}}}).empty(), "page action uses its own placement");
        const auto startup = [](nlohmann::json pages) {
            return ExtensionStartupURL({{"chrome_settings_overrides", {{"startup_pages", std::move(pages)}}}});
        };
        check(startup({"https://start.example/first", "https://start.example/second"}) == "https://start.example/first", "first startup page");
        check(startup({"file:///local", "http://start.example/next"}) == "http://start.example/next", "first eligible startup page");
        check(startup({"about:blank", "chrome-extension://other/page", "https://", 1}).empty(), "startup pages require a web address");
        check(startup("https://start.example/").empty(), "startup pages must be an array");
        const auto provider = ParseExtensionOverrides(R"({"chrome_settings_overrides":{"search_provider":{
            "name":"Orchard", "keyword":"tree", "search_url":"https://orchard.example/search#list",
            "search_url_get_params":"page=1&term={searchTerms}", "is_default":true}}})", "moz-extension://1234/", "orchard").searchProvider;
        check(provider && provider->requestsDefault && provider->id == "extension:orchard" && provider->keyword == "tree"
            && provider->URL("red oak") == "https://orchard.example/search?page=1&term=red%20oak#list", "manifest search provider");
        check(!ParseExtensionOverrides(R"({"chrome_settings_overrides":{"search_provider":{"name":"bad","search_url":"https://{searchTerms}.example/"}}})",
            "moz-extension://1234/", "bad").searchProvider, "search terms belong outside the URL authority");
        const auto overrides = ParseExtensionOverrides(R"({
            "chrome_url_overrides": {"bookmarks": "/b.html", "history": "h.html"},
            "chrome_settings_overrides": {"homepage": "https://home.example/"},
            "protocol_handlers": [
                {"protocol": "magnet", "name": "Torrents", "uriTemplate": "/open.html?u=%s"},
                {"protocol": "web+demo", "name": "Demo", "uriTemplate": "https://demo.example/?q=%s"},
                {"protocol": "http", "name": "Bad", "uriTemplate": "/x?%s"},
                {"protocol": "mailto", "name": "No template", "uriTemplate": "/x"}
            ]})", "moz-extension://1234/");
        check(overrides.bookmarks == "moz-extension://1234/b.html" && overrides.history == "moz-extension://1234/h.html", "url overrides");
        check(overrides.homepage == "https://home.example/", "homepage");
        check(overrides.protocolHandlers.size() == 2 && overrides.protocolHandlers[0].scheme == "magnet"
            && overrides.protocolHandlers[0].url == "moz-extension://1234/open.html?u=%s"
            && overrides.protocolHandlers[1].url == "https://demo.example/?q=%s", "protocol handlers");
        check(ParseExtensionOverrides(R"json({"chrome_settings_overrides": {"homepage": "javascript:alert(1)"}})json", "moz-extension://1234/").homepage.empty(),
            "a non-web homepage is refused");
    }
    {
        check(MayHaveBlockingRules({ "tabs", "declarativeNetRequest" }) && MayHaveBlockingRules({ "declarativeNetRequestWithHostAccess" }), "may have blocking rules");
        check(!MayHaveBlockingRules({ }) && !MayHaveBlockingRules({ "tabs", "declarativeNetRequestFeedback", "webRequest" }), "has none");
        check(PagesWaitForRules({ 0, { }, false, { } }) && PagesWaitForRules({ 29999, { }, false, { } }), "pages wait while the extension loads");
        check(!PagesWaitForRules({ 30000, { }, false, { } }), "an extension that never loads keeps no page back for good");
        check(PagesWaitForRules({ 25000, 3999, false, { } }) && !PagesWaitForRules({ 25000, 4000, false, { } }), "the time for the rules counts from the end of loading");
        check(PagesWaitForRules({ 15000, 9999, false, false }) && !PagesWaitForRules({ 15000, 10000, false, false }), "a kept list has longer");
        check(!PagesWaitForRules({ 30000, 1, false, false }), "the limit from the start holds for a kept list too");
        check(!PagesWaitForRules({ 100, 0, false, true }) && !PagesWaitForRules({ 100, { }, false, true }), "no page waits for a list being compiled");
        check(PagesWaitForRules({ 15000, { }, false, false }), "one that loads is not known to have a kept list");
        check(!PagesWaitForRules({ 100, 0, true, { } }) && !PagesWaitForRules({ 100, { }, true, false }), "nor for rules that work");
        RulesClock clock(1000);
        check(clock.Look(1005) == 5 && clock.Look(1505) == 505, "time in which the application looks counts in full");
        check(clock.Look(9000) == 1005 && clock.Look(9100) == 1105, "time in which it was blocked does not");
        RulesClock often(1000, 50);
        check(often.Look(1005) == 5 && often.Look(1700) == 55 && often.Look(1710) == 65, "one that looks more often counts less of a block");
        check(BlockingSoonText({ }).empty(), "nothing to say");
        check(BlockingSoonText({ "Block" }) == "Blocking by Block starts in a moment.", "one extension's rules");
        check(BlockingSoonText({ "Block", "Other" }) == "Blocking by 2 extensions starts in a moment.", "several extensions' rules");
        check(BlockingSoonText({ "" }) == "Blocking by an extension starts in a moment.", "one without a name");
        check(BlockingSoonText({ }, BlockingDelay::Preparing).empty(), "nothing is being prepared");
        check(BlockingSoonText({ "Block" }, BlockingDelay::Preparing) == "Block is preparing its rules. Until then, pages load without its blocking.", "one extension's rules are being prepared");
        check(BlockingSoonText({ "Block", "Other" }, BlockingDelay::Preparing) == "2 extensions are preparing their rules. Until then, pages load without their blocking.", "several extensions' rules are being prepared");
        check(BlockingSoonText({ "" }, BlockingDelay::Preparing) == "An extension is preparing its rules. Until then, pages load without its blocking.", "one without a name is preparing");
        check(BlockingSoonText({ }, BlockingDelay::NotStarted).empty(), "nothing has yet to start");
        check(BlockingSoonText({ "Block" }, BlockingDelay::NotStarted) == "Block hasn't started yet. Until then, pages load without its blocking.", "one extension has not started");
        check(BlockingSoonText({ "Block", "Other" }, BlockingDelay::NotStarted) == "2 extensions haven't started yet. Until then, pages load without their blocking.", "several extensions have not started");
        check(BlockingSoonText({ "" }, BlockingDelay::NotStarted) == "An extension hasn't started yet. Until then, pages load without its blocking.", "one without a name has not started");
        auto delay = [](int64_t sinceStart, std::optional<int64_t> sinceLoaded, std::optional<bool> compiling = { }) {
            return BlockingDelayOf({ sinceStart, sinceLoaded, false, compiling });
        };
        check(delay(29999, { }) == BlockingDelay::Soon && delay(30000, { }) == BlockingDelay::NotStarted, "it has not started when the pages' wait is over");
        check(delay(30000, { }, false) == BlockingDelay::NotStarted && delay(30000, { }, true) == BlockingDelay::Preparing, "one whose rules are being compiled prepares them");
        check(delay(40000, 0) == BlockingDelay::Soon && delay(40000, 9999) == BlockingDelay::Soon, "one that started late blocks soon");
        check(delay(40000, 10000) == BlockingDelay::Preparing && delay(1000, 0, true) == BlockingDelay::Preparing, "rules that take long are being prepared");
        check(BlockingChangeText({ }).empty(), "no change to say");
        check(BlockingChangeText({ "Block" }) == "A change in Block's blocking takes effect in a moment.", "one extension's change");
        check(BlockingChangeText({ "Block", "Other" }) == "A change in 2 extensions' blocking takes effect in a moment.", "several extensions' changes");
        check(BlockingChangeText({ "" }) == "A change in an extension's blocking takes effect in a moment.", "a change in one without a name");
        // Rules that are not in force, and will not be (#1276).
        check(ParseRulesFault("") == RulesFault::None && ParseRulesFault("too-large") == RulesFault::TooLarge && ParseRulesFault("too-many") == RulesFault::TooMany
            && ParseRulesFault("invalid") == RulesFault::Invalid && ParseRulesFault("storage") == RulesFault::Storage && ParseRulesFault("news") == RulesFault::Other, "the engine's words");
        check(RefusedForGood(RulesFault::TooLarge) && RefusedForGood(RulesFault::TooMany) && RefusedForGood(RulesFault::Invalid)
            && !RefusedForGood(RulesFault::Storage) && !RefusedForGood(RulesFault::Other) && !RefusedForGood(RulesFault::None), "a full disk is not for good");
        check(ShowPreparingRules(true, false, false) && ShowPreparingRules(false, true, false)
            && !ShowPreparingRules(false, false, false) && !ShowPreparingRules(false, true, true), "popup reports preparation and subsequent updates only");
        check(ParseRulesFault("dynamic") == RulesFault::Dynamic
            && BlockingFaultText({ { "Block", RulesFault::Dynamic, true } }).find("Some rules are active") != std::string::npos,
            "a failed dynamic read is distinct from losing all blocking");
        check(BlockingFaultText({ }).empty() && BlockingFaultReason({ "Block" }).empty(), "no fault to say");
        check(BlockingFaultText({ { "Block", RulesFault::TooMany } })
            == "Blocking by Block does not work: it has more rules than Summit can use. Turn off some of its lists.", "too many rules");
        check(BlockingFaultText({ { "Block", RulesFault::TooLarge, true } })
            == "Blocking by Block uses its earlier rules only: it has more rules than Summit can use. Turn off some of its lists.", "too many, and earlier ones work");
        check(BlockingFaultReason({ "Block", RulesFault::Storage })
            == "Its blocking does not work: its rules could not be saved. Check that the disk has room, then start Summit again.", "a full disk");
        for (auto fault : { RulesFault::TooLarge, RulesFault::TooMany, RulesFault::Invalid, RulesFault::Storage, RulesFault::Other }) {
            check(BlockingFaultReason({ "Block", fault, true }).find("does not work") == std::string::npos, "earlier rules: not that nothing is blocked");
            check(BlockingFaultReason({ "Block", fault }).find("does not work") != std::string::npos, "none: said");
            // Only what another start can cure is to be tried that way.
            check((BlockingFaultReason({ "Block", fault }).find("start Summit again") != std::string::npos
                || BlockingFaultReason({ "Block", fault }).find("Start Summit again") != std::string::npos) != RefusedForGood(fault), "what helps");
        }
        check(BlockingFaultText({ { "Block", RulesFault::TooMany }, { "Other", RulesFault::Storage } })
            == "Blocking by 2 extensions does not work as it should. Extensions says why.", "two extensions");
        check(BlockingFaultText({ { "", RulesFault::Invalid } }) == "Blocking by an extension does not work: Summit does not understand its rules.", "a fault of one without a name");
    }
    std::cout << checks << " extension package checks passed\n";
}
