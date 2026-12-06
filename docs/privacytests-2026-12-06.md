# privacytests.org's suite against Summit (#354, 6 December 2026)

PrivacyTests (github.com/privacytests/privacytests, MIT) measures browsers
with test pages on its own live servers (`test-pages.privacytests{,2,3}.org`,
`insecure.privacytests3.org`, `upgradable.privacytests2.org`, an HTTP/3
server) and a results WebSocket (`results.privacytests.org/ws`): the harness
opens a page with a session id, the page runs its tests and sends the
results over the WebSocket. Its README asks that results are not published
without contacting its author: these are Summit's own regression numbers,
not a submission to privacytests.org.

## How it runs

`tools/privacytests-summit.mjs` (Node 22, no packages) does what the suite's
`scripts/test.js` does for a desktop browser, with Summit's MCP server
opening the pages instead of a launcher:

```
node tools/privacytests-summit.mjs --mcp http://HOST:PORT/mcp --token TOKEN --out results.json
```

WebDriver is not used on purpose: Summit turns fingerprinting protection
off for pages a WebDriver session drives (Interop and WPT need the real
values), so a WebDriver run would measure an unprotected browser.

Covered: the main pair (`supercookies.html` write, then read in a new tab:
supercookies, navigation, query parameters, trackers, third-party GPC), the
top-level page (first-party GPC, IP address), HTTPS (`upgradable.html`, the
insecure page with an 8 s limit) and `deviceFingerprinting.html` on the three
sites. Not covered, because they need the suite's local machinery: the
cross-session tests (browser restarts), the HSTS cache tests, tracker
cookies (its cookie proxy), DNS (its DNS monitor), and the screen and
settings fingerprinting scripts.

## Results (X399, air/OS x86_64, main of 6 December, default settings, normal window)

72 passed, 4 failed.

| Category | Passed | Failed |
| --- | --- | --- |
| Query parameters (link decoration) | 23 of 23 | |
| Supercookies (cookies, storage, caches, workers, locks, TLS session, H1/H2 connections, CookieStore, getDirectory...) | 23 of 23; H3 connection and Alt-Svc "unsupported" (no HTTP/3 to that test server) | |
| Trackers blocked | 19 of 19 | |
| Navigation | 2 of 3 | `document.referrer` |
| Misc | GPC first- and third-party | Tor enabled, ECH enabled |
| HTTPS | upgradable address | Insecure website warning |
| Device fingerprinting | AudioContext and Canvas2D differ between sites | (see below) |

The failures and why they stay:

- **`document.referrer`**: a page on another site sees the referring page's
  origin (`https://test-pages.privacytests2.org/`). Summit trims every
  cross-site referrer to the origin (#467), as Safari and Firefox do; the
  test passes only for browsers that drop it entirely (Brave, Tor Browser),
  which breaks sites that check where a sign-in or payment came from.
- **Tor enabled**: normal windows do not use Tor; Tor windows (#330) do.
- **ECH enabled**: Summit's TLS (curl with OpenSSL 3.5) has no Encrypted
  Client Hello. OpenSSL's ECH is not in a release yet; it needs that, ECH
  configs from DNS HTTPS records, and curl's ECH support turned on.
- **Insecure website warning**: Summit tries https first (HTTPS-First) and
  falls back to http without a warning by default, as Chrome and Safari do;
  Preferences > Privacy > HTTPS-Only (#343) gives the warning this test wants.

Device fingerprinting probes: the suite passes a value that differs between
sites (randomized) or that is the same across machines, which one machine
cannot show. Canvas2D geometry and the AudioContext fingerprint differ
between sites (noise, #322). The others are the common values on x86_64:
8 cores, no `deviceMemory`, no `performance.memory`, no `userAgentData`, and
the x86 libm results of the Math probes, the same as every x86 browser's.
`AudioContext.baseLatency` is one render quantum (128 frames) at the
context's rate, and the rate is the output device's: 192 kHz on the X399
(0.000667 s), where Safari and Chrome report 44.1 or 48 kHz. That rate (and
`sampleRate`) tells machines apart. A protected page's `AudioContext`
without a `sampleRate` option could run at 48 kHz (in `AudioContext::create`),
since `AudioDestinationHaiku` already resamples to the device; not done in
this round.
