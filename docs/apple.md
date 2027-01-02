# Summit on Apple platforms

Start with the [port handoff](apple-handoff.md) for the last tested builds,
remaining work and the next verification steps.

The Mac port requires Summit’s patched WebKit. iPhone and iPad use Apple’s
built-in WebKit with Summit’s SwiftUI interface and shared C++ browser
logic. tvOS is deferred until a full engine can run there.

## Try a development build

Extract a development archive from `build-apple/` or GitHub Actions.
The local Mac build uses Apple silicon and requires macOS 27.0 or newer.
Test on matching OS builds because WebKit also uses system frameworks
whose interfaces can change between releases.

* **Mac** — Open the packaged `Summit.app` or run the extracted `./run.sh`.
  The packaged app includes the launcher, matching WebKit and its processes.
  It is ad hoc signed for local development. It has no Developer ID or
  notarization. The loose app in the Xcode build directory needs the
  repository launcher described below.
* **iPhone and iPad** — Start a simulator in Xcode. From the extracted
  folder run `./run.sh`. With multiple devices booted, run
  `DEVICE=UDID ./run.sh` with an identifier from `xcrun simctl list devices`.
  After installation, launch Summit directly from the Home Screen.
* **Physical devices** — The arm64 iOS archive contains an unsigned app.
  Use the Xcode project and a development team for installation on hardware.

## Build on an Apple silicon Mac

Use full Xcode, CMake, Ninja and Go 1.26 for Summit Sync. Put Go on
`PATH` or set `SUMMIT_GO` to its executable. The Apple build also checks
`.cache/apple/go/bin/go` if Go is missing from the path. The first build
fetches the pinned rclone fork, module dependencies and OpenSSL sources.
For iOS, install the iOS SDK and an iOS
simulator runtime. Building the Mac engine also needs the Metal compiler.
Check it with `xcrun metal -v`. If missing, use
`xcodebuild -downloadComponent MetalToolchain`.
A local environment works without a package manager.

```sh
python3 -m venv .cache/apple/env
source .cache/apple/env/bin/activate
python3 -m pip install 'cmake>=3.30,<4' ninja
tools/apple/engine.sh macosx --check
tools/apple/engine.sh macosx
tools/apple/build.sh macosx
tools/apple/run.sh macosx
```

The engine step fetches the exact upstream revision in
[the engine lock](../engine/sources.lock.json), verifies the shared patch,
then applies [the Cocoa changes](../engine/apple/cocoa.patch). It enables
`USE(SUMMIT)` in Xcode, registers the port's additional sources and generated
bindings and builds the [WebKit workspace](https://webkit.org/building-webkit/).
The optional `--check` stops after testing Xcode project format and unified
source generation. Keep the cache for incremental builds. Set
`SUMMIT_APPLE_ROOT` to an absolute path outside the checkout to keep the
engine between clean checkouts. Use separate roots for concurrent jobs.
`JOBS` controls parallelism. Only the app step needs repeating for UI edits.

The Mac patch uses the system ICU C entry point `ualoc_canonicalForm`
for JavaScript locale aliases. The public SDK build weak-links this Apple
internal interface. If it is absent, JavaScriptCore falls back to
`uloc_canonicalize`, which can miss aliases. Review this dependency before
distribution. Constructing an ICU C++ Locale using WebKit's bundled headers
and reading it with a different system ICU layout caused a web process
crash during Speedometer. The smoke test covers number formatting with
the default locale and explicit locales, including a long identifier, and
checks that `sh` canonicalizes to `sr-Latn`.

The app compiles against the SDK's WebKit API. The development launcher
sets the framework and XPC search paths as WebKit's own launchers do. The
app checks the loaded WKWebView's Summit identity against the upstream lock,
Apple patch and source registration script. It also checks that JavaScriptCore
and WebCore were loaded beside WebKit before opening a profile. For
a development archive run `tools/apple/package.sh macosx` or
`tools/apple/package.sh iphonesimulator`. No Apple Developer credentials
are used. On a clean Mac build, Xcode can install helpers after signing
the frameworks. Packaging verifies the helper signatures, signs the staged
JavaScriptCore and WebKit frameworks again and verifies the whole app.
The dedicated runner also compares the extracted XPC services with the
engine products. This keeps their development entitlements intact.

### iPhone and iPad

```sh
tools/apple/build.sh iphonesimulator
tools/apple/package.sh iphonesimulator
python3 tools/apple/smoke.py iphonesimulator --filters --sync
tools/apple/archive.sh
```

The archive script runs the SummitBrowser scheme’s Release Archive action
for a generic iOS device with signing disabled. It prints the path of the
new `Summit.xcarchive` under `build-apple/`. It checks the application
path recorded by Xcode and matches the arm64 debug symbols to the binary
before packaging the app in `Summit-iphoneos-arm64.tar.gz`. Keep the
archive for symbols. To compile without making an archive during
development, run `CONFIGURATION=Release tools/apple/build.sh iphoneos`.

The arm64 app targets iOS and iPadOS 17 or later. It links the public
WebKit framework and uses no engine checkout or custom engine launcher.
The packager checks architecture and WebKit linkage. System WebKit updates
come from the OS. Changes to the Summit engine patches affect only the Mac
among these builds.

The smoke test boots an iPhone and an iPad in turn and shuts down the
ones it booted. Add `--all` to exercise every installed iPhone and iPad
on the newest runtime. For interactive testing, boot a simulator in Xcode
and use `DEVICE=UDID tools/apple/run.sh iphonesimulator`. The UI uses
horizontal size class for the tab strip and compact controls. On narrow screens
the bottom bar has Back, Forward, Share, Bookmarks, Tabs and More. On
a blank tab the Share position opens a new tab. With a hardware keyboard
try Command-L for the address, Command-T for a tab, Shift-Command-N
for a private tab, Command-F to find and Command-W to close. Check
portrait, landscape, iPad split view, keyboard and touch input, camera,
microphone and media fullscreen on hardware before release.

On iPad, choose **Tabs → Vertical Tabs in Wide Windows**. This preference
also appears in Settings. A regular-width window of at least 600 points
shows the sidebar. Drag the handle to resize it up to half the window,
or drag below 120 points to collapse it. The button above the tabs also
collapses and expands the sidebar. The preference survives switching to a
compact window. Compare the [mobile checks](apple-mobile.md) with Android.

Choose **More → Find on Page** or press ⌘F. WebKit’s find navigator
highlights matches as you type. Check the count and move in both
directions. Open another page or select a different tab, including a
second pane in the same window. The old search should close.

In the address field, try “history”, “capture”, “new private” and “save
as PDF”. Tap a command to run it. Summit learns the commands you choose
for each phrase in regular tabs. When a learned command is first, Go
runs it. Private tabs ignore learned choices and leave them unchanged.
Try “42 * 3” to copy a calculation or “new doc” to open a document
creation site. Suggestions scroll when the keyboard leaves little room.

Try **Settings → Pull down to reload** on both sizes. At the top of a
page pull down with one finger and release after the arrow turns into a
reload symbol. Pull back before releasing to cancel. The distance and
indicator use the same rules as Android. Try with selected text, an edited
form, a nested scroller, a page with CSS overscroll containment and a
video in full screen. Check that ordinary scrolling and pinch zoom still
work. The simulator smoke test calls the release handler on a real page.
It does not simulate the finger movement.

### Page capture on iPhone and iPad

Choose **More → Capture Page** and select the visible part or the full
page. Summit uses the visible WebKit snapshot for the first option. For
the second, it loads lazy images, prepares fixed headers and renders the
document in sections. Try scrolling partway down a long article before
capturing it. Check the first and last paragraphs in the output, then
check that the original view returned to your reading position.

The mobile limits are 40 million pixels and 32,000 pixels on either
side. If a page exceeds a limit, Summit asks before rendering the part
that fits. Cancelling or switching tabs should restore the page without
showing an image.

**Copy**, **Share** and **Save to Photos** use the full-resolution PNG.
Summit only requests add access to Photos when you choose Save to Photos.
Use Share to save to Files instead. The preview stays in memory. Private
captures use the name “Private page.png” and copy only to the local
clipboard. The picture itself includes whatever was visible on the page.

### Printing on iPhone and iPad

Choose **More → Print** (⌘P) for the system print dialog or **Save as PDF**
(⇧⌘S) to choose a location in Files. Both use WebKit's paginated print
layout. An offline reading copy uses the continuous web page instead.
Try a receipt that hides its navigation when printed, and an article with
forced page breaks. Test portrait and landscape and compare the result on
paper with the PDF. Summit uses the same
[`@page` paper selection](../src/core/PrintPaper.h) as Android. The PDF
uses this size directly. In the system dialog, check Paper Size before
printing. The available paper depends on the printer and iPadOS can
default to regional paper when no printer is selected. Private tabs supply “Private
page” as the job name. The printed contents can still identify a page.

The active main document can request the system dialog via
`window.print()`. The app requires two quiet seconds after closing it
before accepting another page request. A tab change or new document
cancels a pending request. The iOS hook is asynchronous and covers the
top document only. A print request from a subframe and the extension
`tabs.print()` API remain separate Android features.

### Signing and TestFlight for iPhone and iPad

CI builds an unsigned archive. Keep signing local. Once the paid membership
is active, sign in under **Xcode → Settings → Accounts** and check the
team. Confirm the explicit identifier `works.airos.summit` belongs to
that team and matches the iOS app record in App Store Connect. Check for
an existing record before creating one. For a connected device, open
`build-apple/iphoneos-arm64/Summit.xcodeproj`, choose **SummitBrowser**,
select the team under **Signing & Capabilities** and run on the device.

For TestFlight, supply the 10-character team ID and an unused, increasing
build number. The signed command allows Xcode to manage signing assets
in that team. It never uploads or invites testers.

```sh
tools/apple/archive.sh --signed "$TEAM_ID" "$BUILD_NUMBER"
```

Keep the printed archive with its debug symbols. The command checks the
version, signature, team, application identifier, profile team and expiry, app
resources, architecture, system WebKit dependency and matching dSYM.
To repeat the local checks use
`tools/apple/verify-signed.sh "$ARCHIVE" "$TEAM_ID"`. A successful local
check still requires Apple's validation.

Double-click the signed archive and use **Validate App** in Organizer.
Check the team, version, build number, privacy report and export compliance
for the cryptography used by Summit and Sync. The iOS manifest covers
file metadata, elapsed time, local preferences and free space for
downloads. Review the linked libraries and App Store privacy responses
before distributing. After approval to upload, choose **Distribute App →
App Store Connect**. Check the processed build in TestFlight, add testing
notes and start with an internal test group. External testing needs
separate tester and review setup.

* [Apple's signing guidance](https://developer.apple.com/help/account/provisioning-profiles/create-an-app-store-provisioning-profile/)
* [Upload builds](https://developer.apple.com/help/app-store-connect/manage-builds/upload-builds/)
* [TestFlight](https://developer.apple.com/help/app-store-connect/test-a-beta-version/testflight-overview/)
* [Required reason APIs](https://developer.apple.com/documentation/bundleresources/describing-use-of-required-reason-api)

The Mac package remains a development build. Its patched engine, process
entitlements, ICU linkage and launcher need a distribution review against
[Apple’s guidelines](https://developer.apple.com/app-store/review/guidelines/)
before attempting a Mac TestFlight upload. The iOS archive command never
packages the Mac engine.

## Comparing Speedometer with Safari

Build a development copy with the Release optimizer and a fresh profile
option. This uses the same patched Release engine as the ordinary Mac app.
The normal Release build does not enable the test profile switch.

```sh
CONFIGURATION=Release SUMMIT_TEST_PROFILE=1 tools/apple/build.sh macosx
CONFIGURATION=Release tools/apple/run.sh macosx --summit-test-profile
```

The switch starts with a temporary Summit profile and separate in-memory
WebKit stores for ordinary tabs, containers and private tabs. It also
separates extension storage, avoids device passwords and uses bundled
filters. Downloads still go to the usual location. Debug builds, including
the smoke and playback checks, support the same switch.

Follow the [BrowserBench instructions](https://browserbench.org/Speedometer3.1/instructions.html).
Use [Speedometer 3.1](https://browserbench.org/Speedometer3.1/) in both
browsers on the same display. Use clean, regular windows with no extra
extensions, default zoom and a viewport of at least 850 × 650 CSS pixels.
Leave the browser protections on. Stop builds and simulators, then keep
the tested window in front. Avoid screen capture, accessibility inspection
and developer tools while measuring.

Warm up both browsers once. Alternate in blocks of Safari, Summit, Summit,
Safari and reverse the order for a second block. Run the full default suite
each time. Record all scores and their displayed uncertainty, build IDs,
window sizes and any interruptions. Compare medians and individual runs.
If repeated Safari runs vary more than the difference between browsers,
repeat under quieter conditions before attributing a gap to the engine.
Keep the comparison on the same Mac. Scores across different hosted CI
machines do not establish local parity.

Mac WebKit uses LLVM ThinLTO by default, locally and on the main branch
runner. For a reference build, export `SUMMIT_APPLE_LTO=none` before
building, running and packaging. Unset it to return to ThinLTO. Both
configurations use the same patched sources and separate output directories.
Build sequentially because the checkout is shared. The manual workflow on
main also allows unchecking `thin_lto`.

### M1 iMac comparison

On 1 January 2027, the ThinLTO build scored **21.15** against Safari's
**21.25** on a 16 GB Apple M1 iMac. The 0.47% gap between medians was
smaller than the variation between runs in each browser.

| Speedometer 3.1 | Warm-up, excluded | Run 1 | Run 2 | Run 3 | Run 4 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Summit | 23.3 ± 1.4 | 21.2 ± 0.94 | 21.1 ± 0.93 | 21.5 ± 0.86 | 21.1 ± 1.0 |
| Safari | 20.9 ± 3.5 | 21.3 ± 1.4 | 21.2 ± 0.92 | 21.4 ± 0.93 | 20.5 ± 1.4 |

The two blocks followed the order above. Both browsers ran the full
default suite on macOS 27.0 on the built-in display at 2×. Each start
required 15 seconds of stable viewport size, visibility and focus. Summit
used the Release app from `01de3b4f` with a separate launcher for its
temporary test profile and default filters. Its viewport was 2240 × 996
CSS pixels. Safari 27.0 used the existing profile with 1Password visible
and a 2240 × 1088 viewport. This measures those two configurations on
one machine. It does not isolate the effect of the compiler setting.

## What to test

On Mac, try [page capture](apple-parity.md#page-capture) from the File
menu in a split view. Select a pane, scroll down a long page, then try
capturing its visible area, the full page and a dragged rectangle.
Check the resulting PNG and the page's original scroll position. The
smoke test checks pixel colors in three bands of a 5,000 CSS pixel page,
the size of a dragged area and restoration after success and cancellation.

On both platforms use a test form with no side effects. Submit it once,
then reload the result. Cancel the prompt and check that no second request
arrives. Try again and choose **Send Again**. The local test server counts
the requests and checks their bodies. The test also tries a settings
change and a stale answer after switching tabs. Check Back and Forward
separately. WebKit can restore a cached result without sending a request.

The SwiftUI interface shares Summit's C++ profile, search engines, bangs,
bookmark keywords, suggestions, link cleaning, reading list, history,
session restore, per-site zoom and bookmark import/export. Reader uses the
bundled Readability and DOMPurify in a separate content world. Private tabs
share a nonpersistent store until the last one closes. Explicit bookmarks
and downloaded files remain. The build Mac runs Summit's shared content blocker converter on the
bundled default lists, including EasyPrivacy, EasyList, uBlock Origin,
CNAME and cookie notice filters. The app compiles the results into WebKit
rule lists at first use. A navigation that needs the lists waits for
compilation and shows the current list number. Changes to those resources invalidate the cache.
Private tabs keep blocking enabled even when a regular tab has a site
exception or blocking is off. In Settings, **Keep filter lists updated**
opts into Summit's shared updater. It fetches over HTTPS in a separate
session without cookies or stored credentials. **Update Lists Now** asks
for a refresh. Bundled rules stay active until the updater has replacements
for the main, CNAME and cookie groups. Turning updates off switches back
to the bundled rules. While updates are enabled, open **Filter Subscriptions
and Personal Rules** to select optional lists, subscribe to a trusted HTTPS
address or enter your own filters. Reload existing tabs after compilation.

### Live folders

Choose **File → New Live Folder** on Mac or **Tabs → New Live Folder**
on mobile. The address field and More menu also offer the command. Select
GitHub or GitLab, a list of pull requests, merge requests or issues and an
optional search or project. Limit the folder to this space or share it
across spaces. Saving opens the vertical sidebar on Mac and in wide iPad
windows. The Tabs panel also lists folders on smaller screens.

Choose a row to open the item. The browser follows your switch-to-open-tab
preference. Use the folder menu to refresh, edit, open the full list on
the site or remove the folder. The sidebar hides these lists when collapsed.
Private tabs, temporary containers and small windows have no live folders.

[Shared live folder code](live-folders.md) builds the request, reads the
response and chooses the refresh interval. Folder definitions are local.
Results stay in memory and are separate for each regular container. The
browser uses the active container’s sign-in for the site over HTTPS. The
request rejects redirects, does not prompt for credentials, uses system
certificate trust and allows 30 seconds and 2 MiB per response. A temporary
failure keeps the previous rows. A sign-out clears them. Clearing website
data also discards in-flight lists. Turn off **Settings → Privacy → Refresh
live folders** to keep the current lists without new requests.

The smoke check uses loopback fixtures in an isolated profile. Repeat with
a real account for each service and a trusted self-hosted GitLab server.
GitHub can change the format of its search response independently of Summit.

### Feeds

In a regular tab, use the feed symbol in the address field to preview a
site’s RSS, Atom or JSON Feed. Choose a folder and interval, then **Follow**.
**Bookmarks → Show Feeds**, **More → Show Feeds** and `summit:feeds` open
the saved reader. Choose Feeds, Posts or Reader on narrow screens. On a
wide screen all three appear together. The [reader controls](feeds.md)
include search, stars, Reading List, OPML and the J/K, S, M and O keys.

Each writable profile owns one store beside profile.json and one queue
for refreshes. The reader checks for due subscriptions while Summit runs
with a regular tab active. Turn off **Allow feed previews and updates** in
Privacy settings to read saved posts without requesting new feeds. The
reader makes up to four requests at once using
ephemeral URL sessions without tab cookies or shared credentials. The
system’s App Transport Security policy applies. No background entitlement
is needed. Automatic checks and system notifications stay off in isolated
test profiles. Previewing a feed can load its images. Private and temporary
tabs have no feed discovery or subscription controls.

Test the [comparison steps](apple-parity.md#feeds). The local smoke fixture
requires a cookie-free feed fetch and both conditional headers for a 304.
It checks preview before following, folder placement, opening a post,
starring it, saving it to the Reading List, refresh and confirmed removal.

### Page Tweaks

Use the page menu, the address command or, on Mac, **View → Page Tweaks**.
The Mac toolbar also has a paintbrush when the address is at the top in a
standard window. Changes apply to the current host, including its other
open tabs. Subdomains have their own settings. Private and temporary tabs
can use saved appearance settings and edit the current document locally.
They cannot save changes. Edits made with **Edit Text** disappear on reload.

Try a font, text size, dark appearance, hiding sticky headers, allowing
copy and paste and applying [custom CSS](page-tweaks.md). Reload to
restore headers and copy behavior after switching them off. When filter
updates are enabled, **Hidden Elements** lists applicable personal hiding
rules and their match counts. **Show Again** removes the selected rule
after confirmation. **Reset Site** leaves these rules alone. Undo the
reset before the next change or closing the panel.

Site scripts can read and modify the document and send network requests.
Only use code you trust. Verify the host and review all of the source.
Select **Run on This Device**, then **Apply Script** and confirm. Scripts
run in a separate WebKit content world in the top document. **Also in
Private Tabs** is a separate local choice. Temporary tabs and Summit sync
authorization pages skip site scripts. Editing the source clears the
approval switches in the editor. Save the change to replace the stored
script. Synced changes need local approval. Reload to discard changes
already made to a page.

Mac uses native text zoom and WebKit user sheets. System WebKit on iOS
uses CSS text adjustment and a constructed style sheet. Where native
colour inversion is unavailable, the mobile sheet uses a CSS filter with
a second filter on images, video, canvas and frames. Check media colours
and site-specific text scaling on devices.

### Site search

Open **Settings → Search** to add an engine, edit it by name, remove it
or set regular and private defaults. Try a keyword such as `atlas` and
an address like `https://example.org/find?q=%s`. A suggestions address
is optional. Summit saves it for sync. The Apple interface currently
offers local suggestions only.

For a regular page, choose **Add Search Engine** from the page menu
or the address field. On Mac you can also use the Edit menu. Summit
checks the first eligible OpenSearch link in the main frame only on
request. The lookup uses WebKit in the current tab with same-origin
credentials, no redirects and a 64 KiB limit. If the site offers no
usable description, enter one manually. Check the destination before
saving. Private tabs and temporary containers skip discovery.

Type a known domain or keyword in the address field. Choose the
**Search** suggestion or press Tab on a keyboard. Try a query, then
repeat with an empty query to go to the site. Use the × on the label
to restore the original text. Check that switching tabs clears the
choice and a bookmark keyword takes precedence.

### Bookmarks

On Mac use ⌘D to bookmark a page, ⇧⌘D to add it to the bar, ⇧⌘B to show
or hide the bar and ⌘B to open the library. Vertical tabs put the bar
in the sidebar. On iPhone and iPad the first tap on the star saves to the
bar folder. Tap again to edit the bookmark in its current folder. In the
library use the options next to a folder to add a bookmark or subfolder.
Drag using the handle or choose a destination in the editor. Search also
matches tags, descriptions and keywords. See the [bookmark comparison](apple-parity.md#bookmarks)
for undo, folder menus and differences from air/OS.

In a regular tab, choose **Save for Offline Reading** after the page
loads. Summit keeps a local PDF of up to 32 MiB, which can include private
information shown on the page. Only reading-list metadata syncs. Open the
copy from **Reading List** or after a failed navigation. Use the list's
menu to change read status or delete just the copy. Removing the entry
also removes its copy. Private tabs cannot capture pages.

On iOS the converter emits standard WebKit network and CSS rules for
both the bundled lists and updates. Standard blocks third-party requests
and honors exceptions. Site selectors and the cookie notice list can hide
elements. Summit’s custom scriptlets, procedural filters, stand-in responses,
CSP modifications, DNS uncloaking and generic selector lookup require engine
support. The iOS smoke test checks a real third-party script block alongside
first-party and third-party controls on a local server.

### Spaces on Mac, iPhone and iPad

Open **Spaces** from the browser menu or click the current space in the
vertical sidebar. Select a mark at the bottom to switch spaces. Use the
plus button to create one. On Mac use **View → Spaces**, ⌘⌥← and ⌘⌥→,
or swipe sideways over the vertical tab list. Switching returns to the
last selected regular tab in that space, preferring its own tabs to shared
favorites. A space with no regular tabs opens a new one.

Use a space’s options to change its name, icon, position or color.
**Theme** previews a sidebar gradient with up to three colors in light
and dark mode. Adjust the angle, strength and grain. Summit limits the
strength to preserve contrast and hides themes with Increase Contrast.
Choose **No Theme** or a preset color to clear the gradient.

Choose **Move Tab to Space** from a regular tab’s menu or the Mac
**Window** menu. A tab keeps its document, Back list, group and container.
It leaves its split. Undoing a regular tab move also restores the split
if the other panes are still open. Moving a favorite makes it a pin in
the destination space. Deleting a space clears tab layout undo history.

### Containers on Apple

A container separates website data such as cookies and local storage.
By default, all containers share browsing history. Temporary containers
always use shared history. Use a private tab to browse without recording visits.

* **New Space → Container for New Tabs** starts with the active tab's
  named container. Choose **New Separate Container** to create a store
  named for this space. Choose an existing one to share a sign-in.
  A space never inherits a temporary container.
* A space's **Container for New Tabs** menu changes future tabs.
  **Default** follows **Settings → Containers → New tabs open in**.
  Even when a space uses another store, its own named store stays
  available. Links opened from pages normally keep the source store.
* **Settings → Containers → Separate History** gives a named container
  an empty history on this device. The setting follows the container
  across windows and spaces. Earlier visits stay in the shared history.
  The address field, frequent sites and saved searches use the current
  tab's history. Form suggestions are separate too. Bookmarks, reading
  list, saved addresses and passwords are still shared.
* In **History**, choose **Show History** to switch between shared and
  separate histories. Opening an entry from a different history starts
  a new tab in that container or an uncontained tab for shared history.
  **Clear This Container’s History** removes visits and recently closed
  tabs for just that container. **Clear All History** includes every
  container. To clear remembered form values, use **Saved Details**.
* Turn off **Separate History** to merge visits and form values into the
  shared profile or delete them. Choose before deleting the space that
  owns the container. Open tabs keep their website data and resume
  using the shared history.
* For one tab, use **New Tab in Container** or hold the New Tab button.
  On Mac, right-click the plus or a web link. A **New Temporary Container**
  starts with empty, memory-only website data. Reopen Closed Tab keeps
  that data available for up to two minutes after the last tab closes.
  Clearing history drops closed tabs. Restoring a session after quitting
  gives temporary tabs fresh, empty stores.
* **Reopen in Container** replaces a regular tab with a fresh request for
  the page address. It keeps its group, split position and space. Save
  unsent edits first. Back history, the previous document and submitted
  form contents stay behind. A pin remembers the new permanent container.
  Choosing a temporary one leaves the saved pin's destination unchanged.
* Use the page menu to assign a site and its subdomains to a container.
  Automatic routing leaves form submissions alone. A manual reopen takes
  precedence over the rule for the initial load and automatic redirects.

Deleting a space removes rules for its own named store and moves its
tabs to the first remaining space with their existing containers. Spaces
that used the deleted space's store revert to their own store or Default.
Container choices stay on this device. On Mac, **New Window** opens a separate
set of tabs with the same profile. Session restore remembers the regular
tabs and selection in each window. Hold the Back or Forward button
(right-click on Mac) to jump through a tab's history. **Tabs** sorts the
active space by site or title within the current browsing mode. Other
spaces, the opposite privacy mode, empty tabs and split panes stay in place.
In a regular tab's menu, choose **Pin in This Space** or **Add to
Favorites**. Favorites appear across spaces. Open **Tabs** to select a
pin, return to its original address, rename or move it, or organize pins
in folders. Closing the tab keeps its pin. **Unpin** keeps the open tab.
Ungrouping a folder keeps its contents. A pin associated with a named
container is unavailable if that name is missing or ambiguous.

On Mac, use **Edit Pin** to change the name and web address of a pin.
Click an ordinary link to another site in a pinned tab to open
it in a separate tab. Links within the same site stay in the pin.
When you have navigated away from its saved address, right-click the tab
to go back, make the current page the new pin, or choose **Separate from
Pin** to keep browsing with your history and leave the pin unloaded.
By default, ⌘W removes the pin from a split, unloads it and returns it
to its saved address. In Settings, **Closing a pinned tab** can instead
unload the current page or close the tab. Closing an already unloaded
pin at its saved address closes the tab and keeps the saved pin.
Summit can display unread counts from pinned page titles. Turn them
off globally in Settings or per site from the pinned tab's menu.

Use a tab's menu to duplicate its address or unload a background page.
Selecting an unloaded page creates a fresh web view. Summit restores
WebKit's back and forward list and scroll position when available and
otherwise opens the saved address. This state stays in memory. Clearing
history or site data also drops it from unloaded tabs. Closing a tab,
quitting or restarting Summit loses that state. Unsaved changes and media
playback can still be lost on a manual unload.

**Settings → Memory Saver** offers Off, Moderate, Balanced and Maximum.
The text under the picker gives the limit for this device. Add a list of
sites and choose **Save Sites** to exempt them and their subdomains. The
budget applies across windows. Desktop uses the air/OS tab budget and
the measured footprints of the app and available web content processes.
On iPhone and iPad the mobile budget uses Android's RAM bands. System
WebKit does not expose individual process sizes to the app. System
pressure warnings favor older idle tabs when sizes are unknown.

Automatic unloading skips private tabs, visible panes, Reader, loading
and failed pages, POST responses, active downloads, playback and capture
reported by WebKit. The check for changed fields covers the main document.
It cannot detect every application’s unsaved state. Keep sites with
important drafts awake. **Unload Group Tabs** and **Unload Other Tabs**
also check for edits and playback. Choosing to unload a single tab asks
for confirmation and can discard edits.

On Mac, choose **Window → Task Manager**, press **Shift-Escape** or type
**Task Manager** in the address field. The list refreshes every two seconds.
It uses the [desktop Task Manager](task-manager.md) grouping and ordering.
The first reading shows a dash for CPU. Later readings show the share of
one core used since the previous reading. Memory is resident RAM, which
can differ from the footprint in a tab card. Private tabs omit the page
name and address. Unloaded tabs appear at the bottom.

Double-click a row or use **Show Tab** to go to the first tab. **Reload**
also wakes unloaded tabs. **Unload** checks for edits and activity and
keeps visible panes. If a tab has moved or navigated while the confirmation
was open, select the task again. **End Process** can interrupt every page
using that process, including downloads or unsaved forms. Summit asks
before ending a WebKit process and excludes the browser itself.

The Mac checks for power-hungry background tabs every ten seconds. When
a web process averages at least 70% of one core over two minutes and all
its tabs have been in the background that long, Summit can offer to unload
them. Visible panes, private and temporary tabs, playing audio, capture,
Picture in Picture and sites set to stay awake exempt the process.
**Keep Running** silences warnings for that site for two hours.
**Always for This Site** adds it to the keep-awake list. To turn warnings
off independently of automatic unloading, open **Settings → Memory Saver**.

After closing a regular group, duplicates or several tabs together,
choose **Undo** in the notice within 20 seconds. You can also choose
**Undo Closing Tabs** in the tab menu. The last set returns to its
positions, groups and split panes. Only visible pages load immediately.
Back and forward history is restored when WebKit supplies it. A later
close, reopening a tab, changing the layout or clearing history or site
data ends this option. Private tabs and Sync authorization pages stay
out of the undo list. Unsaved edits can still be lost.

On Mac, choose **View → Vertical Tabs** (⌘⌥V). Collapse or expand the
sidebar with ⌘⌥B. Use **Tabs → Add Tab to Group** to make a group.
Right-click its header to nest, rename, recolor or tile it. Choose
**Window → Tiling → Tile With** for two pages or **Tile Four Tabs**
for a grid. Drag a divider to resize the panes. Switch panes with
⌘⌥[ and ⌘⌥]. Type **Split View** in the address field to tile the
previous tab or separate a layout. Drag a tab over a page to preview a
split. The nearest edge is measured relative to the pane's size.

Choose **Rename Tab and Change Icon** from a tab’s menu. Leave a field
empty to restore its default. Entering the current page title on an
unnamed tab keeps the label following the page. A name and icon saved
together count as one edit. On Mac use **Tabs → Undo** and **Tabs → Redo**.
You can also type **Undo Tab Change** or **Redo Tab Change** in the address
field. Removing a custom name shows the latest page title, even if the
page changed after the edit.

On Mac, rest the pointer on a collapsed group or choose **List Tabs
in Group** from its menu. The list includes nested groups. Hovering
leaves the keyboard with the page. Click the filter or use the menu
to start typing. Each word must match the tab label or address. Use
Up and Down to choose a match, Return to switch and Escape to dismiss.
Selecting a tab leaves the group collapsed.

Drag a group header along the strip or sidebar. Drop on the first or
second half of a tab to place the group before or after it. The middle
half of another header nests the group inside it. Use either end of the
header to reorder groups. Dropping a single tab on a header adds it to
that group. Use Undo and Redo for moves within a window.

On Mac you can also drag a group to another regular browser window in
the same browsing mode. Its subgroups, collapsed headers, live pages and
complete splits travel with it. If only part of a split moves, the pages
left behind stay tiled when at least two remain. To reverse a move between
windows, drag the group back. A drop is canceled if the group’s membership
changes during the drag.

On Mac, try [small windows and the link menu](apple-parity.md#small-windows-and-links).
Press ⌘⌥N in a normal window to open a small one. Press the same keys
there to move the live page back into a main window.

On Mac, ⌘-click links to open them in the background in click order.
Shift-⌘-click selects the new page. In Settings try **Open new tabs next
to the current tab** with ⌘T and **Return to the opening tab on close**.
Visiting a third tab cancels the return. These options start off.

**View → Compact Mode** (⇧⌥⌘S) hides the toolbar and tabs. Rest the
pointer just below the title bar or against the left edge to reveal them.
**Focus Mode** (⇧⌘F) keeps the vertical sidebar hidden. Use ⌘L to
bring back the address field, even when it normally lives in the sidebar.
New windows follow the last Compact Mode choice in a regular window.
Restored windows remember both settings individually.

Choose **Window → Move Tab to New Window** or pick an open window
under **Move Tab to Window**. To combine windows, select **Merge All
Windows**. Each participating window must be showing the same browsing
mode. Other tabs stay behind. Incoming tabs join the current space and
keep their website data stores. A merge keeps group names and nesting
but takes the tabs out of their old splits. **File → New Private Window**
(⇧⌘N) opens a window where even ⌘T creates a private tab. Use ⌥⌘T
for a private tab in the current window.

Under **Edit**, copy the current address, a clean link, or a Markdown
link. Select text in the original page to use **Copy Link with Highlight**.
Summit always removes tracking parameters for clean links, highlights
and private tabs. These actions are also available by name in the Mac
address field.

Use **Edit → Use Selection for Find** (⌘E) and **Find Next** (⌘G).
**Jump to Selection** (⇧⌘J) brings the passage back into view. For
**Find and Replace** (⌥⌘F), start with the cursor in a web page's
editable field. The bar applies to that field. Match Case and Whole
Words affect the count and the replacements. Undo is available after
Replace All unless you explicitly chose to continue without it.

On Mac, **File → Save Page As** (⌘S) offers a WebKit web archive, HTML
of the current document, plain text and PDF. **Save as PDF** (⇧⌘S)
opens the PDF dialog directly. Choose **Share** or **E-mail Page
Address** to pass the sharing URL to a Mac service.

Rest on a Mac tab for a preview or choose **Tabs → Show Tab Details**.
Hold Control and press Tab to step forward, or Shift-Tab to go back.
A quick press switches without showing cards. Hold for the switcher,
release Control to select or press Escape to cancel. Settings can put the
most recently used tabs first and turn either kind of card off. Private
tabs never supply preview images. On a wide iPad, use **Tabs → Split**.
See the [air/OS comparison and manual checks](apple-parity.md).

Downloads can resume
in the originating tab when the server and WebKit support it. The list of
completed regular downloads survives a restart. Clearing the list leaves
the files in place. The private list is discarded when the last private tab
closes. On HTTPS
pages, Settings stores camera and microphone choices for the exact origin.
Private tabs keep saved refusals and always ask before granting access.

On Mac, choose **Develop → View Page Source** (⌘U) on a regular page.
The bundled inspector opens the main frame's original resource. Compare
it with the live DOM in Elements after a script edits the page. **Developer
Tools** (⇧⌘I), **Show JavaScript Console** (⌥⌘J) and **Select Element**
(⌥⌘I) act on the focused pane. These commands leave remote inspection
unchanged. Close the inspector before unloading that tab.

In **Develop → Enter Responsive Design Mode** (⌥⌘R), choose a device
or type a width and height and press Return. At 100% zoom the page sees
those dimensions in CSS pixels, limited to the available space. The
display scale and input devices stay the same. The browser identity
menu can be set independently. Changing the identity reloads an ordinary
page and leaves a form result alone. Choose **Exit** to restore the
whole pane and the normal browser identity.

On Mac, right-click a tab and choose **Mute Tab** to silence its whole
page. **Mute Site** applies to all windows and survives a restart. It
matches the host, including its www variant. Try **Unmute Tab** on one
page, follow a link on the same site, then leave and return. Sound should
return only for that tab until it leaves the site. Private tabs respect
the list and can change their own sound. Use **Settings → Muted sites**
in a regular tab to remove an entry. During camera, microphone or screen
capture, Summit delays site changes until capture ends to preserve each
capture setting.

Use **View → Picture in Picture** (⇧⌘P) on Mac to float a video or
bring it back. Summit uses the air/OS picker in the main document.
It ranks playing video ahead of a paused video up to four times its area
and skips players that disable Picture in Picture.

Open **More → Media and Graphics** to see the main audio or video player
in each loaded tab in the current window and browsing mode. Pause or
resume, mute or unmute, change player volume or choose **Show Tab**.
For seekable streams use the timeline or skip ten seconds. The device may
control volume directly. When the selected player is the only eligible
video and WebKit supports it, try Picture in Picture. The Apple builds
currently lack access to Previous and Next track handlers. Embedded
players and Web Audio may have no controls. Closing the panel stops
polling. Restored tabs stay unloaded until opened.

On macOS 15.4 or iOS 18.4 and newer, open an extension's detail page in
a regular tab on the Chrome Web Store or Firefox Add-ons. Choose
**Extensions → Download for Review**. You can also paste the detail URL
or choose a signed CRX3 or XPI file. Summit uses an isolated session and
checks the package with the verifier from the pinned engine patch.
The iOS build compiles that verifier without building WebKit. A developer
folder is unsigned and gets its own local identifier.

Review the name, version, source, permissions and site access before
approving. Only regular tabs are exposed. Cancel discards the staged
copy. In a regular tab, open **More** and choose the name of an enabled
extension to invoke its action. An extension can show a popup or handle
the click directly. Changing tabs dismisses the popup. Reopening an
installed extension checks its files and requested
grants against the shared catalog. **Check for Update** downloads the
store's current package. Only a newer release with the original store
and identity can proceed to approval. Updating a disabled extension
keeps it disabled. Reload open pages after changes. Support depends on
the APIs implemented by the device's WebKit. A verified signature does
not establish that an extension is safe or compatible.

In a regular tab, open **Settings → Sync and Tabs from Other Devices**
to create or join an [encrypted Summit vault](sync.md). The Apple apps use
the shared service for preferences, bookmarks, history, addresses and form
history, reading list, tabs and optional website passwords. When tabs are
enabled, the page menu can send the current tab to a connected device.
The service excludes private tabs and authorization links. A container
with separate history keeps its visits, form values and automatic open
tab list out of Sync. Sending a page explicitly still shares it. Unlock the vault
after restarting Summit. Keep the app in the foreground for mobile tests.

**Settings → Saved Details** controls two opt-in features for new regular
tabs. Summit offers addresses and remembers form history in the profile.
The separate sign-in option uses a device-local Keychain key to encrypt
the password file. It requests device authentication when saving or
filling passwords and when enabling password sync. If the build cannot
access its Keychain or authenticate, password features may be unavailable.
From **Saved Details**, authenticate to show, edit or delete accounts, or
import a CSV with URL, username and password columns (up to 8 MiB).
Import preserves existing accounts. Protect the original CSV, which
contains unencrypted passwords. Editing a password changes Summit's
saved copy only. The weak and reused password check runs on-device.
Use a signed build to check authentication, cancellation, restart and
recovery on a test device. Verify that private tabs and insecure pages
never show Summit offers. Summit passkeys and payment cards are not part
of these controls.

### Read Aloud

With a page open, select text and choose **Read Aloud** from the page
menu. On Mac it is also under **Edit**. The address command uses the same
action. Without a selection Summit reads the article or main content,
then tries the page body if there is no visible article. As on air/OS,
reading is limited to the first 100,000 UTF-16 code units. The selection
menu reads only selected text.

Summit tries the language of the selected passage or article first, then
uses its local language detector for untagged text. If a voice is missing,
choose the default voice or cancel and add a voice in Accessibility settings.
Private tabs use only Apple voices. **Stop Reading**, switching tabs and
navigating away cancel the current request.

### Browser checks

For the Mac smoke test run `python3 tools/apple/smoke.py macosx --filters --sync`.
The debug app uses a temporary profile, loads an in-memory document in a private tab,
checks JavaScript execution, private history and tab closure, and compiles
the bundled filter lists. The test also clears and reads a WebGL 2 buffer,
plays the same silent H.264 clip as the Windows test, and checks its frame
size and decoded colour. It rejects a command with a stale document
identifier, pauses, seeks and checks the position, toggles mute and
resumes the clip through the end. A loopback server also encrypts the test clip with
a fresh key using OpenSSL. WebKit must request a Clear Key license and
present frames through the end of the encrypted HLS stream. The test
checks that an HttpOnly cookie stays available to a second private tab and
disappears after the last private tab closes. It loads distinct pages into
shared and separate histories, clears one, reopens a shared tab and merges
the next visit. The Sync test also checks a tab that was open when
history separation started. It unloads and reloads a
background tab in a new web view. A simulated critical memory warning
checks a site exception, an edited field and an idle page with both back
and forward entries. The test checks the restored scroll offset, navigates
in both directions and unloads a group with a draft. It checks that a favorite reuses its
tab and survives closing it. It saves and reopens an offline PDF
after closing its tab and checks that private capture is refused. It downloads a displayable
HTML attachment and checks that the file stays on disk without an entry
in regular download history. On Mac it tests selection links, moving a
live tab, merging windows and continuing a private download in a new
window. The test installs a temporary extension,
opens its popup, changes tabs and checks that the popup closes. It then
restores, modifies and removes the extension. It rejects unsigned archives,
unexpected store URLs and changes between review and approval. The
optional `--stores` flag contacts both live stores, verifies their Dark
Reader packages, compares WebKit's version to the manifest and cancels
both reviews without installing or running the packages. This requires
WebKit extension support. When a WebGPU adapter is
available the test renders and reads back a texture. A missing engine or
failed check fails the job. Add `--filters` to exercise the shared update
service with local data and no network downloads. Add `--sync` to run
two temporary profiles against a loopback WebDAV server. This checks
CSV import, account edits, the local password report, encrypted vault
creation and joining, password and address round trips,
bookmarks, reading list, open tabs, single delivery, lock and authorization
URL exclusion. The test uses synthetic values and independent temporary
keys. It does not touch the user's Keychain or verify device authentication,
external providers or real account recovery.
On Simulator, the private tab used only for the two local cookie and
attachment requests omits the system's Safe Browsing lookup. The simulator
service can leave requests unanswered, which holds downloads indefinitely.
This test does not verify the lookup service. Regular Summit use, including
private browsing, retains WebKit's normal checks.

The iOS smoke test waits for the private Downloads sheet to appear and
finish dismissing before it switches tabs. On hosted simulator jobs a
missing completion marker fails the run even if the launcher exits with
code zero. For unexpected exits the runner looks for a new Summit crash
report matching the simulator and process. It prints the termination
reason and up to 16 frame symbols if available. It does not upload the
report. A missing report leaves the cause unresolved.

Open **Media and Graphics** on an HTTPS site to inspect WebGL 2, WebGPU,
H.264 power efficiency and FairPlay key creation. The Cocoa media path
uses WebKit's encrypted media support and AVFoundation. None of those
checks proves FairPlay license acquisition, sustained hardware decode
or protected output. Verify playback, seeking, fullscreen and external
displays with an authorized [FairPlay](https://developer.apple.com/streaming/fps/)
stream and test GPU activity in Instruments. Do not infer Widevine or
PlayReady support from FairPlay results.

For a manual test in a debug Mac build, start the browser with
`tools/apple/run.sh macosx --summit-check-playback https://example.org/player`
and substitute an authorized HTTPS player. Use a public URL without a
sign-in token, then sign in directly in the private tab. Lines beginning
with `SUMMIT_PLAYER` report dimensions, playback time in seconds, frame
counts and whether the video has media keys. The check does not inspect
license contents. Keys attached to a video do not identify its DRM system.
Quit the test browser when finished to close the private session.

In a local Apple silicon test of the patched engine, Netflix Test Patterns
played in the private tab with media keys attached. The video element
reported 1920 × 1080 at 19 seconds and 3840 × 2160 at 30 seconds. This
checks playback through one service on one Mac. It does not establish
sustained 4K playback, identify the key system in use, or cover other
services, external displays or iOS.

Full feature parity is outstanding, including automatic extension and
blocklist updates, full extension API coverage,
Summit passkeys, VPN and Tor, and distribution packaging. The optional network process disk
bytecode cache currently uses Unix descriptor IPC, unavailable on Cocoa's
Mach transport. The Mac engine leaves that optional cache disconnected.
The development build reports Clang's buffer-usage and missing-prototype
diagnostics as warnings in WebCore and WebKit, and its C library call diagnostics as warnings in
JavaScriptCore. Review these before release.

## GitHub Actions

[Apple builds](../.github/workflows/apple.yml) compiles all three SDK targets
on hosted Macs. Pull requests also check the Xcode sources and never run
on the private runner. [Engine patches](../.github/workflows/engine-patches.yml)
checks the Apple patch against the shared tree independently of Windows.
[Apple unit tests](../.github/workflows/unit-tests-apple.yml) runs the
shared core tests and the Mac bridge test.

Register a dedicated Apple silicon Mac with the repository using the
custom label `airos-summit-apple` and the default `self-hosted`, `macOS`
and `ARM64` labels. Use a logged-in user with the tools above on the
runner's PATH. Keep the runner restricted to trusted code from main. The
full Mac job runs on main pushes and manual runs on main. It keeps WebKit
under `~/Library/Caches/SummitCI`. Hosted Macs package unsigned arm64
device builds and run the simulator archive on an iPhone and iPad. The
Mac and simulator jobs upload archives after smoke tests pass. App and
engine changes both trigger builds. For a larger simulator pass, select
**Run workflow** and enable **Test every installed iPhone and iPad on the
newest runtime**. This covers the simulator profiles installed on that
runner. Physical hardware testing is separate.
Runner registration and merging the workflow into main are separate steps.

The hosted Mac job also builds the optimized app and verifies that it
refuses to use stock WebKit. After the dedicated runner tests the Debug
bundle, it also uploads **Summit-macosx-arm64-Release-ThinLTO** by default with the matching
patched engine. Use that archive for performance measurements. From the
extracted folder run `./run.sh --summit-test-profile`. It uses the same
temporary profile switch as the local optimized test build.
