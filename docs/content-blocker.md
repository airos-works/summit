# Built-in ad and tracker blocker (#318; #319-#321, #337, #341, #342, #636, #639)

Summit blocks trackers and ads by itself, without an extension, from the
first start, in normal and private windows, containers and web apps. It reads
the same filter lists as uBlock Origin and Brave (EasyList, EasyPrivacy,
uBlock Origin's own lists, Brave's list of CNAME trackers), turns them into
WebKit content rule lists (the format of Safari's content blockers) and has
the engine compile them once into a bytecode file that every web process
maps. Requests are matched in the web process before they leave it: there is
no extension and no round trip per request. What WebKit's format cannot say
(scriptlets, stand-ins, procedural and generic cosmetic filters, `$csp`)
rides in the compiled lists as notifications that Summit's engine acts on
(below, "In the engine").

## What the user sees

### The shield (#319)

A shield button in the address field, before the lock, shows how many of
the page's requests were stopped (blocked, served a harmless stand-in, or
stopped as cloaked trackers); a hollow shield when the site's shields are
down. Its panel shows:

- the site and **Shields for this site** (down: the blocker, cross-site
  cookie blocking, fingerprinting protection and cookie notice hiding are off
  for the site);
- what was stopped on the page, by site (registrable domain, most first) and
  why: the filter list ("Blocked by EasyPrivacy"), "Stand-in served", or
  "Cloaked tracker (alias of shop.tracker.example)"; cross-site cookies
  refused, HTTPS upgrades;
- "Cookie notice hidden" with **Show it on this site** (#337);
- under Advanced: the site's blocking level (default, Standard, Aggressive),
  cross-site cookies (withheld or kept), **Block scripts**, fingerprinting
  protection, **HTTPS only**, and **Forget this site's choices**.

Each change reloads the page. The choices are kept in `profile.json`
(`siteShields`, with `contentBlockingOff`, `crossSiteCookieSites` and
`fingerprintingOff`), and Preferences › Privacy lists the sites that have
any. A private window's choices last for its session only. The MCP tool
`page_protections` and `summitctl protections` give what the panel shows.

### Compatibility mode (#628)

For "this site doesn't work": **Compatibility mode for this site**, at the
top of the panel, turns off at once everything Summit and its extensions
change on the site, and remembers it (`compatibility` in the site's
`siteShields` entry):

- the blocker (nothing is blocked or counted, cosmetic filtering and cookie
  notice hiding included), as with the shields down;
- cross-site cookie blocking (the site's cross-site cookies are allowed);
- fingerprinting protection (no noise);
- the site's own user agent choice (the default one is sent) and its web
  font choice (fonts are allowed);
- **extensions**: no extension's content scripts are injected into the
  site's pages, `scripting.executeScript` / `tabs.executeScript` and host
  permissions are refused for them, and extensions' webRequest listeners
  and declarativeNetRequest rules do not see or change the site's requests
  (see [extensions.md](extensions.md#compatibility-mode-and-safe-mode)).

While it is on, the panel says that nothing is blocked and no extension
runs on the site, the toolbar shield shows as down, and the row offers
**Reset**, which turns it off: the site's own choices
(kept meanwhile) apply again. Other sites are not affected. A private
window's Compatibility mode lasts for its session and covers the
protections; extensions are turned off per site for the profile's windows
only (they run in private windows only when allowed there).

### Preferences › Privacy › Trackers and ads (#318, #320, #337)

- **Block trackers and ads**: Off, **Standard** (the default) or Aggressive.
  - *Standard*: the lists' network rules apply to third-party requests only
    (another site's scripts, images, frames, XHR/fetch, WebSockets, pings,
    media, fonts), so a site's own content is not blocked, as in Brave's
    Standard Shields; the exception is Brave's list of trackers behind the
    site's own names (#341), which applies to first-party requests too.
    Element hiding: the rules written for the site, and the lists' generic
    rules by Brave's first-party rule (an element a generic selector matches
    is hidden only if it loads or links to another site, or is empty).
  - *Aggressive*: the network rules apply to first-party requests too, and
    generic hiding also covers first-party content. Filter list exceptions
    still apply. For example, EasyList exempts some local addresses from
    generic hiding even with shields up.
  - *Off*: nothing is blocked in normal windows; extensions are not
    affected. Private and Tor windows still block at Standard (#463): at Off
    the lists are looked up, or compiled, when the first private or Tor
    window opens and are in use while one is open (#559; normal windows'
    pages leave every list off). The first private page may load unblocked
    while they are made. While the lists are in use, normal windows' loads
    the engine chooses no lists for (service workers, pages that are not web
    addresses) can meet them.
- **Hide cookie notices** (on by default, EasyList – Cookie Notices: notices
  are hidden, never answered), and the optional **Hide social media buttons
  and sign-in prompts**, **Hide newsletter and open-in-app pop-ups** and
  **Hide chat widgets** (#337).
- A status line (rules in use, when the lists were checked, what is being
  done), **Filter Lists…** and **Update Now**.
- **Filter Lists…** (#320): the lists with their rule counts, when each was
  updated, its version and licence, and a switch each; the catalogue (ads,
  privacy, security, cookie notices and annoyances, and some 40 regional
  lists); an address field with **Add**, and **Add from File…** (filter
  lists and hosts files); **My filters**, the user's own rules, with each line Summit does
  not apply and why ("procedural filter of an unknown kind", "regular
  expression WebKit cannot match"...). At the first start Summit offers the
  regional list for the system's language once.
- **Block Element…** (the page's context menu, #320): pick
  an element on the page, see the candidate selectors from the most specific
  to the most general with how many elements each matches, preview, and add
  the rule to My filters.
- Sites with choices of their own (from the shield panel), with Remove.
- About Summit names the lists' licences.

The privacy statistics on the start page and the Privacy Report (#342) are
described in [browser-privacy.md](browser-privacy.md).

When uBlock Origin is installed and enabled while the blocker is on, Summit
says once that both are on and offers to turn its own blocker off ("Turn Off
Summit's Blocker" / "Keep Both"). Both work together: a request either blocks.

### Click to load embeds (#469)

Preferences › Privacy › **Click to load embedded videos and posts** (on by
default, with the blocker) stops other sites' embedded YouTube and Vimeo
players and X/Twitter, Facebook, Instagram and TikTok posts and their embed
scripts, which otherwise tell those companies (with their cookies) which
pages the user reads, as Firefox's SmartBlock placeholders, DuckDuckGo's Click
to Load and Brave's social embed switches do. In their place a placeholder
names what it is and the site it would come from, with **Load** (this one;
a YouTube player then comes from `youtube-nocookie.com`) and **Always for
this site** (all of the site's embeds from now on; in a private window it
loads the page's embeds and saves nothing). The shield panel's Forget this site's choices forgets it. On Linux the same placeholder script runs in a
script world of Summit's own (`linux/common/Protections.cpp`), and on Android
too: wpeview's `WebPage.addWorldScript` registers the `summitEmbeds` handler
with a reply in that world (`ContentBlocker.attachEmbeds`,
`ContentBlockerJni.cpp`), and Settings › Trackers and Ads has the switch.

- Rules: `contentblocker::EmbedRules()`, the generated list `summit-embeds`
  (no file, no download) in the annoyance group: third-party frames and
  scripts of those players and posts; the allowed sites (`embedSites` in
  the blocker's `settings.json`) get `$domain=` exceptions, and a
  placeholder's Load an exception for that one frame address on that site
  until Summit quits (`AllowEmbedFrame`). The page's script waits for the
  browser's answer, which comes once the converted list is in the engine
  (`WaitForEmbedRules`), and only then gives the frame its address. (A
  marker in the frame's address would not do: WebKit matches the rules
  against the address without its fragment.)
- Placeholders: `kEmbedsScript` (`src/ui/PageScripts.cpp`), in the top
  document, in Summit's script world; it asks the browser (`summitEmbeds`)
  whether the page's embeds are stopped (blocker on, switch on, site not
  allowed, shields up) before it puts any placeholder up. Only clicks of the
  user load (`isTrusted`).

### Web fonts (#639)

Preferences › Privacy › **Web fonts** (Allow, the default, or Block other
sites' fonts) and the shield panel's **Web fonts** row (Default, Allow or
Block other sites' fonts, for the site shown) stop the fonts a page loads
from other sites: data saved on font-heavy pages, and fewer requests to font
hosts that see every page using them. Text then shows in the system's fonts,
and icons drawn with a font (Font Awesome, Material Icons) may show as boxes
or letters, which is why it is off by default. GNOME and KDE have the same
menu and row; Android has them in Settings › Trackers and ads and in the
shield's *Advanced* section (#694). The shield counts the stopped fonts
("Blocked by Summit – Web fonts").

- Rules: `contentblocker::FontRules()`, the generated list `summit-fonts`
  (no file, no download, not in the Filter Lists window) in the annoyance
  group, put in use only while some fonts are blocked
  (`ContentBlockerService::SetWebFonts`, from `webFonts` and
  `siteShields.<site>.webFonts` in `profile.json`). Blocking everywhere is
  `|http$font,third-party` (WebKit: `resource-type: font`,
  `load-type: third-party`) with `@@|http$font,domain=…` for the sites that
  allow them (an `if-domain` exception); blocking on some sites only is
  `|http$font,third-party,domain=a|b`. A change converts the annoyance group
  again (milliseconds) and applies from each page's next load.
- A site's own fonts are never blocked: at Standard the engine spares a
  site's own requests from every Summit list, and first-party fonts are part
  of a site's own content (Smashing Magazine's, from its own host, load
  either way).
- The rules are in the blocker's shared lists: private windows block the
  fonts the user blocks in normal windows (a private window's shield panel
  has no Web fonts row).
- Measured in the VM (air/OS, 17 December 2026; fresh profile per load, cold
  cache, Summit's own connections off, 30 seconds per load; `network` and
  `page_protections` MCP tools, Navigation Timing):
  - theguardian.com/international (fonts from `assets.guim.co.uk`): allowed,
    8 font responses of 194.7 KB in 1.93-1.95 MB (3 loads); blocked, none in
    1.754 MB (2 loads), 115-120 font requests stopped. Load event 2.8-3.4 s
    allowed, 2.6-3.3 s blocked: within the run-to-run spread.
  - nytimes.com (fonts from `g1.nyt.com`): allowed, 13 font responses of
    338 KB (the page's 33-41 MB is mostly video); blocked, none.
    DOMContentLoaded 6.4-7.5 s allowed (3 loads), 4.7-5.6 s blocked
    (2 loads); its load event did not come within 30 s either way. Its 450
    `@font-face` faces are asked for again each time its style sheets change,
    so 7 410 font requests were stopped on one load (a fixed number: the page
    then settles).

### Blocked page warning (#636)

A rule with `$document` (`$doc`) or `$all` blocks a whole page, which a
content rule list cannot do for the page a tab opens: uBlock Origin calls it
strict blocking, and most such rules are in uBlock filters – Badware risks
(fake download sites, scams, malware hosts) and the malware URL list. Summit
stops such a page before it is requested and shows the same warning as Safe
Browsing's in its place: **Dangerous Website Warning**, "*host* is on the
*list* list as dangerous" (for a security list; for EasyList's few ad-network
pages, **Blocked Page Warning**), with **Go Back** and **Visit This Site
Anyway**. Visiting anyway is remembered for the site (its host without
`www.`, as the shield's choices) with the profile (`pagesAllowed` in the
blocker's `settings.json`); in a private
or Tor window it lasts until the last private window closes (on air/OS the
site then passes in normal windows too while that session lasts: the
engine's check is not told which window asks). The shield
panel's Forget this site's choices forgets it. A frame of such a site is
stopped too (the page stays, its status line says why). The shield counts the
stopped page ("Dangerous page stopped (uBlock filters – Badware risks)").
Nothing is checked where the blocker is off: level Off in a normal window,
the site's blocker off or its shields down.

On Linux the first page of a new profile, or after an update, can load before the lists
are ready; it then gets no warning.

- Rules: `contentblocker::DocumentBlocks` (`src/core/ContentBlocker.cpp`),
  built with the host index from the texts of the lists in use and My
  filters (`ContentBlockerService::IndexLists`). Counted: blocking rules
  whose only options are `document`/`doc`/`all` (with `popup`, `important`,
  `subdocument`); a rule with `domain=`, `to=`, a party or another
  condition is left out, as are regular expressions. `@@` rules with
  `$document`/`$all` are exceptions and win over any list, My filters'
  included. Whole hosts (`||host^$doc`) are a sorted array of 64-bit host
  digests; other host-anchored patterns are keyed by host, or by host and
  first path segment when the pattern spells it out (the malware URL list's
  230 000 addresses are mostly on two hosts); a trigram filter and the
  pattern's longest literal skip most of them before the matcher runs.
- Lookup: `ContentBlockerService::PageBlockedBy(url, privateSession)`, any
  thread, no lock held during the match. On air/OS the engine's navigation
  check (`BWebKitSetNavigationCheck`, `SafeBrowsingService.cpp`'s
  `EngineCheck`) asks it after Safe Browsing and answers `blocked-page`; the
  window (`BrowserWindowSafeBrowsing.cpp`) asks again with the tab's session
  and site choices, and lets the page load when the blocker is off for that
  tab: the site passes the check for 30 seconds (`PassPageBriefly`), as the
  load may go on through redirects and HTTPS-First's upgrade and fallback,
  each checked again (a single address let through once looped between
  https and http). On Linux `Browser::stopBlockedPage` runs in
  the decide-policy handler after Safe Browsing and loads the warning page
  (`BlockedPageWarningPage`) as alternate HTML.
- Cost (host, `tests/ContentBlockerTests.cpp`, `docbench` over the real
  lists): Badware risks (3 185 hosts, 602 patterns) 2.6 µs a lookup;
  with the malware URL list too (229 000 patterns) 3.3 µs, built in 0.5 s
  on the blocker's thread; `PageBlockedBy` over the bundled default lists
  4.3 µs a navigation (`tests/ContentBlockerServiceTests.cpp`). The site's
  site (for the user's choices) is computed only for a page
  that matches.
- On Android (#694) `SafeBrowsing.stopNavigation` asks after Safe Browsing's
  lists (`ContentBlocker.pageBlock`) and shows the warning as a dialog over
  the page that was open. A private tab's *Visit This Site Anyway* lasts until
  the last private or Tor tab closes.

## How it works

| Part | Where |
| --- | --- |
| Filter list conversion (ABP/uBO syntax to content rule JSON), list catalogue, cache key, diff updates, the host index for "why" | `src/core/ContentBlocker.{h,cpp}` (shared with Android) |
| A page's protections (the shield's counts) | `src/core/PageProtections.{h,cpp}` (shared) |
| Lists built into Summit, scriptlets, stand-ins, Summit's scripts | `resources/content-blocker/` (README.md there), resources 1001-1014 in `Summit.rdef` |
| Updater, compile/apply, lists, My filters, switches | `src/core/ContentBlockerService.{h,cpp}` (shared with Android, #346); what is platform-specific (the engine calls, built-in texts, downloads, languages) is a `ContentBlockerPlatform`: `src/ui/ContentBlockerPlatformHaiku.{h,cpp}` on air/OS, `android/app/src/main/cpp/ContentBlockerJni.cpp` on Android |
| Preferences, Filter Lists window, licences | `src/ui/ContentBlockerPreferences.{h,cpp}`; Windows `windows/FilterLists.cpp`; Linux `linux/gnome/FilterLists.cpp` and `linux/kde/FilterLists.cpp`; the last three with the texts of `src/core/FilterListText.{h,cpp}` |
| Shield button and panel | `src/ui/ShieldPanel.{h,cpp}`, `src/ui/BrowserWindowShields.cpp` |
| Block Element… | `src/ui/BlockElementWindow.{h,cpp}`, `src/ui/BrowserWindowElementPicker.cpp`, `resources/content-blocker/picker.js`; Windows `windows/BlockElement.cpp`, with the rules and texts of `src/core/BlockElement.{h,cpp}` |
| Engine events | `src/ui/ProtectionEvents.{h,cpp}` |
| Settings | `profile.json`: `contentBlocking` (`off`/`standard`/`aggressive`), `contentBlockingOff` (sites), `siteShields`, `contentBlockingNoticeShown`; the profile's `ContentBlocker/settings.json` (lists on and off, lists added, switches, validators) and `my-filters.txt` |
| Engine API | `WebKitView.h`: `BWebKitCompileContentRuleList`, `BWebKitLookUpContentRuleList`, `BWebKitSetContentRuleLists`, `BWebKitRemoveContentRuleList`, `B_WEBKIT_CONTENT_RULE_LIST_READY`, `BWebKitSetCloakedTrackerHosts`, `B_WEBKIT_PROTECTION_EVENT`; per-site choices are `BWebKitContext::SetSitePermission` (`content-blocker` 0/1/2, `cookie-notices` 0, `annoyances` 0, `javascript` 0, `https-only` 1, `cross-site-cookies`, `fingerprinting`) |
| Engine side | `UIProcess/haiku/ContentBlockerHaiku.{h,cpp}` and `WebView.cpp`; `WebCore/contentextensions/SummitContentBlocker.{h,cpp}` and its hooks (`ContentExtensionsBackend.cpp`, `DocumentLoader`, `LocalFrame::injectUserScripts`, `ImageLoader`); `WebCore/platform/network/curl/CurlCloakedTrackersHaiku.{h,cpp}` |

### Conversion

`contentblocker::Convert()` reads the lists and writes content rule lists in
four groups, each a set of compiled lists that the engine turns on and off
per page: **summit** (ads, privacy, security, regional, added lists and My
filters), **summit-cname** (Brave's first-party CNAME trackers, #341),
**summit-cookies** (Hide cookie notices) and **summit-annoyances** (the other
switches). A group can also carry rules of Summit's own
(`contentblocker::SummitRules()`), converted with its lists while any of them
is on: what hiding leaves behind. A hidden cookie notice is never answered,
so a consent tool that stops the page scrolling while its notice is up never
lets go; for Fides (Ethyca: nytimes.com, Wirecutter, wetransfer.com...)
summit-cookies has `##body.fides-no-scroll:style(overflow-y: auto
!important)`. uBlock Origin's own cookie list answers these notices instead
(`trusted-click-element` on Reject all). Each group `P` has:

- **P-network-1, -2...** (parts of at most 60 000 blocks, each with every
  exception, since an exception only cancels rules of its own list; the
  `$important` blocks are in the last part): blocks for any site, then
  `$genericblock` page exceptions, then blocks for some sites (`$domain=`),
  then exceptions (`ignore-previous-rules`), then `$important` blocks, then
  page exceptions (`@@||site^$document`). Order matters: an
  `ignore-previous-rules` cancels the rules before it that match the same
  load, so a `$genericblock` exception spares the site's own rules.
  `$redirect=` and `$redirect-rule=` become `redirect` actions to the
  stand-in as a `data:` address (`$redirect-rule` marked
  `#summit-redirect-rule`, which the engine strips).
  The plain host blocks (`||host^`, alone or with `$third-party`: 95 000 of
  the default lists' 126 000 network rules) are not rules but a **host
  table** at the start of the first part: a `notify` rule that matches
  nothing carries the sorted 64-bit FNV-1a hashes of the hosts (as hex, for
  any request and for third-party ones), then two block rules with the
  trigger such a rule would have, whose address filters only match
  `summit-hosts:a` and `summit-hosts:3`. For a request whose host or one of
  its parent domains is in the table, the engine also runs the list on that
  address (`SummitHostTable` in `SummitContentBlocker.cpp`), so the block
  comes from a rule of the list with the request's type and party, before
  every exception, which still cancels it as it did the rule. The other
  rules for a host (`||ads.example/banner`, `||cdn.example^$script`,
  `@@||ok.example^`...: 16 000) keep their place, actions and conditions,
  but their address filter starts with `summit-h:` and the host's hash
  instead of the scheme and host; the table lists those hosts too (every
  part has them, as every part has the exceptions), and a request to one
  of them or to a subdomain is also run through the list as `summit-h:`,
  the hash and the address after the host. Rules without a host, or whose
  host has a wildcard or no end (`/ads/banner.gif`, `||cdn-ads.*/vast^`:
  6 300), are filed by a **word** they hold whole, as uBlock Origin files
  them: a run of letters, digits and `%` with something else, a separator
  or the end of the address on each side, so that every address the rule
  matches has it as one of its own words. It is the rule's longest word
  that is not a common one (`www`, `js`, `consent`, `google`...;
  `CommonAddressWord`). The table's fourth field lists those words' hashes;
  the rule's address filter starts with `~t:`, the word's hash and `:`
  before the address it had; and the engine runs a request through the
  list as that, once for each word of its address in the table (1.5 times
  a request on news sites). Only some 700 rules (with no word, or common
  words alone, or a regular expression) are still tested against every
  address. The table is searched where it is, in the compiled list's
  shared memory, and what it says for a host is remembered for the last
  512 hosts. WebKit's compiler (`ContentExtensionCompiler.cpp`) builds the
  `^summit-` filters apart and writes their DFAs after all the others, and
  those host lookups run only them (`interpretSummitURLFilters`): the rest
  of the list would only scan the `summit-h:` address for what the
  request's own address already gave. The `^~` filters, the rules routed by
  a word, come after those, and only the word lookups run them
  (`interpretSummitTokenURLFilters`). On x86, over 3 341 addresses from
  ten news sites, every request matched the same rules as before, and the
  network list took 60 µs a request instead of 208, in 93 DFAs instead of
  162 and 10.8 MB of compiled list instead of 18.4. On the POCO: about 120
  µs a request instead of 270, and 17.3 MB compiled in 19 s instead of 25.6
  MB in 21.5 s. It also combines small DFAs until
  they have 2 000 nodes (WebKit's 100; 3 000 for the `^summit-` ones): each
  filter with a quantifier in it (`/ads/*.gif`) makes a DFA of its own, the
  interpreter runs every DFA for every address, and the network list had
  746 of them; 142 before the word table, 89 with it. From 500 to 2 000 took the POCO from about 340 to
  270 µs a request in the network list, for 25.6 MB of compiled list
  instead of 19.8 and 21.5 s to compile it instead of 13.5 (when it
  changes, in the background).
  On air/OS (X399, the same engine with 500 and 2 000, `SUMMIT_BLOCKER_TRACE=1`,
  eight sites loaded twice): 203 DFAs to 153, 225 to 176 µs a request,
  19.6 to 25.3 MB, compiled in 7.1 s instead of 4.6. In those builds the
  interpreter (`DFABytecodeInterpreter::interpret`, changed for the hiding
  lists' root actions) no longer matches the PGO profile of 6 December and is
  compiled without it: with the profiled interpreter of the build before,
  the network list took 78-80 µs a request, so the profile is to be
  retrained (`performance.md`, PGO).
- **How many rules one filter may have**: WebKit's compiler counts the rules
  one address filter leads to in 16 bits and ends the program beyond that
  (`addUniversalActionsToDFA`). A hiding rule for a site has the filter `.*`
  and its site as a condition; every list on makes 100 000 of them (the
  default lists 15 700). From 32 500 on (`kMaxEverywhereRules`), such a rule
  goes by `summit-h:` and its site's hash instead, as those for site entities
  do: for the documents of that site, in frames too. What is still above
  65 000, or above the 150 000 rules of a list, is left out and counted as
  "too-many": hiding rules only, never an exception.
- **P-hiding**: element hiding (`css-display-none`) for sites, `$generichide`
  and `$elemhide` page exceptions; and as `notify` actions on document loads:
  scriptlets (`##+js(...)`), procedural filters (`:has-text()`, `:upward()`,
  `:matches-css()`, `:remove()`, `:style()`...), `:style()` rules and the
  marker of Standard's generic hiding. Its first rule, which matches
  nothing, carries the group's library: the scriptlets its rules use, the
  procedural engine, `generic.js` and the generic selectors by class and id.
  Each web process reads it on a thread of its own, from its first document
  request that needs it to that document's start (`SummitLibrary::waitUntilReady`):
  on the POCO, 10 to 20 ms a list that the main thread spent at the start of
  each navigation to a new web process. With the host table, the sites of
  its scriptlets, procedural filters and styles (12 000 rules) and of its
  rules for site entities are `summit-h:` and the site's hash, and the
  list's second rule is its table of them (`summit:hosts:||` and the
  hashes), which the engine reads after the library. An entity
  (`example.*`, `news.example.*`) is the hash of its name and `.*`, which
  the engine looks up for every run of labels of the host that something
  follows. As addresses they made their own small DFAs, the entities' most
  (`[^/:]+` after the name), 308 in the list, which every document load
  went through (3 ms on the POCO, 11 ms for a web process's first).
  On air/OS (X399, 13 December 2026, fresh profiles): `summit-hiding`
  compiled in 2.7 s and 11.2 MB instead of 4.8 s and 20.7 MB (2.9 s and
  12.8 MB with the 2 000-node DFAs), the cookie notice list in 2.9 s and
  12.0 MB instead of 3.3 s and 14.4 MB, and the main list cost 1.1-1.2 ms
  a document instead of 1.4-1.6 ms (5 DFAs instead of 308). The same at
  Standard and Aggressive, in normal and private windows: `www.google.*`'s
  `rwt` scriptlet and hiding rules on www.google.com, .co.uk and .com.au
  and not on news.google.com, scholar.google.com or Wikipedia;
  www.youtube.com's and bbc.com's site scriptlets; smh.com.au's `:style()`
  rules, site hiding and `:has()` rule.
- **P-aggressive**: generic procedural filters; off at Standard. Its
  generic selectors that start with a class or an id are P-hiding's lookup,
  which the engine takes at Aggressive as hiding what they match whoever's
  content it is (`SummitDocumentRequests::add`, `Options::aggressiveByLookup`).
  As 13 000 `css-display-none` rules, one style sheet shared by every page,
  every new style resolver and every style sheet a page added collected
  their features again: on the POCO (Helio G85, five news sites) style
  feature collection took 1.33 s at Aggressive against 0.23 s at Standard,
  and 0.25 s with the lookup; `Document::resolveStyle` 12.6 s, 3.4 s and
  4.2 s. On air/OS too (converter version 9, so cached lists are
  converted again): on the X399 at Aggressive the list of 14 407 rules
  (2.0 MB, compiled in 0.47 s) is gone, and adding and removing a style
  sheet on example.com took 3.4-4.0 ms a pair with the rules and
  0.5-0.6 ms with the lookup, as at Standard. smh.com.au, normal and
  private windows, rules and lookup alike: ten first-party elements
  with EasyList generic classes and ids (long text, the site's own
  links, two added after load) hidden, a control shown, the site's
  seven generic-listed elements and its site rules' elements hidden; at
  Standard the first-party ones shown and one holding a third-party
  link hidden.
- **P-csp**: `$csp=` rules as `modify-headers` actions (a response's
  Content-Security-Policy), which the engine adds to the document's policy.

An exception only cancels rules of its own content rule list, but in uBlock
Origin and Brave, which make one engine of all their lists, a page-wide
exception of one list applies to every list. So the main group's page
exceptions (`$document`, `$elemhide`, `$generichide`, `$genericblock`, My
filters' among them; `contentblocker::PageExceptions()`) are converted with
each other group as one more list of its own: EasyList's
`@@||browserbench.org^$generichide` turns the cookie notice list's generic
hiding off there too.

What is converted: `||host^`, `|`, `^`, `*` and plain patterns; the regular
expressions WebKit's URL filter parser accepts (no alternation, counted
repetition, lookaround or `\b`; `\d` and `\w` become classes);
`$third-party`, `$first-party` and their aliases, every request type (a rule
without types applies to every request but the page itself and pop-ups, as in
Adblock Plus); `$domain=` (`if-domain`/`unless-domain`; entities such as
`google.*` are written out for network rules and become per-document rules
for hiding); `$match-case`, `$important`, `$badfilter`, `@@` exceptions;
`$redirect`, `$redirect-rule`, `$csp`; `##`/`#@#` element hiding, `##+js`
scriptlets (uBlock Origin's trusted ones only from uBlock Origin's own lists
and My filters), procedural filters; uBlock Origin's `!#if` blocks;
hosts-file lines.

What is left out and counted (`content_blocker` MCP tool, log, and per line
for My filters): HTML filters (`##^`), `$removeparam` (#324), `$header`,
`$replace`, `$urlskip`, `$denyallow`, `$to`, `$method`, `$document` blocks,
`$popunder`, regular expressions WebKit cannot match, and a block of
everything (`*$third-party`). With the default lists that is about 5 300 of
230 000 lines, mostly `$document` blocks (badware) and `$removeparam`. The
`$document` blocks are applied by the blocked page warning instead (#636,
above), not by the content rule lists.

One rule WebKit cannot parse fails the whole list, so the converter only
writes regular expressions it built itself or checked against WebKit's
subset; `tests/ContentBlockerTests.cpp` compiles every generated expression of
the real lists and checks the JSON shape. A list that fails to compile all the
same leaves the lists compiled before in use.

### In the engine (#321, #337)

WebKit's content rule lists only block, hide with CSS, upgrade, redirect and
modify headers. `SummitContentBlocker.cpp` adds the rest for lists whose
identifier starts with `summit-` (other lists, such as extensions'
declarativeNetRequest, are untouched):

- **Standard or Aggressive per page.** The main frame's navigation leaves the
  `-aggressive` lists off at Standard and adds the marker
  `summit-level-standard` to the lists it leaves off; WebCore then spares
  first-party requests (same registrable domain as the page) from every
  Summit list but `summit-cname-*`, and requests to the page's own host
  from those too. It does not even run the spared lists for them (their
  automata for every image of a page were 15 % of Speedometer's NewsSite
  suites); document loads still run them, for their `notify` actions.
  Levels and sites change per page with no recompiling.
- **Document start.** On a document load the lists' `notify` actions are
  collected on its `DocumentLoader` and run when the document starts, before
  any of the page's scripts: scriptlets in the page's world (or Summit's
  isolated world, as each asks), procedural filters and generic hiding in
  the isolated world, `:style()` rules as user style sheets. Site-specific
  hiding comes from WebKit's own sheets, applied before the first paint.
- **Generic hiding at Standard** (`generic.js`): the classes and ids on the
  page are looked up in the library's map, so only selectors that can match
  are tried; a match is hidden if it (or what it contains) loads or links to
  another site, kept if it loads the page's own site, otherwise hidden unless
  it has real text (shown again if it fills with the page's own content).
  New elements are looked at once per frame (a `MutationObserver`).
- **Generic cookie notice and annoyance hiding** (lists whose point it is,
  at every level): their selectors that start with a class or id are looked
  up by the same `generic.js` and hidden whoever's content they match.
  `generic.js` hands those the page's classes and ids call for to the
  engine, which adds them to a style sheet of the document
  (`summit-cookies-generic`, `summit-annoyances-generic`) and restyles only
  the elements they match. As plain style rules for every page, the cookie
  list's 15 000 such selectors made every style resolver of a page a few
  milliseconds slower to build (Speedometer's charts and dashboard suites
  build many: +20 %).
- **What generic hiding costs.** `generic.js`'s `MutationObserver` over the
  whole document makes every DOM change dearer: WebCore keeps mutation
  records and transient registrations for it, and the isolated world wraps
  every added node. Forced on for Speedometer's TodoMVC suites (which only
  change the DOM) it costs 40-60 % there, as Brave's cosmetic filtering
  script (the same kind of observer) would. EasyList excepts
  browserbench.org from generic hiding (`$generichide`), as uBlock Origin
  and Brave honour; a native watch of class and id tokens would take the
  observer away (#351).
- **Stand-ins.** A Summit `$redirect` wins over blocking (as in uBlock
  Origin); a `$redirect-rule` only replaces a request something blocks.
  The page gets an answer without an error (an empty text, script or
  picture), so that it doesn't break, and nothing goes out. The lists do
  this for every page's `fetch()` to doubleclick.net, for example. A test
  can therefore not tell from the page whether a request was sent; it has
  to look at the server.
- **$csp.** The policies are added to the document's response as
  Content-Security-Policy headers.
- **Collapsing.** A frame or image Summit's lists blocked is given
  `display: none`, so no empty box is left.
- **Events.** Each blocked, redirected or cloaked request, refused cross-site
  cookies, an HTTPS upgrade and a hidden cookie notice reach the
  application as `B_WEBKIT_PROTECTION_EVENT` (from
  `contentRuleListNotification`, which the web process sends for every
  request a list acted on, with the request's type added as a
  `summit:type:` notification; cloaked requests and refused cookies come
  from the network process, `NetworkProcessProxy::ProtectionEventHaiku`).
- **Cookie notices.** Two seconds after the main frame's load, when the
  cookie notice lists are on, the engine looks whether their rules hide an
  element of the page (by the classes and ids of the page's elements); if so
  the panel says "Cookie notice hidden". It says so too when a cookie notice
  list blocked a request of the page (most notices come from a consent
  platform's script, cookielaw.org, privacy-center.org, ketchcdn.com: blocked,
  the notice never shows).

### CNAME uncloaking (#341)

Some trackers hide behind a name of the site: `metrics.shop.example` is an
alias (CNAME) of `shop.tracker.example`, so lists that block the tracker's
host miss it and cookie rules take it for the site. Summit's network process
looks up each request's host with its canonical name (`getaddrinfo` with
`AI_CANONNAME`: the end of the alias chain) on a small pool of threads,
started with the request, beside libcurl's own lookup, and keeps the answer
ten minutes (failures 30 s, at most 4096 hosts). A request whose canonical
name is one of the tracker hosts the application gave
(`BWebKitSetCloakedTrackerHosts`: the hosts of the blocker's `||host^` rules,
about 98 000 with the default lists), or under one, on another site than the
host, is taken (as in Brave) for a request to the tracker from another site
and stopped before it is sent: at once when the answer is known, otherwise
when libcurl has connected (for https, after the TLS handshake) and is about
to send it (a prerequest callback, which waits up to 150 ms for the lookup;
it is almost always done by then, since it started first). That includes
aliases the lists name themselves (EasyPrivacy names many, such as
`ea.greenweez.com`, an alias of `et1.eulerian.net`): Standard spares them in
the web process as the site's own requests, and only the canonical name
shows them for a third party's. The panel shows it as a cloaked tracker with
both names. Top documents and
preconnects are not checked; nor are pages whose blocker is off (the UI
process tells the network process per page), nor any request when a proxy
resolves names (#330).

With secure DNS (DoH) on, the system's resolver would leak the name and may
answer differently, so the canonical name comes from the DoH server itself
(#353): `CurlNetworkSettingsHaiku::canonicalNameOverSecureDNSHaiku` posts a
DNS query (type A, RFC 8484 wire format) to the session's DoH address through
the same bootstrap addresses and proxy as libcurl's own DoH, and follows the
CNAME records of the answer (compressed names, up to 16 aliases). In
Automatic mode a failed DoH query falls back to the system's resolver, as the
load does; with a chosen provider it does not (the request is then not
checked, as before #353).

Cookies set by a response from a name of the page's site that is an alias
of another site's host last at most 7 days (`Max-Age=604800` added when they
would last longer), as Safari's ITP caps them.

### CNAME uncloaking on libsoup (Linux, Android; #484)

The same rule and the same tracker hosts (the platform's
`SetCloakedTrackerHosts`: `webkit_summit_content_blocker_set_cloaked_tracker_hosts`,
sent to every network process). The aliases come from the network process's
own resolver (`NetworkProcess/soup/SummitSecureDNSSoup.cpp`), so they cost no
question of their own: with secure DNS the provider's CNAME chain, which it
keeps anyway; with the system's resolver, the
resolver asks `getaddrinfo` with `AI_CANONNAME` in place of GIO's own lookup
(the same A/AAAA question; the canonical name comes with the answer),
kept ten minutes. It does so before it has the tracker hosts too: libsoup keeps
an address for a minute, and the alias would stay unknown as long (#865). `NetworkDataTaskSoup` checks aliases in the request's
DNS partition when the request starts and again when its name resolves
(`G_SOCKET_CLIENT_RESOLVED`). The certificate transparency preconnection
can receive the only resolution event. It checks the alias before TLS,
and each waiting request checks again under its own page's policy.
The final check runs before writing to a reused connection.
A stopped request fails as blocked by the content blocker. The shield
and Privacy Report count a “cloaked” event under the tracker's name.
The check excludes top documents, speculative preconnections, pages
with blocking off and names a proxy resolves. The hosts
travel and are kept as sorted 64-bit hashes of their names: the network
process holds 0.3-1 MB more with the 96,000 hosts of the default lists (as
names, 6.5 MB). The app finds the hosts in the lists' texts (BlockedHosts,
65-95 ms on the .93 server) once per set of lists, on the blocker's own
thread, and on these ports only once the first page's load has started
(`TrackerHostsAfterFirstLoad`, `ContentBlockerService::PageLoadStarted`
from the load's start). On a cold profile it sends the hosts while WebKit
compiles the filters. The first page's requests to other hosts than its own
wait for them in the network process (#865, `TrackerHostsFollow`,
`webkit_summit_content_blocker_cloaked_tracker_hosts_follow`), until two seconds
after the page wanted to load at most: on Linux the same two seconds in which it
waits for the lists (#858). After that they are sent, and the check applies to
the next ones once the hosts arrive.

On Linux the lookup leaves `AI_ADDRCONFIG` out while the computer has no network
address besides loopback: glibc then finds nothing for one address family, not
even names in `/etc/hosts`, and local sites did not open offline (#859).

For a same-site subresource with a cross-site alias, a response cookie
lasting more than seven days gets a seven-day Max-Age before the cookie
jar reads it. This also covers unlisted aliases. Shorter lifetimes,
session cookies, deletions and other attributes are preserved. The
Linux and Android builds store expiry as signed 64-bit seconds so an
uncapped date beyond January 2038 survives the database write.

The local fixture in `linux/tests/dns-privacy.py` checks simultaneous and
cached requests to a two-hop tracker alias. On GNOME, KDE and the Android
API 36 emulator the three requests made one DNS lookup, zero TLS handshakes
and zero HTTP requests to the tracker. The fixture also checks stored
lifetimes and cookie flags against a same-site alias.

Cost (12 December 2026, 10 news pages, fresh processes, rounds alternating
on and off, system resolver, container on the .93 server; 3 rounds with the
names kept, 2 with the hashes): no extra DNS questions (port 53: 398-421
off, 385-389 on, fewer because stopped requests open no connection), the
network process's CPU 15.3-18.3 s off and 14.8-16.7 s on, page load times
within noise (sum 20.3-34.9 s off, 17.8-28.0 s on); 10-12 cloaked trackers
stopped per run (AT Internet behind `a1.api.bbc.com`, Criteo, Bounce
Exchange, Proximic). The check itself is a hash lookup per label of the
canonical names, and only when a name has been resolved. In the app (GNOME
and KDE) a hosts-file alias of a 2o7.net name on a page is stopped before its
request and counted in the Privacy Report under 2o7.net.

Brave's own list of known cloaked first-party names
(`brave-firstparty-cname.txt`) is a default list: those names are blocked
by the lists at once, at Standard too.

### Compiling and applying

`ContentBlockerService` keeps its state in the profile's `ContentBlocker`
folder: `settings.json` (what was compiled from what, list validators, the
user's list choices), `Lists/` (downloaded lists), `my-filters.txt` and
`Store/` (the compiled lists, `API::ContentRuleListStore`). At start it looks
the compiled lists up (milliseconds) and applies them before the first page
loads; it converts and compiles a group again only when its key
(`ConversionKey`: list texts, resources, converter version) changed. The
network lists have no CSS selectors, so the engine parses them off its main
thread (`CSSSelectorsAllowed::No`). The hiding lists' selectors have to be
checked with WebCore's CSS parser, which runs only on the main thread, and
WebKit parsed such a list whole there: 215 + 100 ms for the 28 600 rules of
`summit-hiding` on the Android emulator, 190-258 ms on the Find N2, felt
as a late tap (#403). Now
(`USE(SUMMIT)`, `APIContentRuleListStore.cpp`) the JSON is parsed and its
distinct selectors gathered on the store's work queue, the main thread only
checks the selectors, a few milliseconds at a time between other work, and
the rules are made on the work queue with the invalid ones left out
(`parseRuleList(array, invalidSelectors)` in `ContentExtensionParser.cpp`).
The compiled lists are byte for byte the same. The longest stretch of the
UI thread while `summit-hiding` was parsed fell from 345 ms to 53-61 ms on
the emulator (slices of at most 4 ms, input handled between them) and from
190-258 ms to 27-45 ms on the Find N2 (slices of at most 5.4 ms).
`SUMMIT_TRACE_CONTENT_RULE_LISTS=1` logs each such list (rules, selectors
checked, the longest main-thread slice, the parse time);
`SUMMIT_CONTENT_RULE_LISTS_ON_MAIN_THREAD=1` parses the old way, to compare.

WebKit parses and compiles a list whole in the browser's process. The
default lists as one network list took 380 MB more at the peak (X399), as
two parts 230 MB, for 11 % more compiled rules. The memory freed after a
compile stays with mimalloc (WebKit's allocator) until something asks it
again, and the compiling thread is idle by then: 240 MB stayed in the
browser's process (300 MB on the Pi). `ContentBlockerHaiku` does not keep
the store between operations (its work queue's thread ends) and calls
`WTF::releaseFastMallocFreeMemory()` three seconds after a compile, which
brings the browser's process back to where it started (+7 MB).

`ContentBlockerHaiku` adds the active lists to every page's
`WebUserContentControllerProxy` when the page is created (before it loads)
and to every live page when they change, and to each process pool's
controller for service workers. Pages of extensions are left alone. The lists
reach the network process too, which applies them to pings and beacons.

A site's choices: the main-frame navigation's website policies disable
Summit's lists by identifier (`ContentExtensionEnablement`): all of them when
the blocker is off for the site, the `-aggressive` ones at Standard, the
cookie notice and annoyance groups where the user shows them. Extensions'
lists are left alone.

### Lists that need too much memory (#1000)

Preparing the lists takes memory, about 9 times the size of their text in the
browser's process: 650 MB more at the peak for all 74 MB of the catalogue
(Android emulator with 4 GB, 25 December 2026). The lists are converted once
and the parts then compiled one after the other; the peak comes with the
hiding rules.

- **What the device can give**: `ContentBlockerPlatform::LargestListText` says
  how much text a group's lists may have together. On Android it follows from
  the device's memory, of which a quarter may go into it; the other platforms
  have no limit. The lists that are on from the start are always in; then come
  the user's own, then the others in the catalogue's order, as long as they fit.
- **What was tried before**: `settings.json` holds an `attempt` while a group is
  prepared. If the next start finds it, Summit ended meanwhile: two thirds of
  that text are then the limit (`textLimits`). Lists that are on from the start
  get one more try (`triedKeys`), after that none until one of them changes
  (`failedKeys`). An end that Android puts down to the person or an update does
  not count. The same limits follow when the engine refuses a list.
- **What stays**: a group's new lists have other names than those in use
  (`summit-network-1`, then `summit-b-network-1`, then the first again), which go
  only when all the new ones are complete.
- **What the user sees**: Filter Lists says "Not in use" and why beside each list
  that is left out. Turning such a list off and on tries again.

### Lists compiled ahead (#599, #747)

Compiling the default lists took 24 to 30 s on the server below, and a new
profile's pages loaded unprotected meanwhile (on Windows they waited). So the
packages carry the default lists compiled:

- `linux/tools/PrepareLists.cpp` runs the shared service with the Linux engine
  on `resources/content-blocker` and writes the groups' keys and the compiled
  lists. `ContentBlockerService::FinishPrepared` drops the copy of the source
  JSON that the engine keeps in each file and does not read (a third). The
  same input gives the same bytes. The engine's file format is the same on
  every platform Summit has (64-bit, little-endian).
- Linux: `tools/linux/prepare-lists.sh` in CI; the packages for both
  architectures have them in `/opt/summit/share/summit/content-blocker`, and the
  release carries them as `summit-content-blocker-lists.tar.xz`.
- Android, air/OS, Haiku and Windows take that archive when they are packaged
  (`tools/fetch-prepared-lists.sh`: checked against the release's signed
  SHA256SUMS). Without it the package is made all the same.
- Windows (#802): `tools/windows/ci-build.sh` puts them beside the browser's
  other files. Six of the archive's seven lists are byte for byte what Setup
  compiled on Windows with the same resources. The seventh is *Click to load
  embeds*, which Windows does not have: a new profile leaves out a group that no
  list of its own belongs to. Setup still compiles them itself
  (`--prepare-blocker`) if a package came without.

A new profile gets copies (`ContentBlockerPlatform::InstallPrepared`), on
Windows hard links to Setup's files where the disk allows it: writing 44 MB held
up the first page on a slow disk (#797). A list is only ever replaced by a new
file of its name, never written in place, and an old version's folder can go
while a profile still uses the lists that came from it. Lists of
an older commit are used at once and compiled again in the background ten
seconds later, as after any change of the lists; a file the engine refuses is
compiled as before. The engine looks at the header only, so `FinishPrepared`
puts a hash of each file (64-bit FNV-1a) into the settings beside them. A new
profile compares them six seconds after its start and compiles a damaged group
again: with a zeroed body every page's process crashed, with 4 KB changed rules
were missing without a word (#802). Before the first page the comparison would
have read 45 MB, 1.4 s and more on Windows. On Windows pages wait for that for up to a minute, and if
the lists are still not ready then, or could not be made, a bar in every tab
says that pages load without protection until they are.

On Linux the first pages after the start wait as well (#858,
`Browser::holdForLists` in `linux/common/Browser.cpp`), for two seconds at most:
then they load without the lists and Summit's log says so. That is enough for
lists that are compiled already, the package's or the profile's. The user's own
filters are not waited for while they are compiled again. Nothing waits when the blocker is
off, on a site whose shield is off, or once the first pages have gone ahead:
a tab opened later never does.

Measured with GNOME and KDE in containers on a busy build server (24 December
2026), first starts after an update with the copying slowed to 0.6 to 5 s and
only those starts in which the page's other requests arrived: before, 4 to 30
requests to an ad host got through in 15 of 16 starts. Now none did in the 9
starts whose lists came within the limit, and 10 to 32 in the 3 where they came
later. At normal speed the wait was over 0.1 s in 4 of 26 first starts with warm
files and in none of 25 ordinary starts, and the time to the first page did not
change beyond the noise, with warm and with cold files.

A profile none of whose compiled lists can be used, as after an update that
changes their format or folder, gets the copies too, without the groups whose
lists the user has turned off. The user's own filters and added lists are not
in them. They are compiled first, by themselves (`summit-own`), before pages
load, and block beside the copies while the profile's lists are compiled from
their sources; then that list goes (#903). Until then an exception among them
does not reach the copies: a compiled list's exceptions are its own. On Linux the compiled lists are in the profile's
`content-blocker/Compiled` (`ContentBlockerPlatform::StoreName`), and an older
version's `Store` is removed 30 seconds after the start; going back to that
version compiles the lists again.

On Linux pages use the compiled lists' files themselves, not a copy in shared
memory. The network process opens them, because its sandbox has their folder
read-only (`SUMMIT_NETWORK_PROCESS_READ_ONLY_PATHS`), and the browser checks what
it gets. Pages get a copy as before when there is no answer within a second or
the sandbox is off. `SUMMIT_TRACE_CONTENT_RULE_LISTS=1` says which it was for
each list.

Cost: 44 MB installed, 14 MB of download. Measured on Linux (GNOME, software
rendering, a busy build server, 22 December 2026, 8 new profiles each, a page
that asks an ad host every 100 ms from its start): without them a median of 302
requests got through in 30 s and none was blocked; with them none got through in
7 runs and 12 in one. The copies took 29 to 113 ms. The time to the first page
did not change beyond the noise: Linux never held it.

On Windows (a virtual machine on the same server, 23 December 2026, three
installations each, in turns) Setup took 41, 70 and 80 s with the lists in the
package and 88, 100 and 140 s when it compiled them. The installer grew from 88.0
to 102.3 MB.

The same day in virtual machines, 5 new profiles each: on air/OS (x86_64) the
blocker was ready a median of 0.8 s after the start instead of 40 s, and an ad
script on the first page was blocked in 5 of 5 runs instead of none; the time
to the first page did not change (1.9 and 2.0 s). On Windows 11, which holds
the first page until the lists are ready, the page appeared after 2.1 to 3.9 s
instead of 29 to 37 s. In an Android emulator
the first page came after a median of 2.8 s instead of 5.4 s (5 new profiles
each), and blocking was ready after about 2 s instead of 21 to 34 s.

With CI's packages themselves on air/OS (x86_64, a virtual machine, 23 December
2026, 5 new profiles each, a page that asks an ad host every 100 ms for 30 s):
none of the ad requests got through in any run; with the same package and its
lists blocked a median of 212 did, until 24 s after the start, and with the
package of the day before 200. The copies took 191 to 224 ms. The page was asked for after a
median of 1.22 s with the lists and 1.23 s without, and painted after 1.41
and 1.31 s.

### Updates

Each list is checked when its `! Expires:` says (EasyList: 4 days; at least
every 4 hours, at most fortnightly), never on the start's path (the first
check waits ten minutes; the compiled lists apply meanwhile), with
`If-None-Match`/`If-Modified-Since`, without cookies (curl, outside any
page). uBlock Origin's lists are fetched as differential updates when they
offer them (`! Diff-Path:`, RCS patches checked against the patch's SHA-1),
falling back to the whole list. A download that does not look like a filter
list (an error page, a truncated file) or fails is not used; the list Summit
has stays, and Filter Lists shows the error. Update Now checks all of them.

## On Android (#346)

Summit for Android has the same blocker: the same lists, converter, updater,
groups, levels, switches, My filters and shields, from the same shared code
(`src/core/ContentBlockerService.cpp` and `ContentBlocker.cpp`), and the same
WebCore side (`SummitContentBlocker.cpp`, `USE(SUMMIT)`). What differs:

- **The engine's side of the UI process** is
  `WebKit/Platform/summit/SummitContentBlockerWPE.{h,cpp}` (WPE), as
  `ContentBlockerHaiku.cpp` and the blocker's part of `WebView.cpp` on
  air/OS: it compiles and looks up lists in the store, adds the active lists
  to every page's user content controller when the page is made (not to
  extensions' pages) and to the process pools' service workers, gives each
  main-frame navigation the lists the site leaves off
  (`WebKitNavigationClient.cpp` and `WebKitPolicyDecision.cpp` add them to
  the decision's website policies), and passes what the lists did on a page
  (`contentRuleListNotification`, HTTPS upgrades) to the application. The
  application calls it through `webkit_summit_content_blocker_*`
  (`dlsym` from libsummit, as the extensions' calls).
- **Each network session has its own site choices** (#558), as air/OS
  keeps them per context: `webkit_summit_content_blocker_set_session_site_policy
  (session, policy, site, value)`. Linux (`Protections.cpp`) and Android
  (`ContentBlocker.kt`) give the normal session the level and the profile's
  choices, and private and Tor sessions the level and only the choices that
  raise protection (Aggressive); the engine still takes nothing lower than
  the session's default, and at least Standard, for an ephemeral session's
  pages (#463). The lookup is once per main-frame navigation, a hash lookup
  per domain level without building strings. The older
  `webkit_summit_content_blocker_set_site_policy` (one table for sessions
  without their own) still works.
- **Lists reach the web processes** as their compiled files, mapped and
  passed by descriptor. WPE's Android `SharedMemory::createHandle` made each
  handle read-only with `ASharedMemory_setProt`, an ashmem ioctl that SELinux
  denies on an app's files, so no list reached a page (the store compiled
  and looked them up, and nothing was blocked). `SharedMemoryAndroid.cpp`
  (`USE(SUMMIT)`) now gives a mapped file to the other process opened again
  read-only (`/proc/self/fd`), and ashmem as before.
- **WebDriver sessions** have no blocker, as Safari's automation windows:
  air/OS does not start it with `--automation`; on Android, WPT runs
  through the debug `AutomationActivity`, which never starts it.
- **The application's platform** is `android/app/src/main/cpp/ContentBlockerJni.cpp`:
  the built-in lists, scriptlets and scripts are assets of the APK
  (`content-blocker/`, copied from `resources/content-blocker` by the
  Gradle task `contentBlockerAssets`), downloads go through libcurl with
  Android's certificates, the languages are the system's (regional lists),
  and a page's counts are kept in the shared `PageProtections`. The state is
  in the app's `files/profile/ContentBlocker` (settings, downloaded lists,
  My filters, the compiled store). `SUMMIT_CONTENT_BLOCKER=0` (in
  `files/summit.env` of a debug build) turns it off.
- **The UI** (`android/.../browser/ContentBlocker.kt`, `ui/ShieldSheet.kt`,
  `ui/SettingsScreen.kt`): a shield in the address field with the number of
  requests stopped on the page (hollow when the site's shields are down);
  tapping it opens the panel (the site, Shields for this site, what was
  stopped by site and why, Show cookie notices on this site, the site's
  blocking level, Forget); Settings › Trackers and Ads has the level, the four
  switches, the lists' state, Update Now, Filter Lists (switches, lists added
  by address, My filters with the lines Summit does not apply) and the sites
  with choices of their own. The profile's settings are air/OS's
  (`contentBlocking`, `siteShields`).
- **Block Element…** (#547) is under the ⋮ menu's **More** on a loaded web
  page in a normal tab with blocking enabled. Tap an element to see
  the proposed rule and match count. **Wider** selects its parent and
  **Narrower** steps back down. Use **Preview** to try hiding the matches,
  **Pick again** to start over or **Cancel** to leave the page unchanged.
  **Block** saves a site rule in **My Filters** and hides the matches on
  the current page immediately. Summit recompiles the lists in the
  background. Reloading before that finishes can briefly bring the
  element back. If saving fails, the picker stays open so you can retry.
  To remove a rule, edit My Filters
  under Settings › Trackers and Ads › Filter Lists, then reload the page.
- **CNAME uncloaking on Android and Linux** (#484, the libsoup ports; see
  "CNAME uncloaking on libsoup" above).
- Android still lacks the panel's cross-site cookie counts and the
  regional list prompt. Filter
  Lists offers regional lists for the system's languages.

## Measurements (2 December 2026)

X399 (Threadripper, 64 GB), air/OS hrev60207+2966, Summit main 170a2d2d
with this change, engine built without PGO (so scores are below the
packages'), lists of 1-2 December 2026. Kit: `ab.py` (Speedometer ABBA,
fresh profile copy per run), `pageload.py`, `memtest.py`, `abptest.py`,
`breakage.py` in the session's kit (`/data3/airos/summit-blocker/kit`).

**Converting and compiling** (once per list update or level change):

| | Standard | Aggressive |
| --- | --- | --- |
| Blocks / exceptions / hiding rules | 109 185 / 2 594 / 10 253 | 109 266 / 2 594 / 23 889 |
| Converting the three lists | 0.9-1.1 s | 0.9-1.0 s |
| Compiling network (one list) / hiding | 6.8-10.7 s / 1.3-1.4 s | 6.8-8.0 s / 1.5-1.7 s |
| Compiled rules (actions and bytecode), one network list | 32.8 MB + 5.3 MB | 33.1 MB + 5.7 MB |
| Files in the store (with WebKit's copy of the JSON) | 60 MB + 7 MB | 58 MB + 9 MB |

As two network parts (what Summit does): 4.0 + 4.2 s and 36.4 MB of
compiled network rules at Standard; the browser's process during the first
compile: 51 MB at the start, 277 MB at the peak, 57 MB afterwards (one list:
22, 405, 56 MB; before the memory was released: 286 MB afterwards).

At later starts the compiled lists are looked up in milliseconds and the
first page is already blocked (CNN restored at start: 32 requests blocked).

On a warm start (#588) the updater uses the same texts for the shield's
host index, immediate tracker checks and validation of the compiled keys.
It drops the texts after validation. If the first page has yet to start on
WPE, it later reads just the Main and Cname lists for tracker checks.
Changes during a read invalidate the snapshot. Settings and status remain
available during file reads, scans and hashing.

With the nine bundled text files and click-to-load enabled, the service
test platform read 7,751,079 bytes in 9 calls on a warm air/OS start and
14,279,830 bytes in 17 calls with a deferred first page on Android and
Linux. Both previously read 22,030,909 bytes in 26 calls through the
15-second recheck. A cold conversion releases each group's texts before
compilation, then reads the lists for the index. The host service tests
check the read counts, tracker names, private sessions and changes
during a stalled resource read and download.

**Speedometer 3.1** (4 runs each, ABBA, fresh profile copies of the warmed
#290 profiles): blocker off 10.23 (sd 0.15), Standard 10.23 (sd 0.04),
uBlock Origin alone 9.90 (sd 0.05). A second set (2 runs each): Standard
10.20, Aggressive 10.25, off 10.25: Aggressive's 13 600 generic selectors on
every page cost nothing measurable either. The blocker costs nothing
measurable; uBlock Origin's request round trips cost about 3 %. (Measure
with accessibility_server stopped: when it runs, as after any use of the
air/OS MCP ui_* tools, Summit mirrors every DOM change and Speedometer falls
to about 8.3.)

**Page loads** (load event, mean of 2 runs; requests blocked by Summit):

| Site | Off | Standard | uBlock Origin |
| --- | --- | --- | --- |
| theguardian.com | 2624 ms | 1834 ms (12) | 3490 ms |
| edition.cnn.com | (no load event in 25 s) | 2998 ms (39-40) | 3078 ms |
| bbc.com/news | 1788 ms | 578 ms (17) | 630 ms |
| nytimes.com | 393 ms | 900 ms (0) | 860 ms |
| reuters.com | 2456 ms | 652 ms (0) | 1462 ms |
| dailymail.co.uk | 12006 ms | 4516 ms (66-69) | 3572 ms |
| wikipedia.org | 736 ms | 726 ms (0) | 733 ms |
| speedtest.net | 1302 ms | 1281 ms (10) | 1321 ms |
| Sum | 21.3 s | 13.5 s | 15.1 s |

**Memory** (ten Wikipedia tabs, 11 web processes, two runs each): system
used memory off 5587/5586 MiB, Standard 5576/5575 MiB; browser process 58
→ 66 MiB; network process 27 MiB either way. The compiled lists are a
read-only file mapping shared by every web process: Haiku counts the file's
cached pages in each process's area (about 56 MiB per web process in
`memory`), but they are one copy in the file cache, not memory each process
uses. With ads (the eight sites above) the blocker saves memory: system used
7.5-7.6 GiB with Standard against 8.7-11.3 GiB with blocking off.

**Adblock Plus test pages** (abptestpages.org with its test subscription as
the only list, Aggressive because the tests are first-party): every page in
scope passes: blocking, domain, element hiding (12/12), image, match-case,
third-party, stylesheet, subdocument, script, XHR, WebSocket, and the
document, elemhide, generichide, genericblock, image, script, stylesheet,
subdocument, XHR and WebSocket exceptions. Element hiding emulation, inline
CSS, remove, rewrite, `$csp` and `$header` fail, as expected (#321).

**Sites:** adblock-tester.com 90/100 at Standard. Sign-in pages of Google
(nothing blocked), Microsoft (2 blocked) and Proton (nothing blocked) work;
YouTube plays (5 requests blocked). CNN's and Vimeo's video players did not
start in these runs with the blocker off too: not the blocker.

**Raspberry Pi 4** (4 GB, air/OS hrev60207+2968, CI packages of 1a39a84f,
one network list): converting 2.8 s, compiling 21.9 s + 3.8 s; the browser's
process went from 80 MB to 410 MB during the first compile and kept it. With
the memory given back and two network parts (7affdc77; CI packages of
d288a5ab): 18 MB at the start, 275 MB at the peak, 59 MB afterwards;
converting 2.7 s, compiling 12.5 + 13.1 s (network) and 4.0 s (hiding). Ten Wikipedia tabs: used memory 2787 MiB off, 2825 MiB Standard;
browser process 47 MiB either way. Page loads, one tab, load event of two
runs (— no load event within 60 s):

| Site | Off | Standard (requests blocked) |
| --- | --- | --- |
| edition.cnn.com | — / — | 19.3 / 19.5 s (29-30) |
| dailymail.co.uk | 33.7 / 31.0 s | 15.1 / 16.6 s (65) |
| reuters.com | 5.5 / 5.1 s | 2.6 / 3.1 s (0) |
| bbc.com/news | 2.0 / 4.2 s | 2.6 / 2.8 s (9-16) |
| speedtest.net | 4.2 / 4.8 s | 4.1 / 4.8 s (8-10) |
| theguardian.com | — / 4.0 s | 4.9 / 4.7 s (12) |

### Shields, cosmetic filtering, cookie notices, uncloaking (#319-#342)

X399, air/OS hrev60207+2966, Summit main bdf4ce96 with this change, engine
without PGO, lists of 1-2 December 2026. Kit in the session's
`/data3/airos/summit-shield/kit` (`ab.py`, `notices.py`, `cname/` test zone
and server, `ubo-my-filters.txt`).

**Conversion** of the default lists (EasyList, EasyPrivacy, the five uBlock
lists, Brave's first-party CNAME list, EasyList Cookie Notices), Standard:
122 721 network rules in two parts (30 MB), 28 612 hiding rules (8 MB),
10 269 scriptlet calls, 957 procedural filters, 1 308 stand-ins, 76 `$csp`;
3.4 s on airos-summit's host build. Preferences shows 209 940 rules in use.

**Host table** (13 December 2026, POCO C95 Pro, MT6769; the same engine
with the table off and on): the default lists' network rules are one part
of 22 959 rules and 94 969 hashed hosts (10 MB of JSON instead of 30 MB);
16 266 of the rules are routed by host, 6 009 have no host and 540 a host
with a wildcard. Compiling the network lists took 10.5 s instead of
31.7 s (17.8 MB instead of 48.7 MB), the CNAME list 0.03 s instead of
3.5 s. Checking a page's requests (a test page of 663 requests to the
lists' hosts, loaded four times) took 1.8 s instead of 3.1 s in
`actionsForResourceLoad`. The same 680 requests were stopped, each by the
same list; the shield counts some requests once where the two parts of
the old network list each counted it. `SUMMIT_BLOCKER_TRACE=1` logs each
list's time per request and its number of DFAs every 200 requests.
On air/OS (X399, the same engine with the table off and on, smh.com.au in
normal, private and Tor windows at Standard and Aggressive): the same hosts
blocked; a WebSocket to a listed host refused; `@@` and `$domain` rules and
the site's hiding rule as before. The network lists compiled as one part in
4.4-4.8 s and 19.6 MB instead of two in 10.6-11.1 s and 48-51 MB, and cost
127 us per request instead of 173 us.

**uBlock Origin's test pages** (gorhill.github.io/uBlock/tests, with the
filters of `ubo-my-filters.txt` in My filters): procedural filters 24/24,
site-specific CSS with `:style()` and pseudo-elements, scriptlets in the page
world at document start. The generic cosmetic tests are excepted on
github.io by EasyList's own `$generichide`, as in uBlock Origin.

**Standard's generic hiding** (test page `/generic`, elements with classes
of generic rules): those holding the page's own link or text, also text
filled in after load, stay; those holding a third-party link, image or frame
(also one added later) are hidden. Aggressive hides all of them.

**Testing generic hiding on local pages** (#527). Serve
[generic-hiding.html](../tools/bench/pages/generic-hiding.html) from the
same server under different names and use Aggressive with the bundled lists.
After load, compare the three selectors and the control in the page's report.

| Host used in the URL | `.ADBAR`, `#AD_300`, `.ADBox` | Control |
|---|---|---|
| A test name such as `bench.example` mapped to the server | hidden | visible |
| An address outside the exceptions, such as the Android emulator's `10.0.2.2` | hidden | visible |
| `192.168.1.200`, `127.0.0.1` or `localhost` | visible | visible |

EasyList's `@@://192.168.$generichide` matches the top URL even with a
port number. The bundled list also has exceptions for `10.0.0.`, `10.1.1.`,
`127.0.0.1` and `localhost`. These rules leave network blocking and
site-specific hiding in place. Check the active list when testing after
an update. The matched URL depends on the address in the browser, even
when the host name resolves to the very same IP.

**Cookie notices** (Hide cookie notices on, first visit, fresh profile):
none shown on elpais.com, zalando.de, decathlon.fr, ikea.com, otto.de,
ryanair.com, vinted.fr, zara.com (the first five checked again, hidden and
reported, after the class and id selectors moved to the lookup);
mediamarkt.de's is not in the list yet.
Consent-or-pay walls (lemonde.fr, spiegel.de, corriere.it) are not cookie
notices and stay, as in Brave; fnac.com, hm.com and idealista.com showed bot
checks to the test machine.

**CNAME uncloaking**: in the test zone (hosts-file aliases of
`test-target.2o7.net`), the cloaked image is blocked from another site and
reported with both names, unlisted aliases load, and the cloaked tracker's
first-party cookie expires after 7 days where the site's own lasts 365. On
greenweez.com, `ea.greenweez.com` (an alias of `et1.eulerian.net`) is blocked
by Brave's first-party CNAME list; with that list off, by uncloaking (its
canonical name known in 2 ms). With the cache cold, a request to a cloaked
https host does its TLS handshake before the check, but never sends the
request.

**YouTube** plays without ads; three doubleclick.net requests get stand-ins
(`$redirect`), two are blocked.

**Speedometer 3.1** (4 runs each, ABBA, fresh copies of a warmed profile,
main 68cb75b0 with this change): Standard 12.23 (sd 0.33), blocker off 12.10
(sd 0.37); every suite within noise. Before the fixes, Standard was 6 %
behind (11.43 against 12.15): the NewsSite suites +42-53 %, every Summit
list run for each of their first-party images (now skipped before running
them); observable-plot +26 % and Perf-Dashboard +14 %, the cookie notice
list's 15 000 class and id selectors rebuilt into the user rule set for
each new style resolver (now looked up, and hidden through a sheet of the
document). With the cookie notice list's generic hiding not yet under
EasyList's `$generichide` for browserbench.org, `generic.js` ran on the
benchmark and the TodoMVC suites were 37-58 % slower (#351).

**Sign-in** (Hide cookie notices on): the Google, Microsoft and Proton
sign-in forms show and take an address to their next step; Google asks an
automated, unknown address for a CAPTCHA with the blocker off too.

## Licences

EasyList, EasyPrivacy and EasyList – Cookie Notices are GPL-3.0-or-later or
CC BY-SA 3.0; uBlock Origin's lists, scriptlets and stand-ins are GPL-3.0;
Brave's CNAME list is MPL-2.0. They are data Summit reads and injects, kept
in `resources/content-blocker` with their sources (README.md there), not
compiled into Summit's MIT-licensed code. Each catalogue list's licence is in
Filter Lists and in About Summit.
