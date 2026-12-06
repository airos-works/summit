# BrowserAudit, 6 December 2026

[BrowserAudit](https://browseraudit.com/) ([source](https://github.com/browseraudit/browseraudit))
tests whether a browser enforces the web's security rules. It covers the
same-origin policy, cookie scope and flags, Content Security Policy, CORS,
Referrer-Policy, HSTS and frame options. "Test me" runs the default set of
431 tests. Each test ends as passed, warning or critical:

- **Critical** means a protection the browser must give is missing. All 87
  critical tests are in the same-origin policy and cookie categories.
- **Warning** is the result of the other tests when they fail. Many of them
  also fail when the browser takes more than 300 ms or the network is slow.

The [machine-readable report](browseraudit-2026-12-06.json) lists, for each
run, the build, the user agent and every test that did not pass, with
BrowserAudit's reason.

| Browser | Passed | Warnings | Critical |
| --- | ---: | ---: | ---: |
| **Summit 0.1.0~git20261205.2150 with an engine from main and the clock fix** | **389** | **42** | **0** |
| Summit 0.1.0~git20261205.2150 | 389 | 42 | 0 |
| Summit 0.1.0~git20261204.1608 (the build in #489), private window | 390 | 41 | 0 |
| Chrome for Testing 158.0.8127.107 (current stable), headless | 396 | 35 | 0 |

The Summit runs used a fresh profile on the X399 workstation (air/OS x86_64),
each in a normal window driven over Summit's MCP server unless noted. Chrome
ran on the Ubuntu build host on the same network. A run takes about 6
minutes in either browser.

## The six critical results in #489

[#489](https://github.com/airos-works/summit/issues/489) reported 387
passed, 38 warnings and 6 critical on the 4 December build. The same build
gives 0 critical here. The 6 are the tests that rely on a cookie set by the
BrowserAudit server with a short `Expires`:

| Test | Cookie lifetime |
| --- | --- |
| 85–88: cookie scope, "Allow" with `Domain=.browseraudit.com` | 1 minute |
| 102: cookie path scope, "Allow" | 1 minute |
| 167: Secure cookie set by the server, read by script over HTTPS | 5 minutes |

`Expires` is a time on the server's clock. Summit compared it with the
local clock, so on a machine whose clock ran 5 or more minutes fast, each of
these cookies expired as it arrived. A "block" test passes either way, which
leaves exactly these six. Chrome and Firefox take the cookie's lifetime from
the response's `Date` header instead. Summit now does the same:
`CookieUtil::adjustExpiresToServerClock` rewrites a `Set-Cookie` that has
`Expires` but no `Max-Age` with the `Max-Age` it means, when the two clocks
differ by 5 seconds or more. This covers HTTP responses and WebSocket
handshakes.

A wrong clock is common on Haiku: the hardware clock is often kept in local
time, and the time zone setting decides what the system takes as UTC.

The runner checks this case before each audit, because the site cannot show
it on a machine whose clock is right. It serves a page whose `Date` is 10
minutes in the past and sets a cookie that lives one minute by that clock. The
report's `clock_cookie` is `kept` with the fix and `dropped` without it. With
the fix, a local page also showed the following: cookies stay whether the
server's clock is behind or ahead, they still expire when their lifetime
ends, and a past `Expires` still deletes the cookie. The fix changes no
other BrowserAudit result.

## The warnings

| Group | Summit | Chrome 158 | Why |
| --- | ---: | ---: | --- |
| CSP `media-src`, "Allow" | 8 | 0 | Summit's media player fetches `<audio>`/`<video>` sources itself, without the site's cookies, so BrowserAudit's server does not count the request ([#490](https://github.com/airos-works/summit/issues/490)) |
| CSP `connect-src`: WebSocket and EventSource | 6 | 4 | 300 ms timeouts. Opening a new TLS connection to the site takes about 750 ms from here |
| CSP `worker-src`, `report-uri` | 5 | 5 | 300 ms timeouts, as above |
| CSP `manifest-src` | 4 | 4 | Neither browser fetches a manifest the page never uses |
| CSP `form-action`, `frame-ancestors` | 5 | 5 | Same in both browsers. A local page with the same policies loads and blocks as it should |
| CSP `sandbox` | 0 | 4 | Chrome only |
| CORS `Access-Control-Expose-Headers` | 4 | 4 | The server's own headers (Content-Length, Content-Type) |
| Referrer-Policy | 7 | 6 | The tests share one image URL and one "last Referer" on the server, so a reused image or a late answer reads another test's value. Each `referrerpolicy` value sends the right Referer on a local page |
| HSTS | 3 | 3 | Images over `http://` are upgraded to HTTPS (mixed-content upgrading), so the tests never see plain HTTP |

## Running it

`tools/interop2026/browseraudit.py BUILD` runs the suite in a test copy of
Summit on the test machine, set up as for the other benchmarks in
[tools/interop2026](../tools/interop2026/README.md). It writes a JSON report
and prints the counts, the clock check and each test that did not pass.
`--window private` or `--window tor` runs the suite in that kind of window.
`browseraudit-chrome.mjs CHROME OUT.json` makes the same report for a Chrome
binary over its DevTools protocol.
