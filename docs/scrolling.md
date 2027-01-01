# Wheel targeting and scroll position synchronization

Wheel bursts sent through Summit's MCP server preserve the requested page
coordinates, horizontal and vertical deltas, and tab activation. Previously,
supplying `count` selected a path that discarded the coordinates and horizontal
delta. A burst intended for a snap container could therefore scroll the page
behind it. Repeated individual notches already reached both horizontal and
vertical snap containers correctly.

The engine also keeps each composed frame's scroll position consistent with
what page scripts read. After pending wheel input is processed, the scrolling
thread resamples animations before the main thread synchronizes the DOM scroll
position. Timer refreshes do not sample that frame again after scripts have
read it. Input arriving later contributes to the following frame. The scrolling
thread continues to advance independently when the main thread is busy.

This fixes a timing-dependent disagreement between the page and scroll-linked
effects. It does not make a smooth wheel animation linear: its speed still
changes between notches. The correctness check compares the rendered page
position with the position used by the script, rather than requiring identical
pixel increments on every frame.

## Reproduction and tests

Serve `tests/fixtures/scroll-snap.html`. It contains horizontal and vertical
mandatory snap containers with six items, a scrollable page, and optional
stripes positioned by `requestAnimationFrame` using `scrollY`. Those stripes
should align with the document's row boundaries throughout scrolling.

Use an isolated native browser with MCP enabled. Set `SUMMIT_TEST_MCP_TOKEN`
to its access token and run:

```sh
python3 tools/test-scroll-snap.py \
  --mcp-url http://HOST:PORT/mcp --tab 1.1 \
  --fixture-url http://FIXTURE_HOST:8766/scroll-snap.html
```

The test checks forward/reverse notches, both snap axes, bursts with one and
three events, unchanged page position, and rejected invalid coordinates/deltas.

Add `--smooth` to check ordinary scrolling instead (#303). Keep the tab
visible. This mode turns off vertical snap and sends a wheel notch and a
Down Arrow tap to the page and then to its overflow box. Each should pass
through at least one intermediate position on an animation frame while the
other scroller stays put. Running the test without `--smooth` reloads the
original snap fixture.

The Haiku port defaults to smooth scrolling, but the package build also
loads `engine/arm64/rpi4-gl/init-cache-rtc.cmake`. That preset used to force
`ENABLE_SMOOTH_SCROLLING` off. Only x86_64 overrode it, so ARM64 could animate
keyboard and scripted scrolling while jumping a full wheel notch in one
frame. Keep the preset on for both architectures. `summit_engine_options`
checks it in the host test suite.

For a visual timing check, call `beginScrollRecording(true)` in the fixture
through the inspector and send wheel bursts over the page outside the snap
containers. Use 40 notches with 37, 50 and 53 ms spacing to vary input timing
relative to the compositor. `scrollSamples` records both scroll events and rAF
positions. Compile the native screen reader:

```sh
c++ -std=c++23 -O1 -Wall -Wextra tests/ScrollPositionCapture.cpp \
  -lbe -o ScrollPositionCapture
```

It takes logical screen coordinates for a document column and the script's
stripe column, followed by the capture's top, height, sample count and interval
in microseconds. For a page view at `(75, 186)` sized `1121 × 538`, this captures
both columns below the snap containers:

```sh
./ScrollPositionCapture 925 1156 466 240 180 16667 > positions.csv
```

Start capture before sending the wheel burst. Keep the test window visible
until capture exits; allow extra time for screen reads on large desktops.
The reader compares actual app_server pixels, rejects missing stripes, and
fails on more than one pixel of displacement or inconsistent stripe shapes.

## Native results, 21 October 2026

At 200%, the old engine (`4db8e46`) reproduced up to nine pixels of disagreement
at 37 ms notch spacing and three pixels at 53 ms. With engine `31a91fe`, all
2,520 captured samples aligned exactly: eight 50 ms runs and three runs each
at 37 and 53 ms. The snap suite also passed at 200%.

The snap suite passed at native 100% as well. At that scale, direct-presentation
readback occasionally returned all-white columns; those runs were rejected.
With `SUMMIT_DIRECT_PRESENT=0` (GPU composition presented through the native
BView), all 1,260 captured samples aligned exactly across the same three notch
intervals. Scroll events and rAF also reported the same positions. The 200%
checks used the default direct presentation path. Display settings and the
original pointer were restored, and the isolated test browser exited normally.

## Fractional display scale and wheel navigation, 7 December 2026

On the Framework Desktop at 175% display scale, a wheel notch advanced
YouTube Shorts from 0 to 1,005 CSS pixels. The page received subsequent
downward wheel events, but its scroll position stayed at 1,005. The same
failure occurred on a plain CSS scroll-snap page with no video or script.
With cards 1,004 pixels apart, the same input advanced on every notch.

WebCore computes snap positions in layout coordinates. When sending them to
the scrolling thread, it rounded them to device pixels. At 175%, 1,005 CSS
pixels became 1,759 device pixels, or about 1,005.14 CSS pixels. From a scroll
position of 1,005, the current card therefore appeared to be just ahead and
was selected again. Summit now keeps snap geometry in layout coordinates
when transferring it to the scrolling thread.

In an air/OS VM at 175%, the original engine stalled on the second card.
The patched engine reached 1,005, 2,010 and 3,015 pixels on successive
notches and returned through the same positions to zero. The horizontal and
vertical fixture uses odd card dimensions to cover fractional scaling in
both directions, including wheel bursts.

YouTube also changes the player layout during a wheel animation. The main
thread could treat an overflow scroller as stationary and snap it back to
the card nearest an intermediate frame. That left the newly playing video
one card offscreen. Summit now marks the overflow scroll as animated when
the main thread receives the scrolling thread's start notification. The
existing end notification clears that state after the final position arrives.

The regression test changes the scroller's width during a notch, checks
the destination in both directions, then inserts and removes a card before
the settled target to check that layout still follows it. The suite passed
in an air/OS VM at 100%, 175% and 200%. At 175%, live YouTube Shorts
also passed 12 successive wheel
transitions, three forward and three back repeated twice. Each time the
visible card, URL and playing video agreed.

## Experimental page minimap

In desktop Settings or Preferences, open **Experimental** and check **Show a
page minimap while scrolling**. The setting is off by default and stays
local to this profile. It takes effect in open tabs. Tor windows and the
mobile layout skip it.

Scroll a long page with the wheel, keyboard or scrollbar. The overview
appears on the right, outlines the visible part and disappears about a
second after scrolling stops. Clicks pass through to the page. A scroll
area covering most of the window gets its own overview. Small lists and
embedded frames do not.

The overview is approximate. Summit draws line shapes, background colors
and loaded images in the tab's isolated script world. It samples long
documents and represents video, canvases and embedded frames with blocks.
Content that a site has yet to load or lay out may be missing. The map is
discarded when it hides.

## The toolbar goes while scrolling down (#732)

Off by default (`hideToolbarWhileScrolling` in the profile, synced), for the
desktop front ends; Android has [its own](android.md). The rule is
`scrollchrome::Toolbar` in `src/core/ScrollChrome.{h,cpp}`, fed by a passive
scroll listener in an isolated world, which reports at most every 60 ms and only
while the setting is on.

- Hides after 56 points down, returns after 32 points up, at the top, when the
  toolbar gets the focus, and for another tab or page.
- Stays for pages with less than half a view (or three toolbar heights) to
  scroll, and for pages with vertical `scroll-snap-type`, which would snap again
  when the view's height changes.
- For 0.4 s after a change, and whenever the page is laid out again, positions
  are a new start and not scrolling. Without that, a page at its end is pushed
  up when the toolbar goes, and the toolbar would come straight back.
- An element that is scrolled in the page's place (at least 60 % of the view)
  counts as the page; smaller lists do not.

On air/OS and Haiku (Preferences › General › Appearance, `ConcealChrome` in
`src/ui/BrowserWindowCompact.cpp`) the toolbar and the bookmarks bar go in one
step, not a slide: every step would lay the page out again. The tabs stay.
A pointer that rests at the window's top edge brings them back, as do Command+L,
Find in Page and another tab. Compact Mode, Focus Mode, pop-up windows and web
apps have rules of their own and are left alone.

On Windows (Preferences › Browsing; `windows/PageTools.cpp`) the tab row, the
toolbar and vertical tabs' place slide in 200 ms, at once when Windows' animation
effects are off. The page is laid out once: before the slide when the bars go,
after it when they come back. The pointer at the page area's top edge or on the
title bar brings them back. So do the address field, the find bar, a menu or
list of the toolbar, F6, another tab, a new page and a page that failed. A
notice, such as the one of a page that uses the camera, brings them back too.

## Middle-click autoscroll (#718)

A middle click on the page starts scrolling by the pointer's distance from the
mark where it was clicked, until a click, a key or the wheel. It is in the engine
(WebCore's own pan scrolling, which was built for Windows only), behind the page
setting `MiddleClickAutoscrollSummit`, off by default except on Windows. A front
end sets it from `mouse::Autoscrolls()` (`src/core/MouseGestures.h`):

| Front end | How |
| --- | --- |
| air/OS and Haiku | `BWebKitView::SetPageSettings`, bool `middleClickAutoscroll` |
| GNOME and KDE | the WebKit feature `MiddleClickAutoscrollSummit`, `webkit_settings_set_feature_enabled` |
| Windows | `WKPreferencesSetBoolValueForKeyForTesting`, key `MiddleClickAutoscrollSummit` |

- Not on links, which open in a new tab, not on scroll bars, and except on Windows
  not in text fields, where the button pastes. A page that cancels `mousedown`
  keeps the click.
- It scrolls the nearest box that can scroll, in the frame that was clicked or
  those around it. Within 15 points of the mark it stands still; the speed grows
  to about 600 points a second at 100 points and 2,800 at 300, by the time that
  has passed and not by the number of frames.
- The mark is a page overlay: the page cannot see it and it does not move with
  the page. Held and dragged, the scrolling ends when the button is released.
- The page gets the middle `mousedown` and `mouseup` but no `auxclick`, and only
  the `mouseup` of the click that ends the scrolling.

Checked in an air/OS VM on 22 December 2026 with a real mouse's input, at 100 %
and 200 % display scale and 150 % zoom: the page, a scrolling box, a frame with
nothing to scroll, a cross-origin frame, a link, a text field, a page that cancels
`mousedown`, and ending by each of the three buttons, a letter, Escape and the
wheel; also reloading the page, hiding the box, going to another tab and closing the
tab while it scrolls. Speed 583 to 588 points a second at 100 points. It does not
start in a `<select>` list box. The Linux code compiles, but has not been run yet.

Checked in Windows 11 on 23 December 2026, in ordinary and private windows at 100 %:
the page and a scrolling box, up and down, a link, ending by a click, a letter,
Escape, the wheel and the release after a drag, and the setting turned off and on
with pages open; also a cross-origin frame, the page at 200 % and the mark over a
dark window. It is on by default there, with a switch in **Preferences › Shortcuts ›
Mouse**. Tor windows were not checked.

On air/OS and Haiku the switch is **Scroll by pressing the middle button on a
page** in Preferences › Shortcuts › Mouse, on by default.
