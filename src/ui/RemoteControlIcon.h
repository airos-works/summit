// The address bar's 🤖, including on desktops without an emoji font.
// Opaque or transparent ARGB pixels for the native image APIs.
#pragma once

#include <array>
#include <cstdint>

namespace summit::ui {

inline constexpr int robotSize = 20;
inline constexpr auto robotPixels = [] {
    constexpr const char* rows[] = {
        "        ....        ",
        "        .rr.        ",
        "        .rr.        ",
        "         ..         ",
        "   ..............   ",
        "  .wwwwwwwwwwwwww.  ",
        "  .wlllllllllllls.  ",
        "  .wl...llll...ls.  ",
        " ..wl.w.llll.w.ls.. ",
        ".r.wl...llll...ls.r.",
        ".r.wlllllllllllls.r.",
        ".r.wlllllbbllllls.r.",
        ".r.wlllllllllllls.r.",
        " ..wl..........ls.. ",
        "  .wl.wwbwwbww.ls.  ",
        "  .wl.wwbwwbww.ls.  ",
        "  .wl..........ls.  ",
        "  .wlllllllllllls.  ",
        "  .ssssssssssssss.  ",
        "   ..............   ",
    };
    std::array<uint32_t, robotSize * robotSize> pixels{};
    for (int y = 0; y < robotSize; ++y) {
        for (int x = 0; x < robotSize; ++x) {
            auto& pixel = pixels[y * robotSize + x];
            switch (rows[y][x]) {
            case '.': pixel = 0xff263750; break;
            case 'r': pixel = 0xffff5757; break;
            case 'w': pixel = 0xffffffff; break;
            case 'l': pixel = 0xffc1e4fa; break;
            case 's': pixel = 0xff7fa8c9; break;
            case 'b': pixel = 0xff4c789e; break;
            }
        }
    }
    return pixels;
}();

} // namespace summit::ui
