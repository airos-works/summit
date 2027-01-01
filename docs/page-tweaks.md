# Page Tweaks (#637)

A site's own look, chosen by the user and kept for that site: the
paintbrush button after the address field (air/OS; next to Shields on GNOME
and KDE) or **View › Page Tweaks…** (Windows: **Page › Page tweaks** in the menu)
opens a panel for the current site.
The ideas come from Orion's Page Tweaks and Arc's Boosts; the code is
Summit's own.

| Tweak | What it does |
| --- | --- |
| **Dark** | Inverts the page's lightness with WebKit's CSS `-apple-color-filter: apple-invert-lightness()` on the root element: colours keep their hue; images, video and canvas are not filtered. CSS only, no script. A root without a background of its own gets white (inverted: black) so the window behind the page turns dark too; a page whose body alone has a background loses that background's spread to the margins. A page that declares a dark `color-scheme` (`<meta name="color-scheme">`) for the system's current appearance is left alone, and the panel says when the page is already dark. |
| **Font** | One of the system's font families for the page's text. Code (`pre`, `code`, `kbd`, `samp`) and icon fonts (elements with `icon`/`fa-`/`material` classes, `[aria-hidden]` glyphs) are left alone. |
| **Text size** | 80 % to 200 %: text-only zoom (the page's layout boxes keep their size), separate from page zoom. |
| **Hide sticky headers** | A small script looks at what covers the top of the window (nine points near the top, and their ancestors) and makes fixed or sticky boxes there `position: static`. It looks again 250 ms after load, scrolling and resizing, so headers that appear later go too. |
| **Allow copy and paste** | The page can no longer cancel `copy`, `cut`, `paste`, `contextmenu`, `selectstart` and `dragstart`: its listeners still run (so its editors keep working, and so do the browser's own), but `preventDefault()`, `returnValue = false` and a handler property's `return false` do nothing for these events, and inline `oncopy="…"` attributes are removed when the page has loaded. Text is selectable again (`user-select: auto`). |
| **Edit Text** | `document.designMode` on or off for the page that is shown, until it is loaded again. Not kept. |
| **Hidden elements** | The site's element-hiding rules from Block Element… (My filters in the content blocker, #320), with how many elements each matches on the page now; **Show Again** removes a rule. |
| **Custom CSS** | Any CSS for the site, after the tweaks above. For safety it cannot load anything: `url()`, `image-set()`, `image()`, `cross-fade()`, `element()`, `src()` and `expression()` become `none`, and `@import`, backslashes (escapes) and NUL characters are removed. At most 32 KB. |
| **JavaScript** | Code to run in the top document after the page loads. The limit is 32 KiB. |

Since #1362 the core also has the following. The panel on air/OS has them; the
issue says which other platforms do.

| Tweak | What it does |
| --- | --- |
| **On for this site** | Off shows the page as the site made it and keeps the tweaks. |
| **Tint** | A colour over the page, 5 % to 80 % strong. Clicks go through it. |
| **Contrast, brightness, saturation** | 50 % to 200 %, saturation from 0 % (gray), as filters of the root element, together with Dark. |
| **Capitals** | The page's text in capitals or in small letters. Code is left alone. |
| **Export…, Import…** | One site's tweaks as a JSON file (`summitPageTweaks: 1`). A script in an imported file is shown and never runs until you turn it on for this device. A file that is none, or is over 256 KiB, is refused. |

**Reset Site** removes all of the site's tweaks (hidden elements stay: they
are My filters' rules). On air/OS the button then says **Undo Reset** until the
next change or until the panel closes; on Linux a notice offers Undo.

## Which pages

A tweak is for one host, as typed in the address field (`www.example.com`
and `example.com` are different hosts), on http and https pages, in all of
its frames for the style sheet and in the main frame for the scripts. Other
sites are not touched and pay nothing: the engine gives each host's style
sheet and script only to pages whose address matches `*://host/*`.

## Site scripts

Only use scripts you trust. A script has a separate JavaScript world, but
can still read and change the page, including form fields. It can make
network requests. Check the host and review the entire script before
selecting **Run on this device** and **Apply script**. Apply runs enabled
code on the current page. A syntax error or an exception thrown during
that call appears in the panel. Reload to undo changes to the document
after disabling a script.

Sync carries the source. Each device keeps its own approval for that host
and that exact source. A new or changed script from Sync stays off until
you approve it here. **Also in private** opts in on this device only.
Scripts never run in Tor windows or on off-the-record visits requested
by a site.

## Kept and synced

Tweaks are kept in the profile (`pageTweaks` in profile.json, by host) and
travel with Sync as a setting. Forget This Site removes the site's tweaks.
Private windows and off-the-record visits apply the other tweaks already kept
but do not change them (the panel says so). Tor windows apply none: a look
of the user's own (a font, events a page never receives) is something a
site could notice, and it would tie a Tor visit to the usual profile. At
most 2000 sites.

The looks of #1362 are in `pageTweakLooks` beside `pageTweaks`, in the profile and
in Sync, because an older version of Summit drops what it doesn't know inside
`pageTweaks`. It keeps them without showing them: a site whose tweaks are off
has its older tweaks on there. Tweaks that are removed in an older version are
removed here with their looks. A site that has nothing but new ones keeps them
when an older version forgets it: that version doesn't show them, and this one
can't tell. Forget the site here once more.

## Without a flash

The style sheet is a user style sheet that the engine adds to the page
before its first style resolution, and the built-in scripts run at document start,
so a site with Dark on is dark from its first paint, with no flash of the
light page (checked on air/OS with screen grabs 10 ms apart: the test
page's first frame is already dark). The text size is set on the tab when
the address is known (on navigation), and the engine passes it on to a
page that is being loaded in another web process, so a site reached from
another site gets its size too.

A change in the panel shows at once in the site's open pages: the style
sheet is replaced, and a scripted tweak (sticky headers, copy and paste)
that is turned on runs in them straight away. One that is turned off, or
a second one added to a page that already ran the first, waits for the
page's next load.

## How it works

- Core (`src/core/PageTweaks.{h,cpp}`, tests in
  `tests/PageTweaksTests.cpp`): the host of an address, the tweak's style
  sheet and script, the CSS sanitiser, the site's hiding rules from My
  filters and the script that counts their matches.
- Engine (air/OS): `BWebKitView::SetSiteStyleSheet()` and
  `SetSiteUserScript()` keep a style sheet and a script per key with an
  address allowlist in the view's own user content controller;
  `SetTextZoomFactor()` is the text-only zoom (also sent to a navigation
  under way in another web process). The
  `-apple-color-filter` property is on for Summit's pages (the
  `ColorFilterEnabled` preference; `SUMMIT_PREF_COLOR_FILTER=0` turns it
  off). Colours given by keyword (the initial `CanvasText`, the user
  agent's link colours) are painted without the filter, so the Dark sheet
  gives the root plain black text and links plain link colours, which the
  page's own colours override.
- air/OS: `src/ui/BrowserWindowPageTweaks.cpp` and `src/ui/PageTweaksPanel.cpp`.
- Windows: `windows/PageTweaks.cpp`; the menu's Page part or the address field
  opens the panel in a window of its own. The scripts run when a page arrives.
- GNOME and KDE (`linux/common/Look.cpp`, `linux/*/BrowserWindowLook.cpp`):
  `WebKitUserStyleSheet` and `WebKitUserScript` with an allow list, in the
  page's world. The text size is the page's text zoom beside its page zoom
  (`webkit_summit_web_view_set_text_zoom()`, found with `dlsym`: with an
  engine older than #695 it zooms the whole page); with View › Zoom Text
  Only both multiply into the text's zoom. A change
  also runs the script once in the host's open pages; turning a scripted
  tweak off takes effect at the next load.

## Measured

Dark against the Dark Reader extension (4.9.137) on air/OS in QEMU, three
heavy pages, two runs each from a fresh tab: CPU-seconds of the web
processes in the 20 s from navigation, and the page's web process memory
after load.

| Page | Plain | Page Tweaks Dark | Dark Reader |
|---|---|---|---|
| Wikipedia (Haiku article) | 10.2 s, 306 MiB | 11.2 s, 295 MiB | 11.2 s, 322 MiB |
| GitHub (WebKit repository) | 9.1 s, 428 MiB | 7.9 s, 425 MiB | 45.3 s, 503 MiB |
| The Guardian (international) | 26.1 s, 501 MiB | 23.7 s, 508 MiB | 29.9 s, 705 MiB |

Dark costs nothing measurable: the filter is applied to colours while
painting. Dark Reader rewrites the page's style sheets in script and
watches the page for changes: five times the CPU on GitHub, and 200 MiB
more on the Guardian, whose load took 11.8 s instead of 2.8 s. (Dark
Reader was measured on the previous engine build, whose plain runs were
7.0 s, 7.7 s and 26.6 s.)

## Dark Pages: every site without a dark version (#739)

Off by default (`darkPages` in the profile, synced, with the sites it is off
for). The shared part is `src/core/DarkPages.{h,cpp}`. While pages see the dark
appearance, sites that stay light get the dark style of Page Tweaks above.

- A script in an isolated world decides whether a page is dark by itself, from
  the background of the page or of the element that holds nearly all of it, and
  from what is seen at 36 places of the view for applications without one. A page
  that only declares `color-scheme` but stays white counts as light. A short
  page that grows is judged again, and a dialog's shade is looked through.
- The answer is remembered by host (`darkPageSites`, at most 1,000 hosts, 180
  days, the day only), so the style is there before the first paint of the next
  visit. A new site turns dark about a second after it has loaded. Clearing the
  history and Forget This Site remove it. It is never synced.
  A page of the browser's own about an address that did not load says nothing
  about its site: Linux marks these with `data-summit-page` on the root element.
- A dark page of a light site is left alone (`data-page-colors="off"` on its root
  element); three in a row make it a dark site.
- Private windows start with nothing remembered, since a page can find out that
  it is painted dark and so that it was visited before. Tor windows never do it.
- Pictures, video and canvas keep their colours. So do background pictures.
- The style turns the lightness of every colour, so a part that is dark by
  itself (a dark head or menu, the shade behind a dialog) would become light, and
  text over a picture hard to read. The script marks such parts
  (`data-page-colors="keep"`) and the light parts in them (`"turn"`), and the
  style follows the marks. It looks only at what is near the view: on known
  sites before each frame that shows something new, until a second after the
  page has loaded, then after scrolling, a click, a new size
  or an addition by the page, less often while nothing changes. A pass took 2 to 26 ms
  in an Android emulator (pages of 270 to 5,900 elements).
- The page's own ground is marked in the same way, on `html` and on `body`. It
  fills the view while only the head of a page has arrived: nasa.gov paints
  `html` black and was white for up to a second, python.org paints `body` dark
  blue and was light blue.
- A page that changes every property slowly (`transition: all`) would change
  over to its marks slowly too, so the script ends those transitions.
- Fields and buttons without colours of the page get their dark look
  (`color-scheme: dark`); Page Tweaks' Dark does this too, but has no marks.
- Known limits: a black icon that is a picture stays black, and a page inside a
  closed component is not looked into.

On air/OS and Haiku (`src/ui/BrowserWindowDarkPages.cpp`) the setting is in
Preferences › General and in View › Dark Pages, and View › Dark Page on This Site
changes the site. The dark appearance is the system's (a dark panel or document
colour), and open pages follow a change of it at once. The view
itself is dark until a page has painted (`BWebKitView::SetEmptyViewColor`).

On Windows (`windows/PageTools.cpp`) the setting is in Preferences › Browsing and
in the Summit menu's Page › Dark pages, with Dark page on this site below it. The
dark appearance is Windows' app mode. Ordinary and private windows have user
content of their own, so a private window's findings go with the last of them.
There are no Page Tweaks on Windows yet. A site that is turned dark by hand
although it was taken for dark gets their dark style there too, while Dark Pages
is on.

Checked on air/OS on 23 December 2026 with 20 sites in the dark appearance, on a
first visit and on a second. Six were dark by themselves and left alone
(example.com, GitHub, MDN, LWN, Haiku, OpenStreetMap). The other 14 (Wikipedia,
Hacker News, BBC, The Guardian, Stack Overflow, Python, kernel.org, arXiv, NASA,
W3C, Internet Archive, Debian, GNU, Rust) turned dark after the first load, and
none had a white page at the second visit, sampled about every 60 ms. The BBC's
light placeholder pictures show for half a second: pictures are left alone.
Scrolling Wikipedia, The Guardian and the BBC took the same time a frame with the
setting on and off (median 16 to 18 ms).

Checked in Summit for Linux on 22 December 2026 with 23 sites, the dark
appearance set through the inspector and the style put into the page: ten
had a dark version and were left alone (example.com, GitHub, MDN, YouTube, Steam, DuckDuckGo,
Discord, Lobsters, Haiku, Reddit), the others (Wikipedia, BBC, GOV.UK, Stack
Overflow, Python, Arch Linux, Debian, W3C, kernel.org, Hacker News, Rust,
Apple, The Guardian) were recognised as light, before and after the style.

Checked again on GNOME and KDE on 23 December 2026 with recordings of 23 sites,
in windows with software drawing, the screen sampled about every 20 ms: at the
second visit at most 4 % of the page was light at any time, except on apple.com
(77 %, pages made of background pictures, which keep their colours). nasa.gov
stayed dark in 20 later visits and python.org in 10. A first visit is light
until the page is recognised.

Checked on Windows 11 on 23 December 2026 with the same 20 sites, Dark Pages on
and off. On: at the second visit at most a seventh of the page was light at any
time, but for the BBC (37 %, its light placeholder pictures), The Guardian (36 %
for 78 ms) and OpenStreetMap (72 %, the map itself). Off: every site had its own
look. A full-screen video keeps its colours either way.

Checked in Summit for Android on 23 December 2026 with 20 sites: 13 light ones
(those above without GOV.UK, W3C and Rust, with CNN, Amazon and GNU) were
darkened with their dark parts as they are, seven dark ones left alone. In
recordings of the second visit none of the 13 was painted light first, except
for a site's security check page once. Scrolling Wikipedia and python.org took
as long per frame as with the setting off (median 16 ms, and 95 % under 25 ms
with it on, in the emulator, three rounds).

