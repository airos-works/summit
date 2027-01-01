#include "PendingPage.h"

#include <cstdint>
#include <cstring>

namespace summit {

// Written by encodeLegacySessionState in the engine's
// Source/WebKit/UIProcess/LegacySessionStateCodingNone.cpp: a header of 16
// bytes, the list (its count of 8 bytes first), the size of the page's render
// tree (8 bytes at a multiple of 8) and the address of the page on its way.
// A text (Platform/IPC/ArgumentCoders.cpp) is its length in 4 bytes, a byte
// that is 1 for Latin-1 and 0 for UTF-16, and the characters, those of UTF-16
// at a multiple of 2; no text is the length 0xffffffff. WindowsPendingPageTests
// has states that the engine wrote: take new ones when an upstream merge changes
// these files.
std::string SessionStateWithoutPendingPage(const std::string& state)
{
    constexpr size_t kFirst = 40; // the header, an empty list and the size
    constexpr uint32_t kNone = 0xffffffff;
    size_t found = 0;
    for (size_t at = kFirst; at + 4 <= state.size(); at += 8) {
        uint32_t length = 0;
        std::memcpy(&length, state.data() + at, sizeof(length));
        const size_t rest = state.size() - at - 4;
        bool ends = false;
        if (length == kNone) ends = !rest;
        else if (rest) {
            const auto form = state[at + 4];
            if (form == 1) ends = rest - 1 == length;
            else if (!form) ends = length ? rest >= 2 && (rest - 2) % 2 == 0 && (rest - 2) / 2 == length : rest <= 2;
        }
        // The last one counts: the size before it can look like a text too, but
        // characters of an address are no length that fits.
        if (ends) found = at;
    }
    if (!found) return {};
    return state.substr(0, found) + std::string(4, char(0xff));
}

}
