// The arrow keys in views that draw their own items (#1049).
#include "core/KeyFocus.h"
#include <iostream>
#include <string>

using namespace summit;

namespace {
int failures = 0;
void Expect(int got, int wanted, const std::string& what)
{
    if (got == wanted) return;
    std::cerr << "FAIL: " << what << ": " << got << ", not " << wanted << "\n";
    ++failures;
}
FocusBox Box(float left, float top, float width, float height) { return { left, top, left + width, top + height }; }
}

int main()
{
    // A sidebar: a header with three buttons (0-2), pinned tiles in rows of
    // three and two (3-7), three tabs (8-10), a card's buttons (11-12), two
    // spaces (13-14).
    const std::vector<FocusBox> sidebar = {
        Box(4, 0, 30, 28), Box(150, 0, 30, 28), Box(180, 0, 30, 28),
        Box(3, 32, 70, 30), Box(75, 32, 70, 30), Box(147, 32, 70, 30), Box(3, 64, 70, 30), Box(75, 64, 70, 30),
        Box(3, 100, 214, 28), Box(3, 130, 214, 28), Box(3, 160, 214, 28),
        Box(60, 300, 24, 24), Box(90, 300, 24, 24),
        Box(6, 340, 30, 30), Box(36, 340, 30, 30),
    };
    using M = FocusMove;
    Expect(MoveFocus(sidebar, 3, M::Right), 4, "along the tiles");
    Expect(MoveFocus(sidebar, 5, M::Right), 5, "the end of a row");
    Expect(MoveFocus(sidebar, 5, M::Left), 4, "back along the tiles");
    Expect(MoveFocus(sidebar, 4, M::Down), 7, "down to the tile below");
    Expect(MoveFocus(sidebar, 5, M::Down), 7, "down where the row below is shorter");
    Expect(MoveFocus(sidebar, 7, M::Down), 8, "from the tiles to the tabs");
    Expect(MoveFocus(sidebar, 8, M::Up), 7, "from the tabs to the tiles");
    Expect(MoveFocus(sidebar, 8, M::Down), 9, "down the tabs");
    Expect(MoveFocus(sidebar, 10, M::Down), 12, "to the card's nearest button");
    Expect(MoveFocus(sidebar, 11, M::Down), 14, "to the nearest space");
    Expect(MoveFocus(sidebar, 14, M::Down), 14, "the end");
    Expect(MoveFocus(sidebar, 3, M::Up), 0, "to the header");
    Expect(MoveFocus(sidebar, 5, M::Up), 2, "to the header's end");
    Expect(MoveFocus(sidebar, 0, M::Up), 0, "the start");
    Expect(MoveFocus(sidebar, 8, M::PageDown, 70), 10, "a page down");
    Expect(MoveFocus(sidebar, 10, M::PageUp, 35), 9, "a page up");
    Expect(MoveFocus(sidebar, 10, M::PageUp, 5), 9, "a page moves at least one");
    Expect(MoveFocus(sidebar, 14, M::PageDown, 500), 14, "a page at the end");
    Expect(MoveFocus(sidebar, -1, M::Down), 0, "nothing focused");
    Expect(MoveFocus({}, -1, M::Down), -1, "no items");

    // Tabs across the top: a taller raised one, a label between them.
    const std::vector<FocusBox> strip = { Box(0, 0, 44, 30), Box(44, 0, 60, 30), Box(104, 3, 100, 24), Box(204, 0, 100, 30) };
    Expect(MoveFocus(strip, 1, M::Right), 2, "tab to tab");
    Expect(MoveFocus(strip, 3, M::Left), 2, "and back");
    Expect(MoveFocus(strip, 1, M::Down), 1, "nothing below");
    if (!failures) std::cout << "KeyFocus: all passed\n";
    return failures ? 1 : 0;
}
