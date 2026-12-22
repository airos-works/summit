# User-agent compatibility settings (#123, #639)

Preferences › Compatibility › User agent chooses how Summit identifies itself
to websites. Chrome, Firefox and Edge have Windows and macOS presets; Safari
has macOS and a clearly labelled legacy Windows preset. Summit (default)
restores WebKit's usual site-aware identity. Reload an open page after changing
the choice. The choice applies to all windows, private windows, new tabs and
restored sessions, and survives a restart.

The presets change the HTTP User-Agent header and `navigator.userAgent` through
`BWebKitView::SetCustomUserAgent`. They do not replace the WebKit engine or add
another browser's APIs. A site can still detect other browser features. Returning
to Summit (default) is useful when a preset makes a site work less well.

`profile.json` stores a preset identifier in `userAgent`, never a raw header.
Unknown identifiers and older profiles use the default. Fixed compatibility
versions are kept in `src/core/UserAgent.cpp`; they are not advertised as the
latest versions. Formats follow [Chromium's reduced desktop identity](https://www.chromium.org/updates/ua-reduction/),
[Firefox's desktop format](https://developer.mozilla.org/en-US/docs/Web/HTTP/Reference/Headers/User-Agent/Firefox),
and [Edge's Edg token](https://learn.microsoft.com/en-us/microsoft-edge/web-platform/user-agent-guidance).
The Windows Safari preset is 5.1.7, [Apple's last Windows release](https://support.apple.com/en-us/102665).

Host tests cover profile round trips for every preset, old profiles and invalid
identifiers. `tools/test-user-agent.py` runs against a native browser: it compares
the document and fetch request headers with `navigator.userAgent` for every
preset, then checks new tabs, regular and private windows, a restart, invalid
input and restoring the default. Compile `tools/bench/summitctl.cpp` with
`g++ -std=c++17 -Isrc tools/bench/summitctl.cpp -lbe -o summitctl`, then run:

```sh
python3 tools/test-user-agent.py --browser /path/to/Summit --control /path/to/summitctl
```

The default target is the test VM; `--shell tools/ws.sh --host HOST_ADDRESS`
selects the workstation and the address on which it can reach the test host.
The harness uses a separate profile and addresses only its own browser team.

Verified on 21 October 2026 with browser commit `3251c7f`, built natively on
stock Haiku R1/beta6 hrev59866+79 against the released `519aae1` engine
(`summit_webkit-1.10.1.git20261021.0130-1-x86_64.hpkg`). All 17 runtime
cases passed, including clean quit and restart; all 12 host CTest suites passed.
The Preferences tab and complete menu were inspected on screen, and selecting
Firefox — Windows with the mouse wrote `firefox-windows` to the profile.
Local evidence: `.vm/issues-20261021/user-agent-runtime.log` and
`compatibility{,-menu,-selected}.png` in that directory. The VM's initial SSH
failure was a stock-kernel TCP panic in `sshd`; its log was preserved before
restarting the VM, and the checks above ran after recovery.

## A user agent for one site (#639)

The shield panel's advanced controls have **User agent**: Default, Safari,
Chrome, Firefox or Mobile (Chrome on Android), for the site of the page shown
(its host without `www.`, as the shield's other choices; on air/OS the
engine also applies it to the host's subdomains, as its other site
policies). The page loads again with it. The site's choice wins over
Preferences › Compatibility for that site only; every other site keeps the
global choice. GNOME and KDE have the same row. On air/OS Preferences ›
Privacy lists the site with "Firefox user agent" and the like. Forget This
Site removes the choice.

On Android (#694) the row is in the shield's *Advanced* section. The page
menu's *Desktop Site* is the tab's choice and comes before the site's.

- Stored as `siteShields.<site>.userAgent` in `profile.json`: `safari`,
  `chrome`, `firefox` or `mobile`, mapped to the `safari-macos`,
  `chrome-windows` and `firefox-windows` presets and `MobileUserAgent()` by
  `SiteUserAgent()` (`src/core/Profile.cpp`). Unknown values are dropped.
- Applied where Summit picks the navigation's website policies, so the page's
  request header, its subresources' and frames' headers and
  `navigator.userAgent` all carry it. On air/OS the engine's navigation
  policy (`Source/WebKit/UIProcess/haiku/WebView.cpp`) asks the context
  (`BWebKitContext::SetSiteUserAgent`, kept per host and matched by domain
  suffix) for main-frame http(s) navigations and sets the policies' custom
  agent. On Linux `Browser::websitePolicies(tor, url, unrecorded)` adds
  WebKitWebsitePolicies' `custom-user-agent` in the decide-policy handler. On
  Android `shouldCancelNavigation` gives it to wpeview
  (`WebSettings.setNavigationUserAgent`), which adds the same policy.
  In WebCore, `FrameLoader::userAgent` lets that agent win over the view's own
  custom agent (`#if USE(SUMMIT)`): without it the global preset, set on the
  view, would replace it.
- Private windows start from the defaults, as for the shield's other choices
  (#463): on air/OS a private window's own choice lasts for the private
  session; on Linux private tabs cannot change the shield. Tor windows keep
  Tor Browser's agent and have no per-site choice. WebDriver sessions keep
  the driver's agent.
- Responsive Design Mode's device agent is a view agent too, so a site's own
  choice wins over it on that site.
