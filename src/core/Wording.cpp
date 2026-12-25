#include "Wording.h"
#include <algorithm>
#include <array>

namespace summit {
namespace {
// Names among the words of commands and buttons. Words with a second capital
// (PDF, AutoFill, WebHID) keep theirs without being here.
constexpr std::array<std::string_view, 22> kNames { "Android", "Bing", "Bluetooth", "Brave", "Chrome", "Chromium", "Command", "Ctrl",
    "Deskbar", "Firefox", "Google", "Haiku", "Kagi", "Markdown", "Mozilla", "Option", "Proton", "Safari", "Shift", "Summit", "Tor",
    "Tracker" };

bool Letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool Capital(char c) { return c >= 'A' && c <= 'Z'; }
}

std::string SentenceCase(std::string_view name)
{
    std::string text(name);
    bool first = true;
    for (size_t at = 0; at < text.size();) {
        if (!Letter(text[at])) {
            // "›" starts a name of its own, as in "File › Install as app…".
            if (text.compare(at, 3, "\xE2\x80\xBA") == 0) { first = true; at += 3; }
            else ++at;
            continue;
        }
        size_t end = at;
        while (end < text.size() && Letter(text[end])) ++end;
        const std::string_view word(text.data() + at, end - at);
        const bool abbreviation = std::any_of(word.begin() + 1, word.end(), Capital);
        if (!first && !abbreviation && std::find(kNames.begin(), kNames.end(), word) == kNames.end() && Capital(text[at]))
            text[at] = static_cast<char>(text[at] - 'A' + 'a');
        first = false;
        at = end;
    }
    return text;
}

}
