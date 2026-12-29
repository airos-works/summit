#pragma once
// Sizes written for the usual 12-point font, for the plain font in use: bars,
// buttons, lists and columns grow with the text in them.
#include <Font.h>
#include <InterfaceDefs.h>
#include <Screen.h>
#include <Size.h>
#include <algorithm>
#include <cmath>

namespace summit {
inline float FontScale() { return std::max(1.0f, be_plain_font->Size() / 12); }
inline float Scaled(float size) { return std::ceil(size * FontScale()); }
// The smallest size of a list or a text: what it is at 12 points, grown with
// the font, but never so much that its window no longer fits a small screen.
inline BSize ScaledListSize(float width, float height)
{
    const BRect screen = BScreen().Frame();
    return BSize(std::max(width, std::min(Scaled(width), std::floor(screen.Width() * 0.6f))),
        std::max(height, std::min(Scaled(height), std::floor(screen.Height() * 0.4f))));
}
}
