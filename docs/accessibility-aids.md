# Accessibility aids (#118)

## Caret browsing

View › Accessibility › Caret Browsing, or F7 (as in Firefox and Chrome), puts a movable caret
in page text: the arrow keys move it, Shift-arrows select, and links and form
fields under it can be activated. The setting is shared by every window and
saved in the profile (`caretBrowsing`), and Preferences › Browsing ›
Accessibility has it too.

Verified on the X399 (23 Oct, cext build): on example.com, Shift-Right four
times after a click selected nothing with caret browsing off, and "Tamp" after
F7.

The browser sends `caretBrowsing` to each tab through
`BWebKitView::SetPageSettings()`, which sets WebKit's `CaretBrowsingEnabled`
preference for that page. New tabs get the current state when they are made.

## Minimum font size

Preferences › Browsing › Accessibility › Smallest text size (None, or 9 to
24 pixels) keeps page text from being drawn smaller; it is saved in the
profile (`minimumFontSize`) and applies to every tab at once.
`SetPageSettings()` takes it as `minimumFontSize` (CSS pixels, 0 to 72; 0 is
none), which sets WebKit's `MinimumFontSize`.

Saved settings verified on the X399 (25 Oct, pf118 build): a smallest text
size of 14 sent as Preferences sends it raised a 6 px paragraph to 14 px at
once; View › Accessibility › Reduce Motion matched `prefers-reduced-motion: reduce`; after
quitting, `profile.json` held both, and on restart the page had them again.

## Reduce Motion and Increase Contrast

View › Accessibility › Reduce Motion makes pages match `prefers-reduced-motion: reduce`, and
View › Accessibility › Increase Contrast `prefers-contrast: more`, so sites that offer calmer
or higher-contrast styles use them. Like caret browsing they are shared by
every window, are saved in the profile (`reduceMotion`, `increaseContrast`)
and reach new tabs when they are made; Preferences › Browsing ›
Accessibility has them too, kept in step with the View menu.
Haiku has no system setting for either, so with them off pages see
`no-preference`.

`SetPageSettings()` takes `reducedMotion` and `increasedContrast`, which set
WebKit's `ForcedPrefersReducedMotionAccessibilityValue` and
`ForcedPrefersContrastAccessibilityValue` to On (off: System). Those were
WebCore-only settings (Internals and the inspector's overrides); Summit
moved them to `UnifiedWebPreferences.yaml` so a page's preferences carry
them, with `SettingsBase::accessibilitySettingsChanged` re-evaluating the
media queries when they change. The inspector's user-preference overrides
last until the page's preferences change again.

Test page: `tests/fixtures/prefers-media.html` shows what the media queries
match.

Verified on the X399 (25 Oct, fx106 build), toggled with the menu items'
messages: Reduce Motion turned the page's `prefers-reduced-motion` to
`reduce` live (its animation stopped) and back; Increase Contrast turned
`prefers-contrast` to `more` (black background) and back, and a tab opened
meanwhile matched `more` too.

## The accessibility tree, on demand

WebKit builds its accessibility tree only once something asks for it, and
then keeps it for every page of the web process, at a cost on each change.
On Haiku two things ask: air/OS's screen reader (next section) and the
developer tools. Elements › Accessibility
shows the selected element's role, name (label) and states
(`DOM.getAccessibilityPropertiesForNode`), asked for only while that tab is
shown, and the MCP `inspector` tool can send the same command. When the
inspector session that turned accessibility on ends (the tools close), the
engine turns it off again in that process (`InspectorDOMAgent`,
`PLATFORM(HAIKU)`); a page the screen reader listens to turns it straight
back on (`WebPage::accessibilityAfterInspectorHaiku`).

Verified on the X399 (25 Oct, ax118b build) with a test page: the tab
showed a button as role `button`, label "Mute", pressed; a checkbox as
`checkbox`, "Remember me", checked; an `h2` as `heading` level 2; a `<nav
aria-label>` as `navigation` "Primary". After the tools closed, renaming
the heading and removing and adding elements (what crashed the web
process before 19 Oct's fix) left it running.

## Screen readers (#226)

air/OS's accessibility interface (`BAccessible`, haiku#54) lets a view
publish a tree of its own, which the screen reader reads and acts on with
the window locked. A web page's tree lives in its web process, so the view
keeps a copy:

- `BWebKitView` attaches `AccessibilityMirrorHaiku` (UI process) as its
  tree. Nothing else happens until a screen reader looks at the view; then
  the mirror asks the page for its tree (`WebPage::accessibilityTreeHaiku`,
  which turns WebKit's accessibility on) and answers every question from the
  copy, so the screen reader never waits for the web process. Actions
  (press, focus, increment, select, expand, scroll to) go to the page
  asynchronously.
- The page sends the tree as JSON: role, name, description, value, range,
  states, actions, heading level, link, frame, and for the focused text
  field its selection (UTF-8 offsets, as `BTextView`) or, for a password,
  only its length. Large pages are cut off at 6000 nodes, breadth first,
  always with the path down to the focus.
- Changes to single nodes (typing, the caret, values, checked, selected,
  expanded, focus) travel 30 ms later as just those nodes. Anything else
  says the tree changed and the mirror asks for all of it, at most every
  150 ms, or ten times the tree's cost (about 1.3 s on a long Wikipedia
  article whose tree takes ~130 ms), so a busy page spends at most a tenth
  of its time on it.
- The mirror compares each node with its last copy and sends the events
  air/OS's own controls send: focus, typed and deleted text with the caret
  (so typing is echoed and arrow keys read characters and lines), value
  and checked changes, unavailable/available, expanded (said again as a
  name change), the selected item of a focused list.
- Live regions: additions to a polite or assertive region are announced
  (`BAccessible::Announce`, assertive ones interrupting), the whole text
  for `aria-atomic`, and a new `role=alert`; only for the page in front.
  WebCore posts `LiveRegionCreated` only on Cocoa; Haiku posts it too.
- Another document or web process (navigation, crash) resets the copy; the
  screen reader quitting turns the page's accessibility off again.
- Whole trees of the same document are at least 150 ms apart, up to 2 s on a
  heavy page (300 ms after the focus moved), so that they take at most a
  twentieth of the page's main thread
- A page that nobody has read for a minute stops following its changes
  (`StopWhenUnread()`), because that slows the page and the system's
  accessibility stays on for minutes after a UI-scripting tool has read a
  window. The next look at the page asks for its tree again. It never stops
  while the screen reader runs. Figures: performance.md, 22 December 2026.
- The tree starts at the document (the frame's scroll area is left out, so
  the page is one "document"); a slider or progress bar's value is its
  `aria-valuetext` or number; a text field that takes the focus also says
  where its caret is, so the first arrow key reads a line or a character
  as in a `BTextView`.
- Tab moves through links as well as fields (`TabsToLinks`, on for Haiku
  pages as in Firefox, Chrome and WebKitGTK; WebKit's default follows
  Safari, where links take Option-Tab).

`SUMMIT_AX_TRACE=1` logs each tree's size and cost, the changes sent and
what live regions said.

Verified on the laptop (13 Nov, s93x build) with an event watcher standing
in for the screen reader: a form page gave focus, typed and deleted text,
caret and line moves in a text area, hidden password lengths, check box,
slider, expanded button, list selection and live-region text (additions,
alert, status, replaced text); on Wikipedia's World War II article (6000
nodes cut off) typing in search was echoed from 30 ms node updates, a link
beyond the cut-off got its focus event, and navigating away and back
replaced the tree. Then with air/OS's ScreenReader itself (no speech engine
on the laptop, so its captions and syslog): Tab through Wikipedia's Haiku
article ("Jump to content, link", "Search Wikipedia, combo box, expanded",
"Toggle Development subsection, button, expanded", "Release history,
link") and a GitHub issue ("Products, button, collapsed"); Option+Command+R
("read all") gave the issue's headings with levels, landmarks and lists with
their item counts; the form page said typed and deleted characters, caret
characters, lines in a text area, "stars" for a password, "not checked",
"expanded", the selected list item, the slider's value and the three
live-region messages.

## Override Page Colours

View › Accessibility › Override Page Colours (also in Preferences › Browsing ›
Accessibility, saved as `overrideColors`) draws every page in the
browser's high-contrast colours, as Firefox's "Override the colours
specified by the page" does: light text on black, links yellow and visited
ones lilac, a visible focus ring, no background pictures; images and video
are left alone. It is a user style sheet of `!important` rules, set with
the engine's new `BWebKitView::SetUserStyleSheet()` (one sheet for the
views sharing a configuration, replaced or removed as a whole).
Text a page dims with `opacity` stays dimmed, as with Firefox's override.

Verified on the X399 (25 Oct, oc118 build): on example.org the body went
from black on transparent with blue links to white on black with yellow
links, back again when turned off, and a tab opened while it was on had
it.

## Still to do

The `forced-colors: active` media query: WebKit has no forced-colours
mode (it always answers `none`), so pages cannot tell that their colours
are overridden.
