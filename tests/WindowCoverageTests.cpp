#include "core/WindowCoverage.h"
#include <cstdio>

using summit::EntirelyCovered;
using summit::ScreenRect;

static int failures;

static void Check(const char* name, bool actual, bool expected)
{
    if (actual == expected) return;
    std::fprintf(stderr, "%s: got %d, expected %d\n", name, actual, expected);
    ++failures;
}

int main()
{
    const ScreenRect screen {0, 0, 1919, 1079}, window {100, 100, 899, 699};
    Check("nothing in front", EntirelyCovered(window, screen, {}), false);
    Check("the same frame", EntirelyCovered(window, screen, {window}), true);
    Check("a bigger window", EntirelyCovered(window, screen, {screen}), true);
    Check("one column short", EntirelyCovered(window, screen, {{100, 100, 898, 699}}), false);
    Check("one row short", EntirelyCovered(window, screen, {{100, 101, 899, 699}}), false);
    Check("beside it", EntirelyCovered(window, screen, {{900, 100, 1700, 699}}), false);
    Check("two halves", EntirelyCovered(window, screen, {{0, 0, 499, 1079}, {500, 0, 1919, 1079}}), true);
    Check("two halves with a gap", EntirelyCovered(window, screen, {{0, 0, 499, 1079}, {501, 0, 1919, 1079}}), false);
    Check("four overlapping quarters", EntirelyCovered(window, screen,
        {{50, 50, 520, 420}, {480, 50, 950, 420}, {50, 380, 520, 750}, {480, 380, 950, 750}}), true);
    Check("a hole in the middle", EntirelyCovered(window, screen,
        {{100, 100, 899, 300}, {100, 302, 899, 699}, {100, 301, 400, 301}, {402, 301, 899, 301}}), false);
    // Only the part on the screen can be seen.
    const ScreenRect hanging {1800, 900, 2600, 1500};
    Check("partly off the screen", EntirelyCovered(hanging, screen, {{1700, 800, 1919, 1079}}), true);
    Check("partly off the screen, in view", EntirelyCovered(hanging, screen, {{1700, 800, 1918, 1079}}), false);
    Check("off the screen", EntirelyCovered({2000, 0, 2400, 400}, screen, {}), true);
    return failures ? 1 : 0;
}
