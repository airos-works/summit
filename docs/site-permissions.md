# Site permissions: notifications and location

Added 2 October 2026 for [issue #10](https://github.com/jmgasper/summit/issues/10)
(desktop notifications) and [issue #11](https://github.com/jmgasper/summit/issues/11)
(location). Before, `Notification.requestPermission()` was always refused,
granted notifications would not have shown anyway, `navigator.geolocation`
did not exist and `navigator.permissions` was missing.

Since 1 November (#141) a cross-site frame's `document.requestStorageAccess()`
is asked and remembered the same way, for a pair of sites ("storage-access",
shown as "Cross-site cookies"); see
[browser-privacy.md](browser-privacy.md#cross-site-tracking-prevention-141-1-november-2026).

## What the user sees

- **Asking.** A site that asks to show notifications or to know the location
  gets a small floating question over its window: *github.com wants to show you
  notifications.* with **Block**, **Not Now** and **Allow**. It floats rather
  than blocking the browser. Block and Allow are remembered for that site
  (scheme, host and port, as other browsers do); Not Now (and Escape) answers
  only this request, and the site may ask again later. Several requests from
  the same site while the question is open get the one answer.
  **On Linux** (#1278) the buttons are **Don't Allow** and **Allow**, with a
  "Remember for this site" box. Escape and the close button are Not Now, too:
  the request gets no and nothing is saved, also with the box ticked. A question
  whose tab closes or shows another page ends the same way.
  After Not Now, and after Don't Allow without the box, a page that asks again
  for the camera, the microphone, location or notifications gets no without a
  question, until it is loaded anew. Asked for two at once, a refusal of either
  counts; a no for the microphone alone leaves the camera free to be asked for.
  `Notification.permission` is "denied" after Don't Allow and "default" after
  Not Now. Removing a saved answer in Preferences counts at once, but for
  location only when the page is loaded anew: the engine keeps a no to location
  as long as the page is open. Questions for
  screen sharing and the clipboard come each time, since the engine lets a page
  ask for those only after a click or key.
- **Notifications** appear as Haiku notifications: the page's title and text,
  the site's name underneath and the site's icon when Summit has one. A
  notification with the same tag as an earlier one from that site replaces it.
  Clicking one brings the page's tab and window forward and tells the page
  (its `click` handler runs, which usually focuses or navigates the page).
  Private windows never show notifications (WebKit refuses them there, as
  other browsers do).
- **Location.** A site allowed to know the location gets a position from
  [BeaconDB](https://beacondb.net), the open successor of Mozilla Location
  Service that GeoClue also uses: Summit sends it the hardware addresses of the
  Wi-Fi networks in range (when it sees at least two) and BeaconDB answers with
  a position and its accuracy; without Wi-Fi the answer comes from the network
  address (city level, about 25 km). The question tells the user this before
  they allow it. A position is reused for a minute and refreshed every five
  minutes while a page watches it.
- **Preferences › Site Permissions** lists every site with a saved answer, the
  permission and whether it is allowed or blocked. **Allow**, **Block** and
  **Remove** change the selected one; a removed site asks again the next time.
  Changes apply at once to open pages (`Notification.permission`,
  `navigator.permissions.query()`).
- In a **private window** the saved answers apply, and what is answered there
  is forgotten when the last private window closes.

## How long an answer lasts (#344, 6 December 2026)

The question has a **Remember** menu beside its buttons, as Firefox and Safari
offer: **This visit**, **For 24 hours**, **For a week** and **Always**. Camera,
microphone and location start on *This visit*; notifications, cross-site
cookies and the rest on *Always*. In a private window the last choice is
*Until private windows close* (in a Tor window, *Until Tor windows close*), and
nothing answered there reaches the profile.

- **This visit** applies to the site's open tabs: once no tab of the window's
  kind (normal, private, Tor) shows the site (its registrable domain, the top
  site for cross-site cookies), and the answer is more than 10 seconds old,
  it ends and the site asks again. Windows report the sites their tabs show
  about 2 s after anything happens in them (`kOpenSites`, now also from
  private and Tor windows, with a "kind"; every five seconds until #621);
  `App::EndSitePermissions` runs on each report and on the forgetting pulse,
  which runs when the next answer is due to end (`NextVisitEnd()`) and at
  least once a minute. It is never written to `profile.json`.
- **For 24 hours / For a week** are saved with their end:
  `"sitePermissions": {"geolocation": {"https://example.com": {"allowed": true,
  "until": 1796600254}}}` (seconds since 1970). A plain `true`/`false` is
  *Always*, as before; an older Summit that reads a timed entry drops it (it
  asks again). An answer whose time has passed is dropped when the profile
  loads and within five seconds while Summit runs, and the engine is told at
  once (`SetSitePermission(..., -1)`), so `navigator.permissions.query()`
  says "prompt" again without a reload.
- **Preferences › Site Permissions** shows "Allowed until 7 Dec, 10:37" for a
  timed answer and has a menu (For 24 hours, For a week, Always) that sets the
  selected answer's duration.
- Screen sharing and the device choosers are still asked every time.

Checked on the X399 (bundle with the 6 December app): *This visit* allowed
location ended 10-20 s after both tabs left the site; *For 24 hours* showed in
Preferences with its end and became *Always* from the menu; a profile entry
due in 40 s was dropped live (and one already past at start-up was dropped
on load); in a private window the menu offered *Until private windows close*
and *This visit* ended there too.

## How it works

Engine (`Source/WebKit/UIProcess/haiku/SitePermissionsHaiku.{h,cpp}`): one
object per `BWebKitContext`, installed on its process pool.

- It is the pool's `API::NotificationProvider` and (with `ENABLE_GEOLOCATION`,
  now on in `OptionsHaiku.cmake`) its `API::GeolocationProvider`.
- The Haiku `API::UIClient` (`WebView.cpp`) sends notification and geolocation
  permission requests to it, and answers `queryPermission` from it.
  `PermissionsAPIEnabled` is now set for every page.
- A request is answered at once from a saved decision; otherwise the host gets
  `B_WEBKIT_PERMISSION_REQUESTED` (identifier, permission, origin, the asking
  view) and answers with `BWebKitContext::RespondToPermissionRequest()`.
  Requests still open when the listener changes are refused.
- The host gives its saved decisions with `SetSitePermission()` (also after
  every start: the engine stores nothing). Notification decisions also reach
  every web process (`providerDidUpdateNotificationPolicy`), which is what
  `Notification.permission` reads.
- `B_WEBKIT_NOTIFICATION_SHOW` asks the host to show a notification;
  `NotificationClicked()`/`NotificationClosed()` report back to the page.
- `B_WEBKIT_GEOLOCATION_START`/`STOP` tell the host when pages watch the
  position; it answers with `SetGeolocationPosition()` or
  `GeolocationUnavailable()`.

Browser:

- `src/ui/SitePermissions.{h,cpp}`: `SitePermissionService`, one per context
  (normal and private), asks the questions (a `BAlert` with
  `B_FLOATING_APP_WINDOW_FEEL`), shows notifications (`BNotification`, whose
  on-click file is Summit's own executable with the arguments
  `--summit-notification-click normal|private ID`; the running Summit
  receives them in `ArgvReceived`) and looks positions up.
- `src/ui/Location.{h,cpp}`: the Wi-Fi scan (`BNetworkDevice::GetNetworks`,
  networks named `*_nomap` and locally administered addresses left out) and an
  HTTPS POST to `api.beacondb.net/v1/geolocate` through libcurl, which checks
  the certificate against the system's authorities. (`BSecureSocket` would have
  been the native choice, but on Haiku builds whose network kit lacks OpenSSL
  it is a stub that fails every connection with "Operation not supported".)
- `Profile::sitePermissions` (`profile.json`: permission → origin → allowed),
  `Profile::SetSitePermission()` (host-tested).

## What Haiku is missing for location

Haiku has no location service: no equivalent of GeoClue (Linux) or
CoreLocation (macOS) that applications ask for a position, no GPS or cellular
modem drivers or NMEA/GPSD support, and no system-wide setting for whether
applications may know the location. Summit therefore does the lookup itself
and only for sites the user allowed. A system service would let every
application share one position, one permission setting and better sources
(GPS receivers, Bluetooth phones). The same is recorded on issue #11.

## Checking it

`tools/bench/pages/permissions.html` (serve it from `localhost`: notifications
and location need a secure context) has buttons to ask for each permission,
show and replace a notification, ask for the position once or watch it, and
read the permission states; every event is logged in the page.
`SUMMIT_PERMISSION_TRACE=1` logs requests, answers, notifications and clicks on
stderr.

Checked on the X399 on 2 October 2026:

- Before asking, `Notification.permission` is `default` and
  `navigator.permissions.query()` answers `prompt` for both permissions.
- *Ask to notify* brings up the question over the page's window; *Allow* is
  remembered (a reload, and a restart of Summit, show `granted` without
  asking) and listed in Preferences › Site Permissions. *Block* there turns
  the page's state to `denied` at once.
- A notification appears in Haiku's notification area with the site's icon;
  clicking it brings Summit's window and the page's tab forward and the page's
  `onclick` runs (`notification N clicked (known)` in the trace).
- *Where am I?* after *Allow* returned a position within about 8 seconds.
  Summit sent the 18 Wi-Fi networks in the X399's scan list; BeaconDB did not
  know them and answered from the network address (`fallback: ipf`, accuracy
  25 km).

## Prompts a page cannot answer, and what is in use (#433, #439, 6 December 2026)

- Permission prompts, the device and screen pickers and the "open in another
  application" prompt (`src/ui/PromptGuard.h`) take no click or key in their
  first 0.7 s, and again for 0.7 s after they or the browser window they float
  over are activated: a click the page timed to land there is not an answer
  (Firefox and Chrome wait as long). None has a default button, so Return does
  not answer one either. They float over the asking tab's page, under the
  address field, and name the full origin (scheme and port too).
- Camera, microphone and screen sharing: a bar over the page says what the
  tab uses ("127.0.0.1:8918 is using your camera and microphone"), with
  **Pause**/**Resume** (the tracks are muted, the page sees `mute` events) and
  **Stop** / **Stop Sharing** (the tracks end). From another tab it offers
  **Show Tab**. Engine: `BWebKitView::StopCapture` and `SetCaptureMuted`
  (`B_WEBKIT_HAS_CAPTURE_CONTROL`); the view's state reports `cameraMuted`,
  `microphoneMuted` and `screenMuted`.
- Full screen names the site (origin without user name) for 4 s when it
  starts, and again at the first key press in full screen; pointer lock in full
  screen says the pointer is hidden and how to get it back.
- Icons at the right end of the address field show what the tab uses: a
  camera, a microphone, a screen, red while live and in the field's ink while
  paused. Each opens a menu: **Pause**/**Resume**, **Stop** (**Stop Sharing**)
  for that one only, and for the camera and microphone **Always Ask on This
  Site** (forgets the site's remembered answer; not in private windows).
- A Deskbar indicator (air/OS, #439) shows what is in use while the window
  is hidden: a replicant from Summit's own executable with a red glyph per
  kind in use (grey when all is paused), a tool tip such as "Summit is using
  your screen in 2 tabs", and a menu of the capturing tabs: picking one
  brings its window and tab forward, **Stop** ends that tab's capture. It
  appears at the first capture and goes when the last ends or Summit quits;
  after a crash it removes itself.
