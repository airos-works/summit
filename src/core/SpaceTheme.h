#pragma once
// A space's theme (#1035): one to three colours that run into each other over
// the tab sidebar, with an angle, a strength and a grain. The profile keeps
// what was chosen; PaintTheme makes of it what a sidebar in light or dark
// colours shows, so that every platform shows the same and text stays
// readable whatever was chosen. No toolkit types (docs/spaces.md).
//
// How a front end draws it:
//  1. Under a high contrast theme, or for a space without a theme: not at all
//     (a space with only a colour has its light tint, as before).
//  2. Fill a ThemeSurface with the sidebar's own background and every text
//     that lies on it, as they look without a theme. PaintTheme's answer
//     stays the same until the theme or the surface changes: keep it.
//  3. Fill the sidebar with a linear gradient through `stops`, which are
//     opaque and evenly spaced (one stop: that colour everywhere), from ThemeLine's
//     first point to its second. Mixing is in plain sRGB, as toolkits do it.
//  4. Lay GrainTile over it with `grain` as opacity, one tile pixel for each
//     pixel of the screen, repeated.
//  5. Draw the texts with `alphas`: a faded text may have to be less faded.
//
// Colours are 0xRRGGBB.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace summit {
struct SpaceTheme {
    std::vector<uint32_t> colors; // one to three
    int angle = 180; // as in CSS: 0 runs up, 90 right, 180 down
    int strength = 50, grain = 0; // 0 to 100
    // The one of the nine space colours nearest to the first colour. Space's
    // colour is set to it with the theme: versions without themes show it. If
    // the two differ, the colour was chosen later, and the theme is dropped.
    std::string color;
    bool operator==(const SpaceTheme&) const = default;
};
constexpr size_t kMaxThemeColors = 3;

// Within the limits, with its nearest colour. No colours: no theme.
SpaceTheme CleanTheme(SpaceTheme);
bool ValidTheme(const SpaceTheme&);
// The nearest of the nine colours: "blue". GroupColors() has its title, which
// names a colour to a screen reader.
std::string NearestSpaceColor(uint32_t);
// "#1a73e8", and back (false for anything else).
std::string ThemeColorText(uint32_t);
bool ParseThemeColor(const std::string&, uint32_t&);

// A text on the sidebar. Its row may have a background of its own over the
// theme (a selected or hovered tab): `row` with `rowAlpha`.
struct ThemeText {
    uint32_t color = 0;
    double alpha = 1; // below 1: faded, as a sleeping tab's title
    uint32_t row = 0;
    double rowAlpha = 0;
};
// The alpha that a faded text's own colour stands for, where a platform has one
// (KDE's disabled text): give the full text's `color` with this alpha. As a
// colour with alpha 1 it could not become less faded, and as hardly any faded
// colour reaches 4.5:1, it would keep nearly every theme away.
double ThemeFade(uint32_t text, uint32_t faded, uint32_t background);
// The least fade, not below the text's own alpha, that gives it 4.5:1 on a
// plain background: 1 where even the full text has less. A sleeping tab's
// title is faded no more than this; its icon says the rest, without colours.
double ReadableFade(const ThemeText&, uint32_t background);
struct ThemeSurface {
    uint32_t background = 0xffffff;
    std::vector<ThemeText> texts;
};
struct ThemePaint {
    std::vector<uint32_t> stops;
    double grain = 0; // GrainTile's opacity
    std::vector<double> alphas; // the surface's texts', in their order
    // Less strength or grain than was chosen, for the texts' sake: an editor
    // says so.
    bool lowered = false;
};
// Every text has a contrast of 4.5:1 along the whole gradient and on the
// grain's lightest and darkest points; one that has less without a theme has
// no less with it. Text at full strength lowers the theme, faded text becomes
// less faded.
ThemePaint PaintTheme(const SpaceTheme&, const ThemeSurface&);
// The contrast of two opaque colours, 1 to 21 (WCAG 2).
double ColorContrast(uint32_t, uint32_t);

// The gradient's line in a rectangle, from corner to corner as in CSS:
// x and y of the first stop, x and y of the last.
std::array<double, 4> ThemeLine(int angle, double width, double height);
// The grain, the same everywhere: kGrainSize rows of as many pixels, each
// black (0) or white (255) with an alpha: two bytes, value and alpha.
constexpr int kGrainSize = 128;
const std::vector<uint8_t>& GrainTile();
}
