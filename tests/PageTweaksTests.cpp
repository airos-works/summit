// Page Tweaks (#637, docs/page-tweaks.md): hosts, sanitising, the style
// sheet and script made from a tweak, the profile round trip, sync and the
// element hiding rules a site lists.
#include "core/PageTweaks.h"
#include "core/Profile.h"
#include "TestPosix.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <filesystem>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

// A switch, colours and letter case, and a file (#1362).
static void Looks()
{
    using namespace summit;
    PageTweak tweak;
    tweak.dark = true;
    tweak.textSize = 150;
    tweak.allowCopy = true;
    tweak.script = "x()";
    tweak.runScript = true;
    tweak.tint = "#FF8800";
    tweak.tintStrength = 8;
    tweak.contrast = 120;
    tweak.saturation = 0;
    tweak.letterCase = "upper";
    tweak = SanitizedTweak(tweak);
    const auto sheet = PageTweakStyleSheet(tweak);
    CHECK(sheet.find("filter: contrast(120%) saturate(0%) !important") != sheet.npos && sheet.find("background: #ff8800 !important; opacity: 0.08 ") != sheet.npos
        && sheet.find("text-transform: uppercase") != sheet.npos
        // Code keeps its letters, also what it would inherit.
        && sheet.find("[contenteditable]) { text-transform: none; }") != sheet.npos);
    PageTweak odd;
    odd.tint = "red;}";
    odd.contrast = 900;
    odd.letterCase = "x;}";
    CHECK(PageTweakStyleSheet(odd).empty() && SanitizedTweak(odd).Empty());

    // Off: nothing of it, and all kept.
    auto off = tweak;
    off.off = true;
    CHECK(PageTweakStyleSheet(off).empty() && PageTweakScript(off).empty() && off.TextSize() == 100 && tweak.TextSize() == 150 && !off.Empty());
    CHECK(TweakProgram(off, "a.test", false, false).empty() && !TweakProgram(tweak, "a.test", false, false).empty());
    PageTweak only;
    only.off = true;
    CHECK(only.Empty());

    // In the profile: also after an older version, which writes what it knows,
    // and without what that removed.
    Profile profile;
    PageTweak look;
    look.letterCase = "lower";
    profile.pageTweaks = { { "a.test", off }, { "b.test", look } };
    std::string error;
    auto file = nlohmann::json::parse(profile.Serialize());
    CHECK(Profile::FromJSON(file, error).pageTweaks == profile.pageTweaks && error.empty());
    CHECK(!file["pageTweaks"].contains("b.test") && !file["pageTweaks"]["a.test"].contains("tint"));
    file["pageTweaks"]["a.test"]["textSize"] = 80;
    auto read = Profile::FromJSON(file, error);
    CHECK(read.pageTweaks.at("a.test").textSize == 80 && read.pageTweaks.at("a.test").off && read.pageTweaks.at("a.test").tint == "#ff8800");
    file["pageTweaks"].erase("a.test");
    read = Profile::FromJSON(file, error);
    CHECK(!read.pageTweaks.contains("a.test") && read.pageTweaks.contains("b.test"));

    // The file.
    const auto text = WritePageTweakFile("a.test", off);
    const auto imported = ReadPageTweakFile("\xef\xbb\xbf" + text);
    CHECK(imported && imported->host == "a.test" && !imported->tweak.runScript && !imported->tweak.runInPrivate && !imported->tweak.off && imported->tweak.script == "x()");
    auto same = tweak;
    same.runScript = false;
    CHECK(imported && imported->tweak == same && text.find("runScript") == text.npos);
    auto forged = nlohmann::json::parse(text);
    forged["tweaks"]["runScript"] = forged["tweaks"]["runInPrivate"] = forged["runScript"] = true;
    forged["tweaks"]["css"] = "a { background: url(https://t.test/) }";
    const auto careful = ReadPageTweakFile(forged.dump());
    CHECK(careful && !careful->tweak.runScript && !careful->tweak.runInPrivate && careful->tweak.css.find("t.test") == std::string::npos);
    forged["host"] = "a.test/../b";
    CHECK(!ReadPageTweakFile(forged.dump()) && !ReadPageTweakFile("") && !ReadPageTweakFile("[]") && !ReadPageTweakFile("{\"summitPageTweaks\":1}")
        && !ReadPageTweakFile("{\"summitPageTweaks\":2,\"host\":\"a.test\",\"tweaks\":{\"dark\":true}}") && !ReadPageTweakFile(WritePageTweakFile("a.test", {}))
        && !ReadPageTweakFile(std::string(kMaximumPageTweakFile + 1, ' ')) && !ReadPageTweakFile(std::string(100000, '[')));
}

int main()
{
    using namespace summit;
    Looks();
    // Hosts.
    CHECK(PageTweakHost("https://WWW.Example.com:8443/a?b#c") == "www.example.com");
    CHECK(PageTweakHost("http://user:pw@news.example.org/") == "news.example.org");
    CHECK(PageTweakHost("https://example.com.") == "example.com.");
    CHECK(PageTweakHost("file:///tmp/a.html").empty() && PageTweakHost("summit:home").empty() && PageTweakHost("about:blank").empty());
    CHECK(PageTweakHost("https://[::1]/").empty() && PageTweakHost("https://exa mple.com/").empty());
    CHECK(PageTweakPatterns("example.com") == "*://example.com/*" && PageTweakPatterns("").empty());

    // Sanitising.
    CHECK(SanitizeTweakCSS("a { background: url(https://t.example/x.png) red }") == "a { background: none red }");
    CHECK(SanitizeTweakCSS("a { background: URL ( \"x)\" ) }") == "a { background: none }");
    CHECK(SanitizeTweakCSS("@import 'https://t.example/a.css';\nb { color: red }") == "\nb { color: red }");
    CHECK(SanitizeTweakCSS("a { b: \\75rl(x) }") == "a { b: 75rl(x) }");
    CHECK(SanitizeTweakCSS("a { b: -webkit-image-set(x 1x) ; c: image(x); d: cross-fade(a, b) }") == "a { b: -webkit-none ; c: none; d: none }");
    CHECK(SanitizeTweakCSS("p { color: red }") == "p { color: red }");
    CHECK(SanitizeTweakCSS(std::string(kMaximumTweakCSS + 100, 'a')).size() == kMaximumTweakCSS);
    CHECK(TweakFontFamily("  Noto Sans; } body { x ") == "Noto Sans  body  x" && TweakFontFamily(" ;{} ").empty());
    CHECK(TweakTextSize(120) == 120 && TweakTextSize(10) == 100 && TweakTextSize(400) == 100);

    // Style sheets and scripts.
    PageTweak none;
    CHECK(none.Empty() && PageTweakStyleSheet(none).empty() && PageTweakScript(none).empty());
    PageTweak dark;
    dark.dark = true;
    const auto darkSheet = PageTweakStyleSheet(dark);
    CHECK(darkSheet.find("apple-invert-lightness()") != std::string::npos && darkSheet.find("color-scheme") != std::string::npos);
    CHECK(PageTweakScript(dark).empty());
    // White only where the filter applies (a page dark by itself keeps its own background).
    CHECK(darkSheet.find(":root { background") == std::string::npos);
    CHECK(darkSheet.find("apple-invert-lightness() !important; background-color: white; color: black; }") != std::string::npos);
    // Keyword colours escape the filter: links get plain ones, in both media blocks.
    CHECK(darkSheet.find(":any-link { color: #0000ee; }") != std::string::npos);
    CHECK(darkSheet.rfind(":visited { color: #551a8b; }") != darkSheet.find(":visited { color: #551a8b; }"));
    // So do the colours of fields without their own: they get the dark look, in both blocks.
    CHECK(darkSheet.find(" button { color-scheme: dark; }") != std::string::npos
        && darkSheet.rfind(" button { color-scheme: dark; }") != darkSheet.find(" button { color-scheme: dark; }"));
    // The black beside a film does not turn white, in full screen above all.
    CHECK(darkSheet.find(" video, ") != std::string::npos && darkSheet.find(" ::backdrop { -apple-color-filter: none !important; }") != std::string::npos);
    // Dialogs have keyword colours as well.
    CHECK(darkSheet.find(" dialog, ") != std::string::npos && darkSheet.find(" [popover] { background-color: white; color: black; }") != std::string::npos);
    // A huge paste is cut first, not scanned whole (quadratic before).
    std::string huge;
    for (int i = 0; i < 200000; ++i) huge += "a.image{src:x} ";
    const auto cut = SanitizeTweakCSS(huge);
    CHECK(cut.size() <= kMaximumTweakCSS && cut.find("src(") == std::string::npos);
    PageTweak font;
    font.font = "Georgia";
    CHECK(PageTweakStyleSheet(font).find("font-family: \"Georgia\" !important") != std::string::npos);
    PageTweak copy;
    copy.allowCopy = true;
    CHECK(PageTweakStyleSheet(copy).find("user-select: auto !important") != std::string::npos);
    CHECK(PageTweakScript(copy).find("Event.prototype.preventDefault") != std::string::npos);
    CHECK(PageTweakScript(copy).find("stopImmediatePropagation") == std::string::npos);
    CHECK(PageTweakScript(copy).find("unstick") == std::string::npos);
    PageTweak sticky;
    sticky.hideSticky = true;
    CHECK(PageTweakScript(sticky).find("unstick") != std::string::npos && PageTweakStyleSheet(sticky).empty());
    // Only what must change the page's own Event runs in the page's world,
    // and no name of the browser's stays there (#789).
    const auto both = [] { PageTweak tweak; tweak.allowCopy = tweak.hideSticky = true; return PageTweakScripts(tweak); }();
    CHECK(PageTweakScripts(copy).own.empty() && PageTweakScripts(sticky).page.empty());
    CHECK(both.page == PageTweakScripts(copy).page && both.own == PageTweakScripts(sticky).own && !both.page.empty() && !both.own.empty());
    CHECK((both.page + both.own).find("ummit") == std::string::npos);
    PageTweak custom;
    custom.css = "h1 { color: url(x) }";
    CHECK(PageTweakStyleSheet(custom).find("url(") == std::string::npos);
    PageTweak size;
    size.textSize = 130;
    CHECK(!size.Empty() && PageTweakStyleSheet(size).empty() && PageTweakScript(size).empty());

    // JSON.
    PageTweak all { true, "Inter", 125, true, true, "p { margin: 0 }" };
    CHECK(PageTweakFromJson(PageTweakJson(all)) == all);
    CHECK(PageTweakJson(PageTweak { }).empty());
    const auto odd = PageTweakFromJson(nlohmann::json::parse(R"({"dark": 1, "textSize": 9999, "font": "A;B", "css": "a{b:url(x)}", "x": true})"));
    CHECK(odd && !odd->dark && odd->textSize == 100 && odd->font == "AB" && odd->css == "a{b:none}");
    CHECK(!PageTweakFromJson(nlohmann::json::array()));

    all.script = "document.title = 'hi'; // \"\\";
    CHECK(TweakProgram(all, "news.example.com", false, false).empty());
    all.runScript = true;
    CHECK(!TweakProgram(all, "news.example.com", false, false).empty());
    CHECK(TweakProgram(all, "news.example.com", true, false).empty());
    all.runInPrivate = true;
    CHECK(!TweakProgram(all, "news.example.com", true, false).empty());
    CHECK(TweakProgram(all, "news.example.com", true, true).empty());
    CHECK(TweakProgram(all, "bad/host", false, false).empty());
    auto portable = PageTweakJson(all);
    portable["runScript"] = portable["runInPrivate"] = true;
    const auto imported = PageTweakFromJson(portable);
    CHECK(imported && imported->script == all.script && !imported->runScript && !imported->runInPrivate);
    portable["script"] = std::string(kMaximumTweakScript + 1, 'x');
    CHECK(PageTweakFromJson(portable)->script.empty());
    CHECK(!ValidTweakScript(std::string("a\0b", 3)));

    // The profile keeps them, drops unusable hosts and forgets a site's.
    {
        const std::filesystem::path directory = MakeTestFolder("summit-tweaks-test");
        std::filesystem::create_directories(directory);
        const auto path = directory / "profile.json";
        Profile profile;
        profile.useWebsiteColors = true;
        profile.pageTweaks["news.example.com"] = all;
        profile.pageTweaks["other.org"] = dark;
        std::string error;
        CHECK(profile.Save(path, error, 1700000000));
        Profile loaded = Profile::Load(path, error);
        CHECK(error.empty());
        CHECK(loaded.useWebsiteColors && loaded.pageTweaks == profile.pageTweaks);
        CHECK(loaded.ForgetSite("example.com") && loaded.pageTweaks.size() == 1 && loaded.pageTweaks.count("other.org"));
        CHECK(nlohmann::json::parse(loaded.Serialize()).at("localPageScripts").empty());
        std::filesystem::remove_all(directory);
    }

    // Element hiding rules of My filters for a host.
    const std::string filters = "! comment\nexample.com##.ad\nnews.example.com##.banner\nother.org##.x\n"
                                "a.net,example.com##div[id=\"top\"]\n~example.com##.not\nexample.com#@#.exception\n||ads.example^\n";
    const auto rules = HiddenElementRules(filters, "news.example.com");
    CHECK(rules.size() == 3);
    CHECK(rules.size() == 3 && rules[0].line == 2 && rules[0].selector == ".ad" && rules[1].selector == ".banner"
        && rules[2].selector == "div[id=\"top\"]" && rules[2].line == 5);
    CHECK(HiddenElementRules(filters, "example.org").empty() && HiddenElementRules(filters, "").empty());
    CHECK(RemoveFilterLine("a\nb\nc", 2) == "a\nc" && RemoveFilterLine("a\nb\nc", 3) == "a\nb\n" && RemoveFilterLine("a", 1).empty());
    const auto countScript = HiddenElementCountScript({ ".ad", "div[id=\"top\"]</script>" });
    CHECK(countScript.find("\".ad\"") != std::string::npos && countScript.find("</script>") == std::string::npos);

    if (failures) std::fprintf(stderr, "%d failures\n", failures);
    else std::puts("page tweaks: all checks passed");
    return failures ? 1 : 0;
}
