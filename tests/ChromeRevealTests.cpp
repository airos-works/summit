// Compact Mode and Focus Mode's rules (#630, #686): when the chrome comes
// and goes.
#include "core/ChromeReveal.h"
#include <cstdlib>
#include <iostream>

using summit::ChromeReveal;

static unsigned checks = 0;
static void Check(bool value, const char* label)
{
    ++checks;
    if (!value) { std::cerr << "FAIL " << label << '\n'; std::exit(1); }
}

int main()
{
    constexpr double width = 1200, height = 800, bars = 90, column = 220;
    int64_t now = 1000;
    // Ticks as the interface's timer until `until`; whether something changed.
    auto run = [&](ChromeReveal& chrome, int64_t duration, bool held = false) {
        bool changed = false;
        for (const int64_t until = now + duration; now < until;) {
            now += ChromeReveal::kTick;
            changed |= chrome.tick(now, bars, column, held);
        }
        return changed;
    };
    auto move = [&](ChromeReveal& chrome, double x, double y) { chrome.pointerMoved(x, y, width, height, now); };

    // Neither mode: everything shows, whatever the pointer does.
    ChromeReveal chrome;
    Check(!chrome.hides() && chrome.shown().top && chrome.shown().side && !chrome.shown().strip, "no mode: shown");
    move(chrome, 600, 1);
    Check(!chrome.ticking() && !run(chrome, 500), "no mode: nothing to time");

    // Compact Mode, tabs in a row at the top.
    Check(chrome.setModes({.compact = true}), "compact hides");
    Check(chrome.hides() && !chrome.shown().top && !chrome.tabsShown() && chrome.shown().status && !chrome.shown().strip, "compact: top hidden, status line kept");
    Check(!chrome.setModes({.compact = true}), "same modes: no change");
    move(chrome, 600, 300);
    Check(!chrome.ticking(), "pointer over the page: nothing to time");
    move(chrome, 600, 5);
    Check(chrome.ticking() && !run(chrome, 100) && !chrome.shown().top, "not yet at 100 ms");
    Check(run(chrome, 50) && chrome.shown().top && chrome.tabsShown(), "a rest at the top shows the bars");
    move(chrome, 600, 80);
    Check(!run(chrome, 2000) && chrome.shown().top, "stays while the pointer is over them");
    move(chrome, 600, 300);
    Check(!run(chrome, 100), "not at once when the pointer leaves");
    Check(run(chrome, 150) && !chrome.shown().top && !chrome.ticking(), "gone after the linger, and no timer");

    // Passing through the zone does not reveal.
    move(chrome, 600, 3);
    run(chrome, 50);
    move(chrome, 600, 40);
    Check(!run(chrome, 500) && !chrome.shown().top, "a pass through the zone");
    // The left edge does nothing without a sidebar.
    move(chrome, 2, 400);
    Check(!run(chrome, 500), "no sidebar: left edge does nothing");

    // Above the window's edge (a maximised window under a panel).
    move(chrome, 600, 4);
    chrome.pointerLeft(now);
    Check(run(chrome, 200) && chrome.shown().top, "a rest goes on past the edge");
    Check(!run(chrome, 700) && chrome.shown().top, "the overshoot keeps the bars");
    Check(run(chrome, 500) && !chrome.shown().top, "but not for ever");
    move(chrome, 600, 90);
    move(chrome, 600, 40);
    chrome.pointerLeft(now);
    Check(run(chrome, 200) && chrome.shown().top, "a quick move that jumped the zone");
    run(chrome, 2000);
    move(chrome, 600, 300);
    move(chrome, 600, 302);
    chrome.pointerLeft(now);
    Check(!chrome.ticking(), "leaving elsewhere reveals nothing");

    // From the keyboard: shown at once, kept while in use, then gone.
    Check(chrome.reveal(true, false) && chrome.shown().top && !chrome.reveal(true, false), "Ctrl+L shows them");
    Check(!run(chrome, 5000, true) && chrome.shown().top, "kept while the field has the focus");
    Check(run(chrome, 250) && !chrome.shown().top, "gone soon after, wherever the pointer is");

    // Compact Mode with the tabs in a sidebar: each edge its own part.
    chrome.setModes({.compact = true, .sidebar = true});
    move(chrome, 3, 400);
    Check(run(chrome, 200) && chrome.shown().side && !chrome.shown().top && chrome.tabsShown(), "the left edge shows the sidebar");
    move(chrome, 200, 2);
    Check(run(chrome, 200) && chrome.shown().side && chrome.shown().top, "and the top edge the bars beside it");
    move(chrome, 100, 500);
    Check(!run(chrome, 2000), "over the sidebar both stay");
    move(chrome, 700, 500);
    Check(run(chrome, 300) && !chrome.shown().side && !chrome.shown().top, "both go");
    Check(chrome.reveal(true, true) && chrome.shown().side, "both from the keyboard");

    // Focus Mode: the toolbar alone, its strip while it is away.
    Check(chrome.setModes({.focus = true, .sidebar = true}), "focus hides what was revealed");
    Check(!chrome.shown().top && !chrome.shown().side && !chrome.shown().status && chrome.shown().strip, "focus: only the strip");
    move(chrome, 2, 400);
    Check(!run(chrome, 500), "focus: the left edge does nothing");
    move(chrome, 600, 0);
    Check(run(chrome, 200) && chrome.shown().top && !chrome.shown().side && !chrome.shown().strip, "focus: the top edge shows the toolbar");
    Check(!chrome.reveal(true, true) && !chrome.shown().side, "focus: never the sidebar");

    // A full-screen page has its own rules; after it the mode is back.
    chrome.setModes({.compact = true, .suspended = true});
    Check(!chrome.hides() && !chrome.ticking(), "suspended");
    move(chrome, 600, 1);
    Check(!run(chrome, 500), "suspended: edges do nothing");
    Check(chrome.setModes({.compact = true}) && !chrome.shown().top, "hidden again after full screen");
    Check(chrome.setModes({}) && chrome.shown() == ChromeReveal::Shown {}, "off: everything back");

    // The address field in the sidebar: either edge brings the sidebar, and
    // so does what asks for the toolbar.
    ChromeReveal side;
    side.setModes({.compact = true, .sidebar = true, .barsInSidebar = true});
    Check(!side.shown().top && !side.shown().side, "address in the sidebar: hidden");
    Check(side.reveal(true, false) && side.shown().top && side.shown().side && side.tabsShown(), "address in the sidebar: Ctrl+L shows the sidebar");
    move(side, 600, 400);
    Check(!run(side, 500, true) && side.shown().side, "address in the sidebar: stays while typed in");
    Check(run(side, 500) && !side.shown().side && !side.shown().top, "address in the sidebar: goes");
    move(side, 600, 2);
    Check(run(side, 200) && side.shown().side, "address in the sidebar: the top edge shows it");
    move(side, 600, 400);
    Check(run(side, 1500) && !side.shown().side, "address in the sidebar: goes after the top edge");
    move(side, 2, 400);
    Check(run(side, 200) && side.shown().side && side.shown().top, "address in the sidebar: the left edge shows it");
    side.setModes({.focus = true, .sidebar = true, .barsInSidebar = true});
    Check(side.reveal(true, false) && side.shown().top && !side.shown().side, "Focus Mode keeps the toolbar at the top");

    std::cout << "chrome reveal: " << checks << " checks ok\n";
    return 0;
}
