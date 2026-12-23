// Dark Pages (#739): what is remembered of a site, which hosts are darkened,
// the per-site switch. The page script runs in the engine only.
#include "core/DarkPages.h"
#include "core/Profile.h"
#include <algorithm>
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::darkpages;
using Names = std::vector<std::string>;
static constexpr int64_t kDay = 24 * 60 * 60, kNow = 20000 * kDay + 5000;

int main()
{
    Settings settings;
    CHECK(!Active(settings, true, false));
    settings.enabled = true;
    CHECK(Active(settings, true, false) && !Active(settings, false, false) && !Active(settings, true, true));

    auto report = ParseMessage(R"({"url":"https://User@News.Example:8080/x?y","dark":false,"top":true})");
    CHECK(report && report->host == "news.example" && !report->dark && report->top);
    for (const char* bad : { "", "[]", "{}", R"({"url":"file:///etc","dark":true})", R"({"url":"https://a.example/"})", R"({"url":"https://a.example/","dark":1})",
            R"({"url":7,"dark":true})" })
        CHECK(!ParseMessage(bad));

    Verdicts verdicts;
    CHECK(!verdicts.Dark("a.example") && !verdicts.TakeUnsaved());
    // Light: to be darkened. Dark: nothing changes.
    CHECK(verdicts.Learn({ "a.example", false, true }, kNow) && verdicts.TakeUnsaved() && !verdicts.TakeUnsaved());
    CHECK(!verdicts.Learn({ "b.example", true, true }, kNow) && verdicts.Dark("b.example") == true);
    CHECK(Hosts(settings, verdicts) == Names { "a.example" } && Patterns(settings, verdicts) == Names { "*://a.example/*" });
    CHECK(!verdicts.Learn({ "a.example", false, true }, kNow) && verdicts.TakeUnsaved());   // b was new
    CHECK(!verdicts.Learn({ "a.example", false, true }, kNow + 60) && !verdicts.TakeUnsaved());
    CHECK(!verdicts.Learn({ "a.example", false, true }, kNow + kDay) && verdicts.TakeUnsaved());
    // One dark page of a light site is not a dark site; three in a row are.
    CHECK(!verdicts.Learn({ "a.example", true, true }, kNow) && !verdicts.Learn({ "a.example", true, true }, kNow) && !verdicts.Learn({ "a.example", false, true }, kNow));
    CHECK(!verdicts.Learn({ "a.example", true, true }, kNow) && !verdicts.Learn({ "a.example", true, true }, kNow) && verdicts.Learn({ "a.example", true, true }, kNow));
    CHECK(verdicts.Dark("a.example") == true && Hosts(settings, verdicts).empty());
    // A dark site that shows a light page: at once.
    CHECK(verdicts.Learn({ "a.example", false, true }, kNow) && verdicts.Dark("a.example") == false);
    // Frames count only until the site itself was seen.
    CHECK(verdicts.Learn({ "frame.example", false, false }, kNow) && verdicts.Learn({ "frame.example", true, true }, kNow)
        && !verdicts.Learn({ "frame.example", false, false }, kNow) && verdicts.Dark("frame.example") == true);

    auto loaded = Verdicts::From(verdicts.Json());
    CHECK(loaded == verdicts && loaded.Size() == 3);
    CHECK(Verdicts::From(nlohmann::json::parse(R"({"a.example":[1,true],"B.example":[1,true,true],"c d":[1,true,true],"ok.example":[1,false,true],"x.example":["1",true,true]})")).Size() == 1);
    // Bounded: the oldest go.
    Verdicts many;
    many.Learn({ "old.example", false, true }, kNow - 3 * kDay);
    many.Learn({ "ancient.example", false, true }, kNow - 200 * kDay);
    many.Learn({ "h.example", false, true }, kNow);
    CHECK(many.Size() == 2 && !many.Dark("ancient.example"));
    for (size_t i = 0; i < Verdicts::kMaximum + 20; ++i) many.Learn({ "h" + std::to_string(i) + ".example", false, true }, kNow);
    CHECK(many.Size() == Verdicts::kMaximum && !many.Dark("old.example") && many.Dark("h" + std::to_string(Verdicts::kMaximum + 19) + ".example") == false);
    CHECK(loaded.ForgetBetween(kNow - 60, kNow, [](const std::string& host) { return host == "b.example"; }) && loaded.Size() == 2);
    CHECK(loaded.Forget([](const std::string& host) { return host == "a.example"; }) && !loaded.ForgetBetween(kNow + kDay, kNow + 2 * kDay)
        && loaded.ForgetBetween(kNow, kNow) && !loaded.Size());

    // The switch for a site.
    std::map<std::string, summit::PageTweak> tweaks;
    CHECK(Darkens(settings, verdicts, tweaks, "a.example") && !Darkens(settings, verdicts, tweaks, "b.example") && !Darkens(settings, verdicts, tweaks, "new.example"));
    CHECK(SetSite(settings, verdicts, tweaks, "a.example", false) && settings.offSites.contains("a.example") && !Darkens(settings, verdicts, tweaks, "a.example"));
    CHECK(Hosts(settings, verdicts).empty() && !SetSite(settings, verdicts, tweaks, "a.example", false));
    CHECK(SetSite(settings, verdicts, tweaks, "a.example", true) && settings.offSites.empty() && tweaks.empty());
    CHECK(SetSite(settings, verdicts, tweaks, "b.example", true) && tweaks["b.example"].dark && Darkens(settings, verdicts, tweaks, "b.example"));
    tweaks["b.example"].textSize = 120;
    CHECK(SetSite(settings, verdicts, tweaks, "b.example", false) && !tweaks["b.example"].dark && tweaks["b.example"].textSize == 120 && settings.offSites.empty());
    CHECK(!SetSite(settings, verdicts, tweaks, "", true));

    CHECK(StyleSheet().starts_with("@media (prefers-color-scheme: dark) {") && StyleSheet().find("apple-invert-lightness") != std::string::npos);
    const auto sheet = StyleSheet();
    CHECK(std::count(sheet.begin(), sheet.end(), '{') == std::count(sheet.begin(), sheet.end(), '}'));
    // The marks of the script and the rules for them belong together, and hold in components (no selector from the root).
    const std::string script = kScript;
    CHECK(sheet.find("\n[data-page-colors=\"keep\"] { -apple-color-filter: none !important; }") != std::string::npos
        && sheet.find("\n[data-page-colors=\"turn\"] { -apple-color-filter: apple-invert-lightness() !important; }") != std::string::npos);
    // The page's own ground can keep its colour as well: the root's mark comes after the rule that turns the root, and is as strong.
    const auto turned = sheet.find(":root:not([data-page-colors=\"off\"]) { -apple-color-filter");
    CHECK(turned != std::string::npos && sheet.find("\n:root[data-page-colors=\"keep\"] { -apple-color-filter: none !important; }", turned) != std::string::npos
        && script.find("marks.set(root, 'keep')") != std::string::npos);
    CHECK(script.find("state ? 'keep' : 'turn'") != std::string::npos && script.find("name = 'data-page-colors'") != std::string::npos);
    // The script asks the style whether it is there.
    CHECK(sheet.find("--page-colors-turned: 1;") != std::string::npos && script.find("getPropertyValue('--page-colors-turned')") != std::string::npos);
    // Fields get their dark look, but not in a part that keeps its colours: that rule comes later.
    const auto fields = sheet.find(":root:not([data-page-colors=\"off\"]) input,");
    CHECK(fields != std::string::npos && sheet.find("[data-page-colors=\"keep\"] :is(input", fields) != std::string::npos);
    // A page of the browser's own (an address that did not load) says nothing about its site.
    CHECK(script.find("root.hasAttribute('data-summit-page')) return;") < script.find("handler.postMessage("));
    // Everything the script starts ends with it.
    for (const char* end : { "additions.disconnect()", "changes.disconnect()", "events.abort()", "clearTimeout(partsTimer)", "unmark();\n  root.removeAttribute(name)" })
        CHECK(script.find(end, script.find("stop() {")) != std::string::npos);

    // The profile: kept, forgotten with the history and the site.
    std::string error;
    auto profile = summit::Profile::FromJSON(nlohmann::json::parse(R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[]})"), error);
    CHECK(profile.darkPages == Settings() && !profile.darkPageSites.Size());
    auto fill = [&] {
        profile.darkPages = { true, { "off.a.example", "off.example" } };
        profile.darkPageSites.Clear();
        for (const char* host : { "a.example", "www.a.example", "b.example" }) profile.darkPageSites.Learn({ host, false, true }, kNow);
        profile = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    };
    fill();
    CHECK(profile.darkPages.enabled && profile.darkPages.offSites.size() == 2 && profile.darkPageSites.Size() == 3);
    CHECK(profile.ForgetSite("a.example") && profile.darkPageSites.Size() == 1 && profile.darkPages.offSites == std::set<std::string> { "off.example" });
    fill();
    profile.ForgetSiteHistory("a.example");
    CHECK(profile.darkPageSites.Size() == 1 && profile.darkPages.offSites.size() == 2);
    fill();
    std::vector<std::string> removed;
    CHECK(profile.ForgetVisitsBetween((kNow - 60) * 1000000, kNow * 1000000, removed) && !profile.darkPageSites.Size());
    fill();
    profile.ClearHistory();
    CHECK(!profile.darkPageSites.Size() && profile.darkPages.enabled);
    if (!failures) std::puts("dark pages: ok");
    return failures != 0;
}
