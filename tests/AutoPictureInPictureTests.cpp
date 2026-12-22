// Automatic Picture in Picture (#719): which video moves, when, and what the
// person did by hand. The page script runs in the engine only.
#include "core/AutoPictureInPicture.h"
#include "core/Profile.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::autopip;

static std::string Playing(const char* frame, const char* token, int width = 640, const char* more = R"("sound":true,"seconds":300)")
{
    return std::string(R"({"frame":")") + frame + R"(","token":")" + token + R"(","playing":true,"width":)" + std::to_string(width)
        + R"(,"height":)" + std::to_string(width * 9 / 16) + "," + more + "}";
}

int main()
{
    const TabState watching { "https://www.video.example/watch", true, false, false, false };
    Video video { "123", true, true, false, false, false, 300, 640, 360 };
    CHECK(Qualifies(video, watching));
    auto with = [&](auto change) { Video other = video; change(other); return Qualifies(other, watching); };
    CHECK(!with([](Video& v) { v.playing = false; }) && !with([](Video& v) { v.sound = false; }) && !with([](Video& v) { v.token.clear(); }));
    CHECK(!with([](Video& v) { v.seconds = 14; }) && with([](Video& v) { v.seconds = 0; v.live = true; }) && !with([](Video& v) { v.seconds = 0; }));
    CHECK(!with([](Video& v) { v.width = 199; }) && !with([](Video& v) { v.height = 109; }));
    auto when = [&](Video what, auto change) { TabState other = watching; change(other); return Qualifies(what, other); };
    CHECK(!when(video, [](TabState& t) { t.audible = false; }) && !when(video, [](TabState& t) { t.muted = true; }) && !when(video, [](TabState& t) { t.fullscreen = true; }));
    // A call: silent while nobody speaks, with the microphone on.
    Video call { "124", true, false, true, false, false, 0, 640, 360 };
    CHECK(when(call, [](TabState& t) { t.audible = false; t.capturing = true; }) && !when(call, [](TabState& t) { t.audible = false; }));
    call.own = true;
    CHECK(!when(call, [](TabState& t) { t.capturing = true; }));

    Settings settings;
    Controller controller;
    controller.PageMessage(1, Playing("7", "1001"));
    CHECK(!controller.TabLeft(1, watching, settings));      // off by default
    settings.enabled = true;
    CHECK(AllowedOn(settings, watching.url) && SetAllowedOn(settings, watching.url, false) && !AllowedOn(settings, "https://video.example/")
        && AllowedOn(settings, "https://other.example/") && !SetAllowedOn(settings, "about:blank", false));
    CHECK(!controller.TabLeft(1, watching, settings));
    CHECK(SetAllowedOn(settings, "https://video.example/x", true) && settings.offSites.empty());
    CHECK(controller.TabLeft(1, watching, settings) == "1001" && controller.Automatic() && controller.Tab() == 1);
    CHECK(!controller.TabLeft(1, watching, settings) && !controller.TabShown(2));
    CHECK(controller.TabShown(1) && !controller.Tab() && !controller.TabShown(1));

    // The largest of several frames; what stopped or went is out.
    controller.PageMessage(1, Playing("8", "1002", 900));
    CHECK(controller.TabLeft(1, watching, settings) == "1002" && controller.TabShown(1));
    controller.PageMessage(1, R"({"frame":"8"})");
    CHECK(controller.TabLeft(1, watching, settings) == "1001");
    // Another left tab's video takes the window; the first one is over.
    controller.PageMessage(2, Playing("9", "2001"));
    CHECK(controller.TabLeft(2, watching, settings) == "2001" && !controller.TabShown(1) && controller.TabShown(2));

    // By hand: it stays on return, and no other tab's video replaces it.
    controller.OpenedByHand(1);
    CHECK(!controller.TabLeft(1, watching, settings) && !controller.TabShown(1) && !controller.TabLeft(2, watching, settings) && controller.Tab() == 1);
    controller.Closed(true);
    CHECK(controller.TabLeft(1, watching, settings) == "1001");
    // An automatic one closed by the person does not come again for this page.
    controller.Closed(true);
    CHECK(!controller.TabLeft(1, watching, settings));
    controller.PageMessage(1, Playing("7", "1001"));
    CHECK(!controller.TabLeft(1, watching, settings));
    controller.PageGone(1);
    CHECK(!controller.TabLeft(1, watching, settings));
    controller.PageMessage(1, Playing("7", "1003"));
    CHECK(controller.TabLeft(1, watching, settings) == "1003");
    // Ended by itself.
    controller.Closed(false);
    CHECK(controller.TabLeft(1, watching, settings) == "1003" && controller.TabShown(1));

    for (const char* bad : { "", "[]", "{}", R"({"token":"1"})", R"({"frame":"1","token":"1'];x"})", R"({"frame":"1","token":"123456789012345678901"})" })
        controller.PageMessage(5, bad);
    CHECK(!controller.TabLeft(5, watching, settings));

    std::string error;
    auto profile = summit::Profile::FromJSON(nlohmann::json::parse(R"({"version":1,"tabs":[],"selected":0,"bookmarks":[],"history":[]})"), error);
    CHECK(profile.autoPictureInPicture == Settings());
    profile.autoPictureInPicture = { true, { "video.example", "keep.example" } };
    profile = summit::Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error);
    CHECK(profile.autoPictureInPicture.enabled && profile.autoPictureInPicture.offSites.size() == 2);
    CHECK(profile.ForgetSite("video.example") && profile.autoPictureInPicture.offSites == std::set<std::string> { "keep.example" });
    CHECK(FromJson(nlohmann::json::parse(R"({"enabled":"yes","offSites":[1,"","a.example"]})")) == (Settings { false, { "a.example" } }));
    if (!failures) std::puts("automatic picture in picture: ok");
    return failures != 0;
}
