# Proton VPN in the toolbar (#333)

From the Brave and Vivaldi review (#317). Vivaldi 7.3 put a **VPN** button
beside its address bar that runs Proton VPN's browser extension (a
browser-only secure proxy). air/OS already has more than that: the native,
system-wide Proton VPN app (airos-works/proton-vpn-airos-app, part of every
air/OS image except riscv64). Summit's button drives that app, and where the
app is missing it offers the app's package or Proton's extension. December
2026.

## What the user sees

### The VPN button

A **VPN** pill after the downloads button, in every normal window (not in
pop-ups or web apps):

| State | Button | Tooltip |
|---|---|---|
| Off, or the app is not running | outlined | Not connected / Proton VPN is not running |
| Connecting, disconnecting | amber | Connecting to Netherlands (NL#42)… |
| Connected | green, with the exit country: **VPN NL** | Connected to Netherlands (NL#42) |
| The app could not connect | red | Proton VPN could not connect |

A click opens its menu:

- The state, and the address the VPN gives this computer once Proton's agent
  reports it.
- **Connect** (the fastest server) or **Disconnect**.
- **Connect to Country** › the countries the plan may use (paid plans; the
  free plan gets the fastest server, as in the app). The current exit
  country is ticked; choosing another moves the connection.
- **Open Proton VPN** (**Sign In to Proton VPN…** while signed out): the
  app's window, for servers, cities, Secure Core and its settings.
- Where the app is not installed: **Install the Proton VPN App…** on air/OS
  (`pkgman install proton_vpn` in a Terminal, which asks first) and **Get
  the Proton VPN Extension…** (its Chrome Web Store page).
- **Hide VPN Button**. Preferences › General › Appearance › **Show the VPN
  button in the toolbar (Proton VPN)** shows it again (profile
  `showVpnButton`, default on).

Connect while the app is not running starts it with `--connect FASTEST` (or
the country); the app connects once its session has loaded.

### When the VPN comes up or goes down

By the button, the app, its Deskbar icon or `proton-vpn-cli`: every window
says so in its notice bar, until **OK**:

- "Connected to Netherlands (NL#42). Pages now load through Proton VPN;
  reload a page to load it again that way."
- "Proton VPN is off. Pages now load over your own connection, from your own
  address." (also when the app quits while connected)

**Network lock** (#419, Preferences › Appearance under the VPN button: *Stop
loading pages when Proton VPN disconnects*): when the VPN goes down while
Summit runs, every session but Tor's gets `"paused"` in its network settings,
so requests, WebSocket streams and WebRTC/WebTransport lookups fail with
*Loading is paused* (`SummitNetworkLock`), except to this computer. The
notice offers **Load Without VPN** (until the VPN next comes up) and **Wait**;
loading resumes when the VPN is back. Summit polls the app, so a drop is seen
within the poll interval: the system's own kill switch, in the VPN app, is
still the only way to stop every packet at once.

The network process reacts to any route, VPN or not, without asking the app
(engine, below): new loads never reuse a connection or a DNS answer from
before the change.

### Match the exit time zone (#520)

Turn on **Blend in** under fingerprinting protection to use the exit
time zone on protected pages. This starts off. A calendar or mail app
may show different times. On air/OS, the VPN app supplies a country
and, where available, a city. On Linux, NetworkManager supplies the
Proton server name. Summit uses the exit country and a US state if
one is present. Neither needs a location request. The mapping is an
estimate from [tzdb and GeoNames](../tools/exit-time-zones.py). An
unknown city falls back to the country's usual capital zone.

For a manual proxy, enter a two-letter country such as `NL` or a zone
such as `America/Chicago` in Preferences › Network. Or apply the proxy
and choose **Check with Proton**. This sends one HTTPS request to
[Proton's location service](https://github.com/ProtonVPN/android-app/blob/master/app/src/main/java/com/protonvpn/android/api/ProtonVPNRetrofit.kt)
through that proxy. Proton sees its exit IP. The country and approximate
coordinates select a zone locally. Summit saves just the zone in the
proxy settings. On air/OS click Apply to save the result. On Linux use
an HTTPS or SOCKS proxy for the check. No direct retries or automatic
lookups. Check again after changing proxies.

The manual setting wins over a VPN and applies to the whole session,
including hosts on the proxy bypass list. A manual proxy with a blank
location, PAC, an extension proxy or an unknown exit leaves the computer's
zone in place. Android has a [separate VPN option](android.md).

Changing or disconnecting the VPN updates new Date and Intl reads in
open pages. Already formatted times and existing Intl formatters can
keep the old zone until a reload. To use the computer's zone on one
site, turn off fingerprinting protection in its shield and reload.
JavaScriptCore shares the zone within a web process. If an excepted
page shares one with a protected page, for example through its opener,
both retain the exit zone. Tor stays on UTC.

## How it works

**The app's tray protocol** (`src/ui/Messages.h` of the app): Summit sends
`'gtry'` to `application/x-vnd.ProtonVPN` and gets `'tray'` back: `state`
(0 disconnected, 1 connecting, 2 connected, 3 disconnecting, 4 error),
`reconnecting`, `logged_in`, and since this change `server`,
`exit_country`, `city`, `exit_ip`, `country_choice` and, when the request
has `countries`, the plan's `country` / `country_name` list. Commands:
`'qcon'` (fastest), `'ccod'` with `code` (a country code or `FASTEST`),
`'dcon'`, `'show'`. The Deskbar icon uses the same messages.

**Summit** (`src/ui/Vpn.{h,cpp}`, `src/ui/BrowserWindowVpn.cpp`, the button
in `Chrome.cpp`): one `VpnService` looper for the application asks the app
every 3 s while a window shows the button (every 0.5 s while it connects or
disconnects, and the country list at most every 10 minutes and when the menu
opens), and tells the windows when the state changed, with `exit_changed`
when the connection came up, went down or moved to another server. Nothing
is polled while no window shows the button.

**The engine** (`NetworkStateNotifierHaiku.cpp`, `CurlRequest.cpp`): the
network process already watched the interfaces (#129: connections from an
address that went away are ended at once). Now any change of the local
addresses after the first look, added or gone, records the time
(`networkChangedAtHaiku`), and each transfer set up afterwards gets
`CURLOPT_MAXLIFETIME_CONN` and `CURLOPT_DNS_CACHE_TIMEOUT` a second under the
time since the change: libcurl then drops pooled connections and DNS answers
made before it (both count whole seconds; within two seconds of the change
nothing is reused). Without this, a VPN coming up left HTTP/2 connections on
the old route (whose packets now leave through the tunnel with the wrong
source address and stall) and DNS answers from the old name servers.
Connections busy with a transfer finish on the old route; a page loaded
before keeps what it loaded.

## Route 1: Proton's browser extension

Proton's extension (GPL-3.0, ProtonVPN/proton-vpn-browser-extension, Chrome
ID `jplgfhpmjnbigmhklmmbgecoobifkmpa`) is a secure proxy: it sets
`proxy.settings` to `fixed_servers` with an **HTTPS** proxy
(`{"scheme": "https", "host": "…", "port": 4443}`, or a PAC script when split
tunnelling lists sites to include) and answers the proxy's sign-in through
`webRequest.onAuthRequired` (`webRequestAuthProvider`). Summit had treated an
`https` proxy as a plain HTTP one. Now:

- `ProxyFromExtension` keeps the scheme (`ProxySettings::tls`); the engine is
  told (`"tls": true`) and reaches the proxy at `https://host:port`, checking
  its certificate against the same CAs as sites (`CURLOPT_PROXY_CAINFO`);
  WebSockets tunnel through it too. Summit's own requests (`ProxyFor`) use it
  the same way.
- The proxy's 407 reaches the extension's `onAuthRequired` with `isProxy`
  true (the curl port's proxy challenge, #329), and its credential is kept by
  the session.

Not there yet, so route 1 is not yet the equal of Vivaldi's:

- `privacy.network.webRTCIPHandlingPolicy` is refused (#339), so the
  extension's WebRTC leak protection cannot be set; WebRTC can show the real
  address to a page while the extension is connected.
- PAC scripts are not followed (#329's decision), so split tunnelling with an
  include list does nothing.
- Not signed in with a Proton account end to end here: that needs an
  account's credentials on a test machine.

## Private windows and Tor

The app's VPN is system-wide: private windows go through it like every other
window and every other application, and the button says so ("All of this
computer's traffic goes through the VPN"). Summit has no Tor windows (#320
is open). Decided for when they come: Tor runs over the system VPN when it is
up (Tor's entry relay sees a Proton address, not the user's), and the Tor
window says so in its own notice rather than silently; an extension's proxy
must never apply to Tor windows (their SOCKS proxy comes first), so a VPN
extension is never chained behind Tor.

## Checked

On the X399 (air/OS, 3 December 2026), bundle with the a5 app, against a
stand-in for the app (`fakevpn`, the tray protocol with a 1.5 s connect, and
a `tun/7` interface with 10.77.0.2 while connected):

- The button: outlined and "Not connected" against the stand-in; the menu
  with Connect, Connect to Country (the stand-in's four countries), Open
  Proton VPN, Hide VPN Button.
- Connect (NL), then Germany, then Disconnect: the button went "VPN NL",
  "VPN DE" and back; the notice bar said each change; "Connecting to United
  States (US#42)…" while connecting.
- Quitting the app while connected: "Proton VPN is not running" and the off
  notice.
- Hide VPN Button: gone, `showVpnButton: false` in the profile; Preferences
  showed it unticked, ticking it brought the button back.
- The real app's tray reply with the new fields builds on air/OS (`App.cpp`).
- The engine (with the e6 build of this change): a page fetched twice from a
  keep-alive HTTP/1.1 server that logs client ports. Before: both requests
  on one connection. A `tun/8` interface with 10.77.0.2 came up; the
  network process logged "the local addresses changed"; one second later
  both requests opened new connections, four and seven seconds later they
  shared one made after the change, and the connection from before was
  never used again. The interface went away: the next requests (three
  seconds later) used another new connection.
