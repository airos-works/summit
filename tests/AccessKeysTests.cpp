#include "core/AccessKeys.h"

#include <iostream>

static int failures = 0;
static void Expect(std::vector<std::string> labels, const std::vector<std::string>& wanted, const char* what)
{
    summit::UniqueAccessKeys(labels);
    if (labels == wanted) return;
    ++failures;
    std::cerr << "FAIL " << what << ":";
    for (const auto& label : labels) std::cerr << " [" << label << "]";
    std::cerr << "\n";
}

int main()
{
    Expect({ "New &tab\tCtrl+T", "", "&Open file…" }, { "New &tab\tCtrl+T", "", "&Open file…" }, "nothing to change");
    Expect({ "&Downloads", "Fin&d and replace…" }, { "&Downloads", "&Find and replace…" }, "the first of a word");
    Expect({ "&Find", "&Downloads", "&Add", "&Replace", "Fin&d and replace…" }, { "&Find", "&Downloads", "&Add", "&Replace", "F&ind and replace…" }, "inside a word");
    Expect({ "&Ab", "&B", "&ab" }, { "&Ab", "&B", "ab" }, "none left");
    // One that comes later and is the only one with its letter keeps it.
    Expect({ "&Pin", "&Print", "&Reload" }, { "&Pin", "Pr&int", "&Reload" }, "later letters are not taken away");
    Expect({ "&Undo", "undo", "&Undo: this\tCtrl+Z" }, { "&Undo", "undo", "Undo: &this\tCtrl+Z" }, "pages have none, and the shortcut's text is not used");
    Expect({ "&Quit", "Q&&A", "Q&&&A", "&AB" }, { "&Quit", "Q&&A", "Q&&&A", "A&B" }, "ampersands");
    Expect({ "&A", "&A\tB" }, { "&A", "A\tB" }, "nothing before the tab");
    Expect({ "\xc3\x84&a", "&a \xc3\xa9" }, { "\xc3\x84&a", "a \xc3\xa9" }, "letters beyond ASCII stay whole");
    if (failures) std::cerr << failures << " failed\n";
    return failures ? 1 : 0;
}
