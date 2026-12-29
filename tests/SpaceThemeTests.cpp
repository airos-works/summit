// Space themes (#1035): what a sidebar shows of them, readable whatever was
// chosen, and how the profile keeps them.
#include "core/Profile.h"
#include "core/SpaceTheme.h"
#include "core/TabStrip.h"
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

static Profile Parse(const std::string& text, std::string& error)
{
    return Profile::FromJSON(nlohmann::json::parse(text), error);
}

static uint32_t Blend(uint32_t from, uint32_t to, double share)
{
    uint32_t mixed = 0;
    for (int shift : { 16, 8, 0 }) {
        const double a = from >> shift & 255, b = to >> shift & 255;
        mixed |= uint32_t(std::lround(a + (b - a) * share)) << shift;
    }
    return mixed;
}

// The least contrast that a text has anywhere, worked out apart from the code
// under test: along the gradient in small steps, with the grain's extremes.
static double Least(const ThemePaint& paint, const ThemeText& text, double alpha)
{
    double least = 21;
    const size_t pieces = std::max<size_t>(1, paint.stops.size() - 1);
    for (size_t i = 0; i < pieces; ++i)
        for (int step = 0; step <= 64; ++step) {
            const uint32_t point = Blend(paint.stops[i], paint.stops[std::min(i + 1, paint.stops.size() - 1)], step / 64.0);
            for (double grain : { -paint.grain, 0.0, paint.grain }) {
                const uint32_t under = Blend(Blend(point, grain < 0 ? 0 : 0xffffff, std::fabs(grain)), text.row, text.rowAlpha);
                least = std::min(least, ColorContrast(Blend(under, text.color, alpha), under));
            }
        }
    return least;
}

int main()
{
    // Names, and the way there and back.
    for (const auto& color : GroupColors()) Check(NearestSpaceColor(color.rgb) == color.name, std::string("nearest to itself: ") + color.name);
    Check(NearestSpaceColor(0xffffff) == "grey" && NearestSpaceColor(0) == "grey" && NearestSpaceColor(0xc0c4c8) == "grey", "no hue: grey");
    Check(NearestSpaceColor(0xa8c7fa) == "blue" && NearestSpaceColor(0x0b2f6b) == "blue", "pale and dark blue");
    Check(NearestSpaceColor(0xff0000) == "red" && NearestSpaceColor(0xffff00) == "yellow" && NearestSpaceColor(0xffb0d8) == "pink", "red, yellow, pink");
    uint32_t rgb = 0;
    Check(ThemeColorText(0x0a73e8) == "#0a73e8" && ParseThemeColor("#0A73E8", rgb) && rgb == 0x0a73e8, "text of a colour");
    for (const char* bad : { "", "#fff", "0a73e8", "#0a73eg", "#0a73e88", "#-a73e8" }) Check(!ParseThemeColor(bad, rgb), std::string("refused: ") + bad);

    SpaceTheme wild { { 0xff1a73e8, 1, 2, 3 }, -90, 400, -3, "" };
    wild = CleanTheme(wild);
    Check(wild.colors == std::vector<uint32_t> { 0x1a73e8, 1, 2 } && wild.angle == 270 && wild.strength == 100 && wild.grain == 0 && wild.color == "blue", "limits");
    Check(ValidTheme(wild) && !ValidTheme({}) && !ValidTheme({ { 0x1a73e8 }, 0, 50, 0, "red" }), "valid");

    // Every platform's sidebar: light and dark, the text, faded text, and text
    // on a selected row. No theme makes any of them worse than 4.5, or than
    // it was.
    const ThemeSurface surfaces[] = {
        { 0xebebed, { { 0x323232 }, { 0x323232, 0.5 }, { 0x323232, 1, 0x000000, 0.1 } } },
        { 0x2e2e32, { { 0xffffff }, { 0xffffff, 0.5 }, { 0xffffff, 1, 0xffffff, 0.1 } } },
        { 0xeff0f1, { { 0x232629 }, { 0x232629, 0.5 }, { 0x232629, 1, 0xffffff, 1 } } },
        { 0x202326, { { 0xfcfcfc }, { 0xfcfcfc, 0.5 }, { 0xfcfcfc, 1, 0x141618, 1 } } },
        { 0xffffff, { { 0x767676 } } }, // only just readable
        { 0xffffff, { { 0xaaaaaa } } }, // not readable without a theme either
    };
    const uint32_t some[] = { 0x000000, 0xffffff, 0xff0000, 0x00ff00, 0x0000ff, 0xffff00, 0x00ffff, 0xff00ff, 0x1a73e8, 0xf9ab00, 0x808080 };
    unsigned lowered = 0, whole = 0;
    for (const auto& surface : surfaces)
        for (uint32_t a : some)
            for (uint32_t b : some)
                for (int strength : { 30, 100 })
                    for (int grain : { 0, 100 }) {
                        const SpaceTheme theme = CleanTheme({ { a, b, some[(a + b) % 11] }, 45, strength, grain, "" });
                        const auto paint = PaintTheme(theme, surface);
                        Check(paint.stops.size() == 3 && paint.alphas.size() == surface.texts.size(), "as many as asked");
                        (paint.lowered ? lowered : whole)++;
                        for (size_t i = 0; i < surface.texts.size(); ++i) {
                            const auto& text = surface.texts[i];
                            const uint32_t under = Blend(surface.background, text.row, text.rowAlpha);
                            const double plain = ColorContrast(Blend(under, text.color, text.alpha), under);
                            Check(paint.alphas[i] >= text.alpha && paint.alphas[i] <= 1, "never more faded");
                            // (Whole colours: a twentieth less at the most.)
                            Check(Least(paint, text, paint.alphas[i]) >= std::min(4.5, plain) - 0.05,
                                "readable: " + ThemeColorText(a) + " " + ThemeColorText(b) + " on " + ThemeColorText(surface.background) + " text " + std::to_string(i));
                        }
                    }
    Check(lowered > 100 && whole > 100, "some lowered, some not");

    // Two light colours whose middle is darker than both of them.
    const ThemeSurface dark { 0xffffff, { { 0x5f5f5f } } };
    const auto middle = PaintTheme(CleanTheme({ { 0xffff00, 0x00ffff }, 90, 100, 0, "" }), dark);
    Check(Least(middle, dark.texts[0], 1) >= 4.45, "the middle counts");

    // Strength 0, and a theme that nothing stands in the way of.
    auto paint = PaintTheme(CleanTheme({ { 0xff0000 }, 0, 0, 0, "" }), surfaces[0]);
    Check(paint.stops == std::vector<uint32_t> { 0xebebed } && !paint.lowered && paint.alphas[1] == 0.5, "no strength: the plain sidebar");
    paint = PaintTheme({}, surfaces[0]);
    Check(paint.stops == std::vector<uint32_t> { 0xebebed } && !paint.lowered && paint.grain == 0, "no colours");
    paint = PaintTheme(CleanTheme({ { 0x1a73e8 }, 0, 20, 50, "" }), surfaces[0]);
    Check(!paint.lowered && paint.stops[0] == 0xd2ddec && std::fabs(paint.grain - 0.06) < 1e-9, "a light tint as chosen: " + ThemeColorText(paint.stops[0]));

    // A faded colour of the platform's own, as an alpha.
    Check(std::fabs(ThemeFade(0x000000, 0x808080, 0xffffff) - 0.498) < 0.001 && ThemeFade(0xffffff, 0x000000, 0x000000) == 0
        && ThemeFade(0x123456, 0x123456, 0xffffff) == 1 && ThemeFade(0x808080, 0x111111, 0x808080) == 1, "fade");
    const ThemeSurface plasma { 0xeff0f1, { { 0x232629 }, { 0x232629, ThemeFade(0x232629, 0xa0a1a3, 0xeff0f1) } } };
    paint = PaintTheme(CleanTheme({ { 0x1a73e8, 0xd01884 }, 0, 60, 0, "" }), plasma);
    Check(!paint.lowered && paint.alphas[0] == 1 && paint.alphas[1] > plasma.texts[1].alpha && paint.alphas[1] < 0.8, "faded a little less");

    // Without a theme: as faded as can be read, on the hovered row too.
    for (const auto& [text, background] : { std::pair { 0x232629u, 0xd3e0eeu }, { 0xfcfcfcu, 0x1f2c3eu }, { 0x2e3436u, 0xdfe9f8u }, { 0xffffffu, 0x222c3eu } })
        for (const double row : { 0.0, 0.07 }) {
            const double fade = ReadableFade({ text, 0.3, text, row }, background);
            const auto mix = [](uint32_t under, uint32_t over, double share) {
                uint32_t mixed = 0;
                for (int shift = 0; shift <= 16; shift += 8) mixed |= uint32_t(std::lround((under >> shift & 255) * (1 - share) + (over >> shift & 255) * share)) << shift;
                return mixed;
            };
            const uint32_t under = mix(background, text, row);
            Check(fade > 0.3 && fade < 0.85 && ColorContrast(mix(under, text, fade), under) > 4.45 && ColorContrast(mix(under, text, fade - 0.02), under) < 4.5,
                "readable fade of " + ThemeColorText(text) + " on " + ThemeColorText(background) + ": " + std::to_string(fade));
        }
    Check(ReadableFade({ 0x000000, 0.9 }, 0xffffff) == 0.9 && ReadableFade({ 0x808080, 0.5 }, 0x8a8a8a) == 1, "no more faded, and never readable");

    // The line, from corner to corner.
    auto near = [](const std::array<double, 4>& line, double a, double b, double c, double d) {
        return std::fabs(line[0] - a) < 1e-6 && std::fabs(line[1] - b) < 1e-6 && std::fabs(line[2] - c) < 1e-6 && std::fabs(line[3] - d) < 1e-6;
    };
    Check(near(ThemeLine(180, 200, 600), 100, 0, 100, 600) && near(ThemeLine(0, 200, 600), 100, 600, 100, 0), "down and up");
    Check(near(ThemeLine(90, 200, 600), 0, 300, 200, 300) && near(ThemeLine(45, 200, 200), 0, 200, 200, 0), "right and up right");

    const auto& tile = GrainTile();
    size_t white = 0;
    for (size_t i = 0; i < tile.size(); i += 2) white += tile[i] == 255;
    Check(tile.size() == 2 * 128 * 128 && white > 7900 && white < 8500 && &tile == &GrainTile(), "grain: as much light as dark");

    // The list of spaces.
    SpaceMap spaces;
    SpaceContainers containers;
    std::string home;
    const auto work = AddSpace(spaces, "Work", "green", "", &home);
    const SpaceTheme theme { { 0x1a73e8, 0xd01884 }, 135, 70, 20, "" };
    Check(!SetSpaceTheme(spaces, "gone", theme) && SetSpaceTheme(spaces, work, theme) && !SetSpaceTheme(spaces, work, theme), "set once");
    Check(spaces.at(work).color == "blue" && spaces.at(work).theme && spaces.at(work).theme->color == "blue", "the nearest colour with it");
    Check(RenameSpace(spaces, work, "Office") && spaces.at(work).theme, "a rename keeps it");
    const auto entry = ResolveSpace(OrderedSpaces(spaces, containers), work);
    Check(RemoveSpace(spaces, containers, work) && RestoreSpace(spaces, containers, entry) && spaces.at(work).theme == entry.space.theme, "deleted and back");

    // The profile's file.
    Profile profile;
    profile.spaces = spaces;
    std::string error;
    auto read = Parse(profile.Serialize(), error);
    Check(error.empty() && read.spaces == spaces && !read.spaceThemesLost, "written and read");
    auto document = nlohmann::json::parse(profile.Serialize());
    Check(document.at("spaceThemes").at(work) == nlohmann::json({ { "colors", { "#1a73e8", "#d01884" } }, { "angle", 135 }, { "strength", 70 }, { "grain", 20 }, { "color", "blue" } }), "its form");
    Check(!document.at("spaces").at(work).contains("theme"), "beside the spaces");
    auto changed = document;
    changed["spaces"][work]["color"] = "red"; // in an older version
    Check(!Parse(changed.dump(), error).spaces.at(work).theme, "a colour chosen later wins");
    changed = document;
    changed["spaceThemes"][work] = { { "colors", { "#1a73e8", 7, "#d01884", "#000000", "#ffffff" } }, { "angle", 9999 }, { "strength", "x" }, { "color", "blue" }, { "later", 1 } };
    const auto lenient = Parse(changed.dump(), error).spaces.at(work).theme;
    Check(lenient && lenient->colors.size() == 3 && lenient->angle == 359 && lenient->strength == 50, "a newer version's, as far as it is known");
    for (const auto& bad : { nlohmann::json(3), nlohmann::json::object(), nlohmann::json({ { "colors", { "blue" } }, { "color", "blue" } }), nlohmann::json({ { "colors", { "#1a73e8" } } }) }) {
        changed["spaceThemes"][work] = bad;
        Check(!Parse(changed.dump(), error).spaces.at(work).theme && error.empty(), "damaged: no theme");
    }
    // A version that doesn't keep them wrote it: remembered over a restart.
    changed = document;
    changed.erase("spaceThemes");
    auto lost = Parse(changed.dump(), error);
    Check(lost.spaceThemesLost && !lost.spaces.at(work).theme, "lost");
    Check(Parse(lost.Serialize(), error).spaceThemesLost, "still lost after a save");

    Check(SetSpaceColor(spaces, work, "blue") && !spaces.at(work).theme && !SetSpaceColor(spaces, work, "blue"), "a colour ends the theme, the same one too");
    Check(SetSpaceTheme(spaces, work, theme) && SetSpaceTheme(spaces, work, {}) && !spaces.at(work).theme && spaces.at(work).color == "blue", "no theme: the colour stays");
    std::cout << "space theme: " << checks << " checks passed\n";
}
