# Private windows with Tor (#330), onion sites (#331), bridges (#332)

**File › New Private Window with Tor** (Shift+Option+N) opens a private
window whose traffic goes through Tor, as Brave's do. Summit runs its own
tor for these windows, reaches `.onion` sites only through it, and can
connect through bridges where Tor is blocked.

As Brave says on its own Tor windows' start page, which Summit's repeats:
this is not Tor Browser. It hides the sites you visit from your network and
your IP address from the sites, but a browser that is not built for Tor
from the ground up is easier to fingerprint and to deanonymise than Tor
Browser. People who need strong anonymity should use Tor Browser.

Android has Tor tabs (#357), Linux has Tor windows (#556) and Windows has Tor windows (#609): all are described below.

## What the user sees

- **The window.** Slate colours and a purple "Tor" badge with an onion,
  the title "Summit Private Browsing with Tor". It is a private window: no
  history, no session restore, cookies and storage in memory only, and a
  session of its own, separate from the normal private windows'. Every Tor
  window shares that session; it ends with the last of them.
- **Connecting.** New tabs show `summit:tor`: the start page text, how tor
  connects (the public Tor network, built-in obfs4 or Snowflake bridges,
  your own bridges) and tor's bootstrap progress. A page asked for while
  tor connects waits there and opens when tor is ready. If tor fails, the
  page says why (with the end of tor's log) and offers **Try Again** and
  **Tor Settings**. Until tor is ready nothing loads: the session's proxy is
  a closed loopback port.
- **Installing.** tor is not part of the Summit packages. The first Tor
  window, or Preferences › Privacy › Tor › Install, downloads the
  `summit_tor` package of the running build's release (its SHA-256 checked
  against the release's), and installs it with pkgman (in the home folder
  when Summit is installed there). The updater updates it with Summit once it
  is installed.
- **New Tor Connection for This Site** (File menu, Shift+U) gives the
  current site new circuits and reloads the tab.
- **Searches** go to DuckDuckGo's onion service.
- **Onion sites.** In a Tor window `.onion` addresses load (a bare
  `….onion` typed in the address field is `http://`), and the lock is an
  onion: "Onion site: the connection is end-to-end encrypted by Tor".
  Anywhere else an onion address is refused before any name lookup, and the
  error page offers **Open in a Tor Window**. The context menu has **Open
  Link in New Tor Window**.
- **Onion-Location.** An https site that names its onion service
  (`Onion-Location` header or `<meta http-equiv>`) gets an onion button in
  the address field: "This site has a .onion address": in a Tor window it
  opens the onion address in the tab, elsewhere in a Tor window. With
  Preferences › Privacy › Tor › "Open sites' .onion addresses automatically
  in Tor windows" (off by default), a Tor window goes there by itself.
- **Warnings.** Location, camera, microphone and screen sharing prompts in
  Tor windows say that sharing can identify you. Opening a download in
  another program asks first: it may connect outside Tor.
- **Preferences › Privacy › Tor**: bridges (none, built-in obfs4, Snowflake,
  meek, or bridge lines pasted from bridges.torproject.org, checked as they
  are typed), the onion auto-open choice, tor's state, and Install when the
  component is missing. Changing the bridges restarts tor if Tor windows are
  open.

## How it works

### Summit's tor (`ui/TorService.cpp`, `core/Tor.cpp`)

Summit never uses or disturbs a tor of the system. It starts its own from
the `summit_tor` package (`lib/summit-tor/tor`; `SUMMIT_TOR_DIR` names
another folder) when the first Tor window opens or when the air/OS user
chooses Tor for updates (#417).

- data directory `<profile>/Tor/Data` (0700), a torrc Summit writes there;
- `SocksPort 127.0.0.1:auto IsolateSOCKSAuth` and `ControlPort
  127.0.0.1:auto`, the ports read from `ControlPortWriteToFile`;
- cookie authentication; `TAKEOWNERSHIP` and `__OwningControllerProcess`,
  so tor quits when Summit does even if Summit crashes;
- `ClientOnly`, `AvoidDiskWrites`, `DormantCanceledByStartup`;
- bridges: `UseBridges 1`, `ClientTransportPlugin meek_lite,obfs2,obfs3,
  obfs4,scramblesuit,webtunnel,snowflake exec …/lyrebird` and the `Bridge`
  lines (built-in ones from `lib/summit-tor/bridges.json`).

It follows bootstrap with `SETEVENTS STATUS_CLIENT` and `GETINFO
status/bootstrap-phase`, and gives up after 60 s without progress following
a warning, or 180 s in all. Closing the last Tor window releases the browsing
session. By default it also stops tor (its owning control connection closes,
then SIGTERM and SIGKILL after 2 s if needed).

### Tor for updates on air/OS

After installing the component, choose **Preferences › Privacy › Tor › Use
Tor for lists, updates and extension downloads**. The component starts with
Summit and stays running until you quit or turn the option off and close
all Tor windows. The setting is off by default.

This choice routes list downloads, store requests, browser update checks
and packages through the component’s SOCKS port, even with a profile proxy.
Tor looks up the names. The update requests have their own SOCKS identity
for circuit isolation from tabs. Pages, feeds and other requests keep
their usual settings. Update workers can wait up to a minute for Tor to
connect. Without Tor they report a failure and keep existing lists. A
fallback to the publisher still requires Tor. If you remove the component,
turn the option off before using the built-in component installer again.

### The session (`main.cpp` TorContext, engine)

The Tor windows' `BWebKitContext` is ephemeral, separate from the private
windows' one. Its network settings (`tor::EngineSettingsJSON`) are only
tor's SOCKS port with names resolved by tor (`socks5h`): curl's proxy has no
bypass list, there is no DNS-over-HTTPS and no DNS prefetching, and the
network process ignores prefetch requests from the session. In the engine
(`USE(SUMMIT)`, `CurlNetworkSettingsHaiku.cpp`):

- **circuit isolation per site**: each request's SOCKS user name is the
  registrable domain of its top-level page, and its password the session's
  random secret with that site's generation; `IsolateSOCKSAuth` puts
  different credentials on different circuits. "New Tor Connection for This
  Site" raises the site's generation.
- **no WebRTC, no WebTransport, no HTTP/3** in the session (nothing that
  could leave outside the proxy).
- **strictest fingerprinting protection** whatever the site's shields say;
  the Safari macOS user agent; the window's page area rounded down to
  multiples of 200 × 100 (at least 600 × 400), as Tor Browser's new
  windows are, and again whenever the window is resized or zoomed (the
  window is fitted once the resize settles, rather than letterboxed).
- **nothing from the everyday profile** (#462): no saved site permissions
  (each is asked, and answers last the Tor session), no saved per-site zoom
  (Tor windows keep their own, apart from private windows'), and tracking
  prevention, fingerprinting protection and the content blocker (at least
  Standard) on for every site, with no exceptions; the shield panel cannot
  turn them off. Location is refused outright.
- **HTTPS-Only** (#343): an http address, typed, followed or redirected to,
  loads over https, whatever Preferences and the site's shield say. On Linux
  and Windows the page that says that a site has no secure connection offers
  to go on over http; that counts for that host in Tor windows only, in memory, until
  the last one closes, and a normal window's Continue does not count here.
  air/OS offers no way on. Onion sites load over http as they are.
- **certificate exceptions** (#513): "Continue to HOST" on a certificate
  warning trusts that certificate for that host in the Tor session only, in
  memory, until the last Tor window closes, as Tor Browser's temporary
  exceptions: nothing in the profile, nothing shared with normal or private
  windows, and a normal window's exceptions don't apply here. An HSTS host's
  certificate error (#407, Certificate Transparency #408 included) offers no
  Continue. The warning names the https address even though Tor windows are
  HTTPS-Only (it used to name the http one, whose upgraded retry never used
  the exception, so the warning came back), and Continue loads it over https.
- **UTC, en-US and 100 ms timers**: the session's web processes report the
  UTC time zone and English (en-US) as the only language, and
  `performance.now()` and event times move in 100 ms steps; its requests
  send `Accept-Language: en-US,en;q=0.5`.
- **nothing over the clear network for a page** (helpers that use the
  application's own connection): no feed detection or feed preview, no
  extension store card, no Install as App, no translation, and a crash
  report names no site. Media keep the page's circuit (its top-level site)
  and send no onion `Referer` to another host.
- **no extensions**, not even those allowed in private windows: the
  session has an extension controller of its own with nothing loaded. An
  extension's background page runs in the normal session, outside Tor, and
  would see the Tor tabs' addresses and could load them in the clear, so
  Summit does not offer to allow one (Brave does, per extension).
- Safe Browsing checks addresses against lists kept on disk: no address
  leaves Summit. Its list downloads and the update checks are the
  application's own requests: they go over the ordinary network and never
  use the session.
- **While only Tor windows are open** (Linux and air/OS, #831), what Summit
  asks for by a schedule waits: the filter, link privacy and site warning
  lists, certificate revocations, the checks for updates of Summit and of
  extensions, the list of malicious extensions, and feeds. It goes out within
  about five minutes after another window opens; the lists Summit has stay in
  use meanwhile. Update Now and Check for Updates work at once, over the
  ordinary network. A connected Sync does not wait. Opening only Tor windows
  for weeks therefore means old lists. With *Tor for lists, updates and
  extension downloads* on air/OS only feeds and live folders wait. Windows and
  Android do the same (`ScheduledConnectionsWait` in `core/OwnConnections.h`);
  the update check and live folders of Windows need an ordinary window anyway.

### Onion names

- Outside the Tor session, a request, stream or DNS prefetch for a
  `.onion` host is refused before any lookup (error domain `SummitOnion`,
  `LoadFailure::Onion` in `core/LoadError.cpp`).
- `http://*.onion` is a potentially trustworthy origin: a secure context,
  with secure cookies and service workers.
- HTTPS-First does not try `https://` first on onion hosts.
- A request from an onion page to another host carries no `Referer`, and
  `Origin: null`.
- Onion addresses do not go into history (any window), saved sessions (an
  onion tab of a normal window reopens on the home page), or favicons (the
  Tor session keeps none). Crash reports hold no page addresses.
- `Onion-Location` is read from main-frame https responses only, and
  offered only for an http(s) onion address without credentials
  (`tor::OnionLocationOffer`).

## The summit_tor package (airos-ci `summit/build-tor.sh`)

Built with every Summit build for each architecture and target, published
with Summit's packages:

- tor from `airos-works/tor` (release tarball 0.4.9.18 with the HaikuPorts
  patchset), client only, libevent (`airos-works/libevent`, 2.1.13 with the
  HaikuPorts patchset) linked in statically, linked against the OpenSSL the
  engine uses;
- lyrebird from `airos-works/lyrebird` (branch `airos`: a minimal
  `golang.org/x/sys/unix` for Haiku and interface enumeration for pion,
  needed by Snowflake's WebRTC), built with the air/OS Go toolchain without
  cgo;
- `bridges.json`: Tor Browser's built-in bridges, pinned in airos-ci
  (`summit/tor/bridges.json`, from the moat `circumvention/builtin`
  endpoint).

## Tests

`tests/TorTests.cpp` (host): onion names and v3 checksums, Onion-Location
offers, bridge lines, settings, torrc, the control protocol, engine
settings, rounded sizes, the connecting and error pages. `CoreTests` and
`UpdateCheckTests` cover bare onion addresses, the onion load error and the
`summit_tor` release asset.

Checked on the X399 (air/OS x86_64, 4 December 2026), with the CI-built
`summit_tor` 0.4.9.18-4:

- check.torproject.org: "Congratulations. This browser is configured to use
  Tor."; the user agent is Safari's on macOS, the page area and screen
  1000 × 500, no `RTCPeerConnection` or `WebTransport`.
- tcpdump on the wired interface while a Tor window loaded three new sites
  and a normal window tried an onion address: no DNS query for any of
  them, and the only connections to the internet were tor's two relays.
- Different sites got different exits; New Tor Connection for This Site
  changed only that site's.
- DuckDuckGo's onion (https) and the Tor Project's (http, a secure
  context that takes `Secure` cookies) load, with the onion lock. A link
  and a form from an onion page to a clearnet echo service carried no
  `Referer`, and the POST `Origin: null`. Onion addresses tried in a
  normal window got the onion error page and no lookup.
- Onion-Location on torproject.org and brave.com: the button opens the
  onion address (in a new Tor window from a normal window, starting tor
  when needed); with the automatic setting, a Tor window goes there itself.
- Bridges: built-in obfs4 (15 s to connect), Snowflake (30 s), meek
  (25 s), and a pasted obfs4 line, each confirmed by check.torproject.org.
  WebTunnel is built into lyrebird but was not tried: Tor Browser has no
  built-in WebTunnel bridges, and getting one needs bridges.torproject.org.
- A censored network, 5 December 2026: the router (a UDM Pro) dropped the
  X399's traffic to every relay address Onionoo had seen that week plus
  tor's authorities and fallbacks (7,877 IPv4, 3,461 IPv6). Without
  bridges tor stayed at 5 % and the window showed "Tor could not connect"
  after 180 s. Built-in obfs4 (its 6 bridges), Snowflake (20 s: the broker
  through Fastly and cdn77, STUN, then UDP to volunteer proxies), meek
  (14 s, cdn77 only) and a pasted obfs4 line each connected and passed
  check.torproject.org; the router's capture showed no packet to a relay
  address. With the built-in obfs4 bridges blocked as well, obfs4 failed
  at 2 % (the page now suggests another kind of bridge), and switching to
  Snowflake reconnected and opened the page the tab had waited for. A
  single pasted bridge (45.145.95.6) that answered but stalled at 10 % is
  the bridge's, not Summit's. tor gives no warning when its packets are
  dropped, so failure takes the full 180 s.
- Closing the last Tor window ended tor and lyrebird. No onion address in
  the profile's history, session, favicons or link-privacy files.

Not done, compared with Tor Browser:

- Letterboxing: the page area is rounded by resizing the window, not by
  margins inside it.
- Requesting bridges through moat or Lox (#332's optional part).
- An onion site's `fetch()` to a clearnet API that echoes the `Origin`
  back fails CORS (it gets `Origin: null`); `Access-Control-Allow-Origin:
  *` works.

## Android: Tor tabs (#357)

The menu's **New Tor Tab** (and a link's **Open in Tor tab**) opens a Tor
tab: a private tab of a third ephemeral session, the Tor session, which every
Tor tab shares and which ends with the last of them. Tor tabs have a purple
"Tor" badge in the address field and in the tab switcher (among the private
tabs) and slate colours. What air/OS's Tor windows do they do: the Tor page
(`summit:tor`, worded for tabs), pages waiting for tor, DuckDuckGo's onion
search, **New Tor Connection for This Site** in the menu, onion sites only in
Tor tabs (the error page's **Open in a Tor Tab**), the Onion-Location
button, the permission warnings, no extensions, strictest fingerprinting
protection, and the common user agent (Chrome's reduced Android one, or the
desktop one with Request Desktop Site). Settings › Tor has the bridges, the
onion auto-open switch and tor's state. A finished download's notice says
that an app that opens it may connect outside Tor. Onion-Location is read
from the header only (not from `<meta http-equiv>`). The engine tells the app
of the load of the main frame's document for that and of no other load, which
would cost the app's thread time (`WebLocalFrameLoaderClient`,
`m_mainResourceIdentifier`).

- **tor comes with the app.** `tools/android/build-tor.sh <abi>` builds tor
  (static OpenSSL and libevent) and lyrebird (Go, cgo) for the NDK at the
  same revisions as `summit_tor`, and stages them as
  `android/app/src/main/jniLibs/<abi>/libtor.so` and `liblyrebird.so`:
  Android runs programs only from an app's native library directory.
  `ci-build-apk.sh` runs it after staging the engine. The built-in bridges
  are `android/app/src/main/assets/tor/bridges.json`.
- **TorService.kt** starts tor (fork/exec from `TorJni.cpp`) in
  `files/tor`, with core's torrc and the same control-port steps and stall
  rules as air/OS's TorService, and stops it with the last Tor tab.
- **The engine (WPE, libsoup; `USE(SUMMIT)`)**:
  `webkit_summit_network_session_set_tor(session, json)` takes the same
  `tor::EngineSettingsJSON` as air/OS's curl engine. The session's own
  proxy becomes a closed loopback port, and each top-level site (registrable
  domain) gets a SoupSession of its own whose SOCKS5 proxy credentials are
  the site and the secret with its generation (`IsolateSOCKSAuth`); GLib
  passes host names to the proxy, so nothing is resolved locally. Requests,
  WebSockets and DNS prefetches for `.onion` hosts outside the Tor session
  fail with `SummitOnion` (wpeview `ERROR_ONION_BLOCKED`), and onion pages'
  requests to other hosts carry no Referer and a null Origin. WebRTC
  (`PeerConnection`) and WebTransport are off in Tor tabs' pages. No TLS
  session is resumed (#512), as in Tor Browser: glib-networking keeps one
  ticket cache for the whole network process, keyed by the server's name
  only, so a Tor tab's connection offered tickets from other sites' circuits
  and from normal tabs' direct connections (seen with a SOCKS stand-in for
  tor). No network process stores tickets in that cache
  (`SoupNetworkSession::disableTLSSessionResumptionSummit`), and the Tor
  session's SoupSessions get no per-site cache either (#515).
- **A network process of its own** (#515, Linux and Android): the Tor
  session is made with `webkit_summit_network_session_use_own_network_process`
  (Android: `WebContext(..., ownNetworkProcess = true)`), so its network
  process starts with the first Tor tab or window and ends with the last.
  Its TLS state and connections never meet normal or private browsing's. It
  gets what every network process gets (the sessions' Tor and network
  settings, the blocker's cloaked hosts, Certificate Transparency's log
  list) and, on Linux, the same bubblewrap confinement (#486). Measured on
  Linux (12 Dec, GNOME container): 27.5 MB proportional (72 MB resident,
  18 MB private) beside the normal one's 28.7 MB. Closing the last Tor
  window ends it, with tor, within seconds: the engine no longer keeps a
  closed page's web process in its process cache once its private or Tor
  session has no page left, and Linux no longer leaks a reference to each
  page (closed tabs' pages, and their sessions, had lived until quitting).

## Linux: Tor windows (#556)

**New Private Window with Tor** is in GNOME's main menu and KDE's File
menu (Shift+Alt+N). It opens a Tor window with the same page, session rules
and engine path as Android's Tor tabs. The window has a purple header and a
"Tor" badge, and its title ends in "Private with Tor". **New Tor Connection
for This Site** (Ctrl+Shift+U) is in the window's menu. A link's context menu
in other windows has **Open Link in New Tor Window** (Linux: **Open Link in ▸
New Tor Window**), and an onion address
there shows **Open in a Tor Window**.

- **tor is the system's.** Summit runs the distribution's tor program
  (`SUMMIT_TOR` names another, a testing switch an installed Summit takes
  only with `--testing`; otherwise PATH, `/usr/bin`, `/usr/sbin`). It
  runs it as a process of its own, never the system's Tor service or its
  port 9050. That process uses core's torrc: data in
  `~/.local/share/summit/Tor` (0700), automatic loopback ports, cookie
  authentication, `IsolateSOCKSAuth`, and Summit as its owner.
- **Bridges.** Transports come from lyrebird, or obfs4proxy, in PATH. Tor
  Browser's built-in bridges are built into Summit from
  `android/app/src/main/assets/tor/bridges.json`.
- **Packages.** The packages Suggest tor rather than Recommend it, because
  its package starts a system tor daemon. Without tor, the Tor page says how
  to install it and offers Try Again. Nothing loads in the meantime: the
  session's proxy is a closed port, so there is never a direct connection.
- **Code.** `linux/common/TorService.cpp` holds the process and the control
  port: a worker thread like Android's TorService.kt, with
  `posix_spawn` and core's `TakeReply` and `ParseBootstrap`. The Tor parts
  of `Browser.cpp` are the session, the page and the windows.
- **The session.** `Browser::session(isPrivate, tor)` makes a third
  ephemeral session. Before its first page it gets
  `webkit_summit_network_session_set_tor` (the engine's per-site circuits;
  host names go to SOCKS), tracking prevention, third-party cookie blocking
  and fingerprinting protection at "*" = 1. It gets hardened mode wherever
  the profile turns it on, everywhere or for a site, but not a site's
  "off" (#463: only choices that raise protection apply). It does not get
  the profile's other per-site choices, secure DNS, an extension's proxy or hardened sites.
- **The pages.** Their settings (`torPageSettings`) turn WebRTC, media
  devices, WebTransport, WebUSB, WebHID, WebBluetooth, WebSerial and DNS
  prefetching off, and use the Safari macOS user agent. The engine puts
  Summit's web features on a settings object when its first page is made,
  WebRTC among them. `enforceTorPageSettings` therefore turns them off again
  after each Tor page is made, before it loads.
- **What Tor windows leave out.** The pages have no extension controller,
  because their store is neither the normal one nor the private one, and
  `Extensions::syncTabs` leaves Tor windows out. Translation is off. GPC is
  always sent. Location is refused. Certificate exceptions last only for
  the Tor session (slot 2), and the profile's exceptions don't apply.
  Downloads are retried only through tor, and opening one asks first,
  because another program opens it outside Tor. They leave the list with the
  last Tor window; one that still runs goes on, tor with it, and leaves when
  it ends. The files stay.
- **Rounded size.** When a Tor window is shown, its page is rounded down
  to steps of 200 x 100 (core `RoundedContentSize`, as air/OS), unless the
  window is maximized, full screen or tiled. Wayland gives windows no
  position, so only the size changes. Under weston (the kit's
  `COMPOSITOR=weston`; cage maximizes every window) a 1280x774 page became
  1200x700 on GNOME and KDE.
- **Preferences.** Privacy › Tor has the bridges, your bridge lines (checked
  as typed), the onion auto-open choice, and whether tor and a transport are
  installed. Changing bridges restarts tor, debounced to once typing pauses.
- **Onion-Location.** An https page whose response names its onion
  service (the `Onion-Location` header, checked by core's
  `OnionLocationOffer`) shows a **.onion** button in the header bar or
  toolbar while the tab stays on that page. In a normal or private window
  it opens the onion address in a Tor window; in a Tor window it goes there
  in the same tab, or at once, with no button, when "Open sites' .onion
  addresses automatically" is on. An onion site in a Tor window gets the
  lock in GNOME's address field even over http, because tor encrypts it end
  to end. The kit's `onion-btn.txt` (GNOME) and `onion-btn-kde.txt` cover
  www.torproject.org.
- **UTC, en-US and 100 ms timers** (#556, as air/OS #462). The engine
  tells each web process of the Tor session (`SetTorProcessSoup`, sent as
  the process starts or when a spare one is given the session) to use the
  UTC zone, en-US as the only language, and 100 ms steps for
  `performance.now()` and event times. Requests send
  `Accept-Language: en-US,en;q=0.5`: the network process sets it as the
  default for the session's soup sessions, and the web process uses it in
  place of fingerprinting protection's first-language header, which would
  otherwise take precedence. The time zone change also resets
  JavaScriptCore's date caches (`timeZoneDidChange`), since a spare
  process may already have run script. The kit's `tor-locale.txt` checks a
  normal tab against a Tor tab with `TZ=Asia/Tokyo LANGUAGE=de:en`; on
  12-13 the Tor tab gave UTC, en-US, 100 ms steps and that header, and the
  normal tab kept Asia/Tokyo and de.
- **MCP.** `open_window` takes `tor`, `tabs` reports a Tor window's tor
  state, and `tab_control` has `new_tor_connection`.
- **Leak test.** The kit is `kit/ui/steps/tor1.txt` with
  `IMAGE=summit-uitest:tor`, which has tor, obfs4proxy and tcpdump. It
  captures eth0 and lo from before the Tor window opens, then visits
  check.torproject.org ("Congratulations. This browser is configured to use
  Tor."), example.com and DuckDuckGo's onion service. It adds DNS-prefetch,
  preconnect and image requests to names nobody else uses, and tries WebRTC
  (`RTCPeerConnection` is undefined). On 12-12 the capture had no DNS query
  for any of those names and no UDP from the Tor window. The only direct
  connections were Summit's own requests: the Safe Browsing lists from
  phishing.army and gitlab.io, and the update check to api.github.com.
  Everything else went to tor relays, recognisable by their random
  `www.*.com` TLS names. A normal tab's deliberate STUN request did show up,
  so the capture does catch WebRTC.
- **Not yet on Linux.**
  - The warning on capture prompts (cameras and microphones are refused
    anyway: media devices are off).
- **Fixed since:** Tor windows have a network process of their own (#515,
  9b65ee1c), and the content blocker's site choices are per session, so a
  site's "blocker off" in a normal window no longer reaches Tor windows (#558).

## Windows: Tor windows (#609)

**New private window with Tor** (Alt+Shift+N) is in the Summit menu. The
window is private and has a session of its own, separate from regular and
private windows; its title ends in "Summit Private Browsing with Tor", its
bars are purple, and a **Tor** button beside the tabs shows tor's state
(starting, the bootstrap percentage, connected, not connected). Its menu
has **New Tor circuits for this session**, **End Tor session** (closes every
Tor window) and **Bridges** (none, or Tor Browser's built-in obfs4,
Snowflake or meek). New tabs show the Tor page: tor's progress, the
connection (the public Tor network or the bridges), the address that waits
for tor, tor's error and "Press Ctrl+R to try again" when it failed, and
that Summit isn't Tor Browser. Until fingerprinting protection works on
Windows (#949), it also says that sites can still recognise the computer by
how it draws. Searches go to DuckDuckGo's onion service.
An onion address typed in another window offers to open it in a Tor
window; Tor windows open it, as http when no scheme was given.
An http address of any other site loads over https in a Tor window (#343),
also when a link, a script or a redirect leads to it
(`windows/HttpsOnly.cpp`). If https fails there, or sends back to http, the
page says so, and the bar above it has **Continue to the http Page**. A form
for an http address is not sent.

- **tor comes with Summit.** [`tools/windows/build-tor.sh`](../tools/windows/build-tor.sh)
  cross-builds `tor.exe` from the revisions of air/OS's `summit_tor` and
  Android's Tor tabs (airos-works/tor 0.4.9.18, libevent 2.1.13), with
  OpenSSL (the Windows engine's release, digest from its vcpkg port) and
  zlib linked in statically, using MinGW-w64 on the Linux builder, and
  `lyrebird.exe` (obfs4, meek, WebTunnel, Snowflake) with Go. Both use only
  Windows' own DLLs; `stage.py` checks that, and Setup installs them with
  `bridges.json` (`android/app/src/main/assets/tor/bridges.json`) in the
  version's `Tor` folder and their licences in `Licenses`. They update with
  Summit: a new tor or lyrebird revision is a change to the script's pins
  and ships in the next build. `SUMMIT_TOR_DIR` points a test build at
  another folder.
- **Summit's tor.** `windows/TorService.cpp` is the Linux worker ported to
  Win32: it writes core's torrc (data in `%LOCALAPPDATA%\Summit\Tor`,
  automatic loopback ports, cookie authentication, `IsolateSOCKSAuth`,
  Summit as owner) and starts tor without a console in a job object that
  kills tor and lyrebird with Summit. It authenticates with the cookie,
  takes ownership and follows `STATUS_CLIENT` bootstrap events; no progress
  for a minute after a warning, or for three minutes, is a failure. Paths go
  to tor in their short (8.3) form, since tor takes its arguments in the
  ANSI code page and the plugin path unquoted; lyrebird's path must have
  no spaces after that, or the Tor page says so.
- **The session.** The Tor windows share one non-persistent store. The
  engine overlay [`engine/windows/tor.patch`](../engine/windows/tor.patch)
  gives it a network process of its own (`WKSummitWebsiteDataStoreUseOwnNetworkProcess`,
  the Linux and Android mechanism, here for curl), because libcurl's proxy,
  DNS cache and TLS sessions are per process. Upstream's Windows port adds
  every store to each network process it launches; the overlay makes it add
  only the store that asked, as GTK, WPE and air/OS do. Without that, the
  first Tor page moved the regular windows into the Tor network process.
  The session's proxy is
  `socks5h://summit-tor:SECRET@127.0.0.1:PORT` (names resolved by tor);
  before tor is ready, and after it stopped or failed, PORT is 1, a closed
  port, so loads fail rather than go around tor. For each request the
  network process replaces the user name with the request's top-level site
  (its registrable domain), so `IsolateSOCKSAuth` gives each site its own
  circuits and libcurl never reuses a connection across sites; TLS session
  resumption is off. **New Tor circuits** makes a new secret. WebSockets
  use the session's proxy without the per-site name.
- **UTC, en-US and 100 ms timers.** The engine marks the session with a
  network process of its own as the Tor one when it gives the session to a
  web process, new or spare (`WebProcessDataStoreParameters::isTorSummit`,
  [`engine/windows/tor-process.patch`](../engine/windows/tor-process.patch)).
  The process then has the UTC zone, en-US as the only language and 100 ms
  timer steps before its first page, in frames and workers too, and
  requests send `Accept-Language: en-US,en;q=0.5`. On 25 December, with Windows
  set to Asia/Tokyo and the test's language to German, pages, frames and
  all kinds of workers in a Tor window gave these values; ordinary and
  private windows beside it kept Tokyo and German.
- **The pages.** No DNS prefetching (it would ask the system's resolver),
  the Safari macOS user agent, no extensions, history, suggestions, session
  restore or Sync. The page area of a new Tor window is rounded down to
  200 x 100 CSS pixels (core `RoundedContentSize`). WebRTC, cameras,
  microphones and screen sharing are off in Tor windows' preferences, and
  their permission requests are refused ([#606](webrtc.md#windows-606)).
- **Ending.** Closing the last Tor window releases the store, which ends
  the session's network process, and stops tor (its control connection
  closes, then the job ends it). Nothing of this starts before the first
  Tor window: no tor, no extra network process.

**Tested** on 17 December on the Windows 11 guest with a test build of this
change, a fresh profile, and a packet capture of the guest's network
interface on the host:

- A regular launch ran Summit, one web process and one network process: no
  tor, no extra network process and no connection for the feature. The first
  Tor window started `tor.exe` (two loopback listeners) and showed its
  bootstrap; the Tor session's network process started with its first page.
- check.torproject.org said "Congratulations" in the Tor window and "Sorry.
  You are not using Tor" in the regular window, before the Tor window
  closed and after. The Tor network process's only connections were to
  tor's SOCKS port; the regular network process kept its own.
- Wikipedia (whose pages preconnect to other hosts), example.org,
  example.com and example.net, opened only in the Tor window, caused no DNS
  query from the guest; the regular window's sites did.
- With tor killed, the next load in the Tor window started tor again and
  loaded through it. With tor blocked by Windows Firewall, the Tor window
  held the page, showed "tor reports: Permission denied", then after a minute
  "Tor could not connect" with "Press Ctrl+R to try again"; nothing was sent
  around tor. After removing the rule, Ctrl+R connected and loaded the page.
- Closing the last Tor window ended tor and the Tor session's network and
  web processes; the regular window kept working directly. Quitting with a
  Tor window open and starting again restored only the regular window.
- With the built-in obfs4 bridges chosen, tor started `lyrebird.exe`,
  connected through the bridges and loaded pages; closing the window ended
  both programs.
- An earlier build of this change failed the regular-window check on the
  Windows 10 guest: upstream WebKit on Windows adds every store to each new
  network process, so the first Tor page moved the regular windows into the
  Tor session's process. The overlay now stops that (above).

Not exercised in this round: **New Tor circuits** and **End Tor session**
from the Tor button's menu (both reuse the steps tested above), Snowflake
and meek, and a cookie written in one session and read in the other
(httpbin.org's cookie was stored in neither window, so that check needs
another site).

- **Not yet on Windows** (air/OS or Linux have them): **New Tor Connection
  for This Site** (only new circuits for the whole session), your own
  bridge lines, Onion-Location, fingerprinting protection settings of the
  Tor session, per-session content blocker choices, the prompt before opening
  a download (another program opens it outside Tor), and an MCP tool.

