#include "core/ExtensionPopup.h"

#include <iostream>
#include <string>

using namespace summit::extensionpopup;

static int failures = 0;
static void Expect(bool right, const std::string& what)
{
    if (right) return;
    ++failures;
    std::cerr << "FAIL " << what << "\n";
}

int main()
{
    Fitting plain;
    Expect(plain.next(500, 300, 360, 17, 17, 5000) == Size { 500, 300 }, "the page's size");
    Expect(plain.next(500, 420, 500, 17, 17, 5000) == Size { 500, 420 }, "it grows");
    Expect(plain.next(500, 90, 500, 17, 17, 5000) == Size { 500, 90 }, "and shrinks");
    Expect(plain.next(10, 5, 500, 17, 17, 5000) == Size { kMinWidth, kMinHeight }, "the least");
    Expect(Fitting().next(2000, 90, 360, 0, 0, 5000) == Size { kMaxWidth, 90 } && Fitting().next(400, 5000, 360, 0, 0, 5000) == Size { 400, kMaxHeight }, "the most");
    // Scroll bars that take room.
    Fitting tall;
    Expect(tall.next(400, 900, 343, 17, 17, 5000) == Size { 417, kMaxHeight }, "room for the bar of a page that is too high");
    Expect(tall.next(400, 900, 400, 17, 17, 5000) == Size { 417, kMaxHeight }, "and it stays");
    Expect(tall.next(400, 300, 417, 17, 17, 5000) == Size { 400, 300 }, "without the bar when the page is lower again");
    Expect(Fitting().next(1200, 300, 360, 17, 17, 5000) == Size { kMaxWidth, 317 }, "a page that is too wide");
    Expect(Fitting().next(1200, 900, 360, 17, 17, 5000) == Size { kMaxWidth, kMaxHeight }, "never over the limits");
    // Never by turns.
    Fitting turns;
    Expect(turns.next(300, 100, 360, 0, 0, 5000).width == 300 && turns.next(360, 100, 300, 0, 0, 5200).width == 360, "too narrow: wide again");
    Expect(turns.next(300, 100, 360, 0, 0, 5400).width == 360, "not a second time");
    Fitting half;
    Expect(half.next(180, 100, 360, 0, 0, 5000).width == 180 && half.next(kMinWidth, 100, 180, 0, 0, 5200).width == kMinWidth, "narrower for a page that asks for less");
    Fitting share;
    Expect(share.next(600, 100, 800, 0, 0, 5000).width == 600 && share.next(450, 100, 600, 0, 0, 5200).width == 600, "not again by the same share");
    // The page's own changes: it opens something and closes it again.
    Fitting own;
    Expect(own.next(300, 200, 360, 0, 0, 5000).width == 300 && own.next(500, 300, 300, 0, 0, 9000).width == 500, "wider later");
    Expect(own.next(300, 200, 500, 0, 0, 9400).width == 300, "and as narrow as before");
    Expect(own.next(500, 300, 300, 0, 0, 12000).width == 500 && own.next(180, 90, 500, 0, 0, 15000).width == 180, "and narrower");
    if (!failures) std::cout << "extension popup tests passed\n";
    return failures != 0;
}
