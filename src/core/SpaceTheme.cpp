#include "SpaceTheme.h"
#include "TabStrip.h"

#include <algorithm>
#include <cmath>

namespace summit {
namespace {
// The most of a theme's colours that is mixed into the sidebar's background,
// at strength 100, and the grain's most opacity.
constexpr double kMostShare = 0.6, kMostGrain = 0.12;
constexpr double kReadable = 4.5;

struct Color {
    double r = 0, g = 0, b = 0; // 0 to 255
};
Color From(uint32_t rgb)
{
    return { double(rgb >> 16 & 255), double(rgb >> 8 & 255), double(rgb & 255) };
}
uint32_t To(const Color& c)
{
    auto part = [](double value) { return uint32_t(std::clamp(std::lround(value), 0l, 255l)); };
    return part(c.r) << 16 | part(c.g) << 8 | part(c.b);
}
Color Mix(const Color& from, const Color& to, double share)
{
    return { from.r + (to.r - from.r) * share, from.g + (to.g - from.g) * share, from.b + (to.b - from.b) * share };
}
double Linear(double value)
{
    // From a table: PaintTheme asks many thousand times while a slider moves.
    static const auto table = [] {
        std::array<double, 257> list;
        for (size_t i = 0; i < list.size(); ++i) {
            const double part = double(i) / 255;
            list[i] = part <= 0.04045 ? part / 12.92 : std::pow((part + 0.055) / 1.055, 2.4);
        }
        return list;
    }();
    value = std::clamp(value, 0.0, 255.0);
    const auto at = size_t(value);
    return table[at] + (table[at + 1] - table[at]) * (value - double(at));
}
double Luminance(const Color& c)
{
    return 0.2126 * Linear(c.r) + 0.7152 * Linear(c.g) + 0.0722 * Linear(c.b);
}
double Contrast(const Color& a, const Color& b)
{
    const double x = Luminance(a), y = Luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}
// The text's contrast on a point of the sidebar.
double On(const ThemeText& text, double alpha, const Color& point)
{
    const Color under = Mix(point, From(text.row), text.rowAlpha);
    return Contrast(Mix(under, From(text.color), alpha), under);
}

// The gradient's points at a strength, each also at the grain's extremes.
// Between two stops too: halfway between two light colours it can be darker
// than at both.
std::vector<Color> Points(const std::vector<uint32_t>& colors, const Color& background, double share, double grain)
{
    std::vector<Color> points;
    auto add = [&](const Color& point) {
        points.push_back(point);
        if (grain > 0) {
            points.push_back(Mix(point, { 0, 0, 0 }, grain));
            points.push_back(Mix(point, { 255, 255, 255 }, grain));
        }
    };
    constexpr int kSteps = 12;
    std::vector<Color> stops;
    for (uint32_t color : colors)
        stops.push_back(From(To(Mix(background, From(color), share))));
    add(stops[0]);
    for (size_t i = 1; i < stops.size(); ++i)
        for (int step = 1; step <= kSteps; ++step)
            add(Mix(stops[i - 1], stops[i], double(step) / kSteps));
    return points;
}

struct Lab {
    double l, a, b;
};
Lab OKLab(uint32_t rgb)
{
    const Color c = From(rgb);
    const double r = Linear(c.r), g = Linear(c.g), b = Linear(c.b);
    const double l = std::cbrt(0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b);
    const double m = std::cbrt(0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b);
    const double s = std::cbrt(0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b);
    return { 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s, 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
        0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s };
}
}

std::string NearestSpaceColor(uint32_t rgb)
{
    // By hue rather than by lightness: a pale blue is blue, not grey.
    const Lab want = OKLab(rgb);
    const double chroma = std::hypot(want.a, want.b);
    if (chroma < 0.03) return "grey";
    std::string best;
    double least = 0;
    for (const auto& color : GroupColors()) {
        if (std::string_view(color.name) == "grey") continue;
        const Lab lab = OKLab(color.rgb);
        const double size = std::hypot(lab.a, lab.b);
        const double hue = std::hypot(want.a / chroma - lab.a / size, want.b / chroma - lab.b / size);
        const double distance = hue + 0.4 * std::fabs(want.l - lab.l);
        if (best.empty() || distance < least) {
            best = color.name;
            least = distance;
        }
    }
    return best;
}

bool ValidTheme(const SpaceTheme& theme)
{
    return !theme.colors.empty() && theme == CleanTheme(theme);
}

SpaceTheme CleanTheme(SpaceTheme theme)
{
    if (theme.colors.size() > kMaxThemeColors) theme.colors.resize(kMaxThemeColors);
    for (auto& color : theme.colors) color &= 0xffffff;
    theme.angle = (theme.angle % 360 + 360) % 360;
    theme.strength = std::clamp(theme.strength, 0, 100);
    theme.grain = std::clamp(theme.grain, 0, 100);
    theme.color = theme.colors.empty() ? std::string() : NearestSpaceColor(theme.colors[0]);
    return theme;
}

std::string ThemeColorText(uint32_t rgb)
{
    static const char digits[] = "0123456789abcdef";
    std::string text = "#";
    for (int shift = 20; shift >= 0; shift -= 4) text += digits[rgb >> shift & 15];
    return text;
}

bool ParseThemeColor(const std::string& text, uint32_t& rgb)
{
    if (text.size() != 7 || text[0] != '#' || text.find_first_not_of("0123456789abcdefABCDEF", 1) != text.npos) return false;
    rgb = uint32_t(std::stoul(text.substr(1), nullptr, 16));
    return true;
}

double ColorContrast(uint32_t a, uint32_t b)
{
    return Contrast(From(a), From(b));
}

double ThemeFade(uint32_t text, uint32_t faded, uint32_t background)
{
    // Along the way from the background to the text, as far as it goes.
    const Color from = From(background), full = From(text), part = From(faded);
    const double r = full.r - from.r, g = full.g - from.g, b = full.b - from.b, length = r * r + g * g + b * b;
    if (length <= 0) return 1;
    return std::clamp(((part.r - from.r) * r + (part.g - from.g) * g + (part.b - from.b) * b) / length, 0.0, 1.0);
}

double ReadableFade(const ThemeText& text, uint32_t background)
{
    double alpha = std::clamp(text.alpha, 0.0, 1.0);
    while (alpha < 1 && On(text, alpha, From(background)) < kReadable) alpha = std::min(1.0, alpha + 0.01);
    return alpha;
}

ThemePaint PaintTheme(const SpaceTheme& chosen, const ThemeSurface& surface)
{
    const SpaceTheme theme = CleanTheme(chosen);
    const Color background = From(surface.background);
    ThemePaint paint;
    for (const auto& text : surface.texts) paint.alphas.push_back(text.alpha);
    if (theme.colors.empty()) {
        paint.stops = { surface.background };
        return paint;
    }
    // What each text must have, a hair less for the rounding to whole colours.
    std::vector<double> needs;
    for (const auto& text : surface.texts) needs.push_back(std::min(kReadable, On(text, text.alpha, background)) - 1e-6);
    // Whether the texts at their strongest are readable. A faded one is
    // measured as if it weren't: how much it fades comes after.
    auto readable = [&](double share, double grain) {
        const auto points = Points(theme.colors, background, share, grain);
        for (size_t i = 0; i < needs.size(); ++i)
            for (const auto& point : points)
                if (On(surface.texts[i], 1, point) < needs[i]) return false;
        return true;
    };
    constexpr int kParts = 100;
    const double share = kMostShare * theme.strength / 100, grain = kMostGrain * theme.grain / 100;
    // Both go down together. At nothing of either all is as without a theme.
    int part = kParts;
    while (part > 0 && !readable(share * part / kParts, grain * part / kParts)) --part;
    paint.lowered = part < kParts;
    paint.grain = grain * part / kParts;
    for (uint32_t color : theme.colors) paint.stops.push_back(To(Mix(background, From(color), share * part / kParts)));
    const auto points = Points(theme.colors, background, share * part / kParts, paint.grain);
    for (size_t i = 0; i < needs.size(); ++i) {
        double& alpha = paint.alphas[i];
        auto enough = [&] {
            return std::all_of(points.begin(), points.end(), [&](const Color& point) { return On(surface.texts[i], alpha, point) >= needs[i]; });
        };
        while (alpha < 1 && !enough()) alpha = std::min(1.0, alpha + 0.01);
    }
    return paint;
}

std::array<double, 4> ThemeLine(int angle, double width, double height)
{
    const double turn = angle * std::acos(-1.0) / 180, x = std::sin(turn), y = -std::cos(turn);
    const double half = (std::fabs(width * x) + std::fabs(height * y)) / 2;
    return { width / 2 - x * half, height / 2 - y * half, width / 2 + x * half, height / 2 + y * half };
}

const std::vector<uint8_t>& GrainTile()
{
    static const auto tile = [] {
        std::vector<uint8_t> bytes;
        bytes.reserve(size_t(kGrainSize) * kGrainSize * 2);
        // A generator of its own: the standard ones' distributions differ.
        uint32_t state = 0x9e3779b9;
        for (int i = 0; i < kGrainSize * kGrainSize; ++i) {
            state ^= state << 13;
            state ^= state >> 17;
            state ^= state << 5;
            bytes.push_back(state >> 31 ? 255 : 0);
            bytes.push_back(uint8_t(state >> 16 & 255));
        }
        return bytes;
    }();
    return tile;
}
}
