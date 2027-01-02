// The links of spaces, folders and groups (#1363), the pins of "Open all", and
// Reader's look (#1366).
#include "core/BookmarkIO.h"
#include "core/PlaceLinks.h"
#include "core/Profile.h"
#include "core/ReaderLook.h"
#include "core/SpaceLock.h"
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <nlohmann/json.hpp>

using namespace summit;

static unsigned checks = 0;
static void Check(bool value, const std::string& label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

static void Links()
{
    Profile profile;
    std::string home;
    const auto work = AddSpace(profile.spaces, "Work <1>", "", "", &home);
    const auto bank = AddSpace(profile.spaces, "Bank", "", "");
    const auto spaces = OrderedSpaces(profile.spaces, {});
    const auto add = [&](Pin pin) { return AddPin(profile.pins, spaces, std::move(pin)); };
    add({ .url = "https://star.test/", .title = "Star", .space = kFavorites });
    const auto folder = add({ .folder = true, .title = "To [read]", .space = work });
    add({ .url = "https://a.test/x(1)", .title = "A *new* page", .space = work, .parent = folder });
    const auto inner = add({ .folder = true, .title = "Inner", .space = work, .parent = folder });
    add({ .url = "https://me:word@b.test/", .title = "B", .space = work, .parent = inner });
    add({ .url = "https://c.test/", .title = "C", .space = work });
    add({ .url = "https://bank.test/", .title = "Account", .space = bank });

    const auto text = LinksMarkdown(PinLinks(profile, work));
    Check(text == "- To \\[read\\]\n  - [A \\*new\\* page](https://a.test/x%281%29)\n  - Inner\n    - [B](https://b.test/)\n- [C](https://c.test/)\n", text);
    Check(LinksMarkdown(PinLinks(profile, work, inner)) == "- [B](https://b.test/)\n", "a folder");
    Check(LinksMarkdown(PinLinks(profile, kFavorites)) == "- [Star](https://star.test/)\n" && LinksMarkdown(PinLinks(profile, home)).empty(), "favorites, and none");
    const auto group = TabLinks({ { "https://one.test/", "One\nline" }, { "summit:home", "Home" }, { "https://two.test/", "" } }, "Group");
    Check(LinksMarkdown(group) == "- Group\n  - [One line](https://one.test/)\n  - [https://two.test/](https://two.test/)\n", LinksMarkdown(group));
    Check(TabLinks({ { "about:blank", "" } }, "Group").empty(), "no empty group");

    Check(PinsIn(profile, folder).size() == 2 && PinsIn(profile, folder)[1].pin.title == "B" && PinsIn(profile, "").empty() && PinsIn(profile, "gone").empty(), "open all");

    // The file, read by the import.
    std::map<std::string, std::vector<PageRecord>> tabs { { work, { { "https://open.test/", "Open <tab>" } } }, { bank, { { "https://bank.test/open", "Open" } } } };
    bool locked = true;
    auto file = SpacesFile(profile, tabs, &locked);
    BookmarkNode read;
    std::string error;
    Check(ParseNetscapeBookmarks(file, read, error) && !locked, "a file of bookmarks");
    std::string names;
    const auto walk = [&](const auto& self, const BookmarkNode& node) -> void {
        for (const auto& child : node.children) {
            names += child.title + (child.folder ? "(" : ",");
            if (child.folder) { self(self, child); names += ")"; }
        }
    };
    walk(walk, read);
    Check(names.find("Favorites(Star,)") != names.npos && names.find("Work <1>(To [read](A *new* page,Inner(B,))C,Open <tab>,)") != names.npos && names.find("Bank(Account,Open,)") != names.npos, names);
    Check(file.find("word") == file.npos, "no passwords");

    Check(spacelock::AddLock(profile, bank), "locked");
    file = SpacesFile(profile, tabs, &locked);
    Check(locked && file.find("bank.test") == file.npos && file.find("Bank") == file.npos && file.find("open.test") != file.npos, "a locked space isn't exported");
    Check(PinLinks(profile, bank).empty(), "nor copied");
    spacelock::Unlock(profile, bank, 1);
    Check(!PinLinks(profile, bank).empty() && SpacesFile(profile, tabs).find("bank.test/open") != file.npos, "unlocked");
}

static double Luminance(const std::string& css, const std::string& before)
{
    const auto at = css.find(before);
    Check(at != css.npos, before);
    const auto color = std::stoul(css.substr(at + before.size() + 1, 6), nullptr, 16);
    double sum = 0;
    const std::array weights { 0.0722, 0.7152, 0.2126 };
    for (int i = 0; i < 3; ++i) {
        const double part = double(color >> 8 * i & 255) / 255;
        sum += weights[i] * (part <= 0.04045 ? part / 12.92 : std::pow((part + 0.055) / 1.055, 2.4));
    }
    return sum;
}

static void Reader()
{
    Check(ReaderLookCSS({}).empty() && WithReaderLook("<head></head>", {}) == "<head></head>", "the default look adds nothing");
    for (const auto& theme : kReaderThemes) {
        if (std::string(theme.id) == "auto") continue;
        const auto css = ReaderLookCSS({ .theme = theme.id });
        const auto back = Luminance(css, "body{background:");
        for (const char* what : { ";color:", "}a{color:", "figcaption{color:" }) {
            const auto front = Luminance(css, what);
            Check((std::max(front, back) + 0.05) / (std::min(front, back) + 0.05) >= 4.5, std::string(theme.id) + " " + what);
        }
        const auto code = Luminance(css, "pre{background:"), text = Luminance(css, ";color:");
        Check((std::max(code, text) + 0.05) / (std::min(code, text) + 0.05) >= 4.5, std::string(theme.id) + " code");
    }
    const ReaderLook look { "sepia", "sans", 125, "wide" };
    const auto html = WithReaderLook("<head><style>x</style></head><body></head></body>", look);
    Check(html.find("<style>x</style><style id=\"summit-reader-look\">") != html.npos && html.find("font-size:25.0px") != html.npos && html.find("font-size:22.5px") != html.npos
        && html.find("max-width:1080px") != html.npos && html.rfind("<style") < html.find("</head>"), "after the document's own style");
    Check(ReaderLookScript(look).find("25.0px") != std::string::npos && ReaderLookScript({}).find("textContent = \"\"") != std::string::npos, "an open document, and back");
    Check(CleanReaderLook({ "</style>", "x", 101, "" }) == ReaderLook() && ReaderLookCSS({ "</style>", "x", 101, "" }).empty(), "odd values");
    Check(ReaderLookFromJson(ReaderLookJson(look)) == look && ReaderLookFromJson(5) == ReaderLook() && ReaderLookFromJson({ { "size", "x" }, { "theme", 1 } }) == ReaderLook(), "kept");
    Check(ReaderSizeStep(100, true) == 110 && ReaderSizeStep(100, false) == 90 && ReaderSizeStep(250, true) == 250 && ReaderSizeStep(70, false) == 70, "sizes");
    Profile profile;
    profile.readerLook = look;
    std::string error;
    Check(Profile::FromJSON(nlohmann::json::parse(profile.Serialize()), error).readerLook == look, "in the profile");
}

int main()
{
    Links();
    Reader();
    std::cout << checks << " checks passed\n";
    return 0;
}
