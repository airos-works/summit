#include "core/ReadableColor.h"

#include <cstdio>
#include <iostream>
#include <string>

using namespace summit;

static int failures = 0;
static void Expect(bool right, const std::string& what)
{
    if (right) return;
    ++failures;
    std::cerr << "FAIL " << what << "\n";
}

int main()
{
    Expect(std::abs(ContrastRatio(0, 0xffffff) - 21) < .01, "black on white");
    Expect(std::abs(ContrastRatio(0x777777, 0xffffff) - 4.48) < .01, "a known grey");
    Expect(ContrastRatio(0x123456, 0x123456) == 1, "the same colour");
    Expect(TextOn(0xffcb00) == 0 && TextOn(0x1a6f6b) == 0xffffff, "text on yellow and on dark green");
    // One that can be read stays as the person chose it.
    Expect(ReadableOn(0x005a9e, 0xf2f6f7) == 0x005a9e, "a dark blue on a light bar");
    Expect(ReadableOn(0xff60cdff, 0x282e34) == 0x60cdff, "a light blue on a dark bar, without its alpha");
    for (uint32_t back : { 0xf2f6f7u, 0x282e34u, 0xffffffu, 0u, 0x808080u })
        for (uint32_t color : { 0x0078d4u, 0xffb900u, 0xe81123u, 0x000000u, 0xffffffu, 0x7a7574u, 0x10893eu }) {
            const auto made = ReadableOn(color, back);
            char name[64];
            std::snprintf(name, sizeof(name), "%06x on %06x became %06x", unsigned(color), unsigned(back), unsigned(made));
            Expect(ContrastRatio(made, back) >= 4.5, name);
            Expect(ReadableOn(made, back) == made, std::string(name) + ", again");
        }
    // Yellow on white stays a yellow, only darker.
    const auto yellow = ReadableOn(0xffb900, 0xffffff);
    Expect((yellow >> 16) > (yellow >> 8 & 255) && (yellow & 255) == 0, "the hue stays");
    if (failures) std::cerr << failures << " failed\n";
    return failures ? 1 : 0;
}
